#include "updater.h"
#include "settings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSysInfo>
#include <QTimer>
#include <QXmlStreamReader>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

// The public half of the key bin/make-appcast signs releases with (the
// private half is the SPARKLE_ED_PRIVATE_KEY secret of the repository).
// The same as assets/sparkle-public-key.txt, which bin/package-macos.sh
// writes into Info.plist as SUPublicEDKey for Sparkle.
static const char kPublicKey[] = "8oPi1eJVz4vtispnwRNRjBKSz//fQ2zU5wOHtlzZq3M=";
static const char kFeedBase[] = "https://github.com/panelab/a1edit/releases/latest/download/";
static const char kSparkleNs[] = "http://www.andymatuschak.org/xml-namespaces/sparkle";
static const char kA1EditNs[] = "https://github.com/panelab/a1edit/appcast";
static constexpr qint64 kCheckEvery = 24 * 3600;

#ifdef Q_OS_MACOS
// updater_mac.mm
void *a1editSparkleStart(const QString &feed, bool automatic);
void a1editSparkleCheck(void *controller);
void a1editSparkleSetAutomatic(void *controller, bool on);
void a1editSparkleRelease(void *controller);
bool a1editSparkleBundled();
#endif

namespace updates {

int compareVersions(const QString &a, const QString &b)
{
    // Split into runs of digits, runs of letters and separators, as
    // Sparkle's SUStandardVersionComparator does.
    enum Kind { Number, Text, Separator };
    auto kind = [](QChar c) { return c.isDigit() ? Number : c.isLetter() ? Text : Separator; };
    auto split = [&](const QString &s) {
        QList<QPair<Kind, QString>> parts;
        for (QChar c : s) {
            const Kind k = kind(c);
            if (!parts.isEmpty() && parts.last().first == k && k != Separator)
                parts.last().second += c;
            else
                parts.append({k, QString(c)});
        }
        return parts;
    };
    const auto pa = split(a), pb = split(b);
    const qsizetype n = qMin(pa.size(), pb.size());
    for (qsizetype i = 0; i < n; ++i) {
        const auto &x = pa[i], &y = pb[i];
        if (x.first == Number && y.first == Number) {
            const qulonglong u = x.second.toULongLong(), v = y.second.toULongLong();
            if (u != v)
                return u < v ? -1 : 1;
        } else if (x.first == y.first) {
            const int c = x.second.compare(y.second);
            if (c)
                return c < 0 ? -1 : 1;
        } else {
            // A number beats letters; a separator then a number beats letters.
            if (x.first == Number)
                return 1;
            if (y.first == Number)
                return -1;
            if (x.first == Text)
                return -1;
            return 1;
        }
    }
    if (pa.size() == pb.size())
        return 0;
    // The longer one goes on: with a number it is newer (1.0.1 > 1.0),
    // with letters older (1.0-beta < 1.0).
    const auto &longer = pa.size() > pb.size() ? pa : pb;
    qsizetype i = n;
    while (i < longer.size() && longer[i].first == Separator)
        ++i;
    const bool newer = i < longer.size() && longer[i].first == Number;
    const int sign = pa.size() > pb.size() ? 1 : -1;
    return newer ? sign : -sign;
}

Item parseAppcast(const QByteArray &xml)
{
    Item best;
    QXmlStreamReader r(xml);
    Item item;
    bool inItem = false;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const auto ns = r.namespaceUri();
            const auto name = r.name();
            if (name == u"item" && ns.isEmpty()) {
                item = Item{};
                inItem = true;
            } else if (!inItem) {
                continue;
            } else if (name == u"version" && ns == QLatin1String(kSparkleNs)) {
                item.version = r.readElementText().trimmed();
            } else if (name == u"shortVersionString" && ns == QLatin1String(kSparkleNs)) {
                item.shortVersion = r.readElementText().trimmed();
            } else if (name == u"description" && ns.isEmpty()) {
                item.notes = r.readElementText().trimmed();
            } else if (name == u"link" && ns.isEmpty()) {
                item.page = QUrl(r.readElementText().trimmed());
            } else if (name == u"enclosure" && ns.isEmpty()) {
                const auto at = r.attributes();
                item.url = QUrl(at.value(u"url").toString());
                item.length = at.value(u"length").toLongLong();
                if (at.hasAttribute(QLatin1String(kSparkleNs), u"version"))
                    item.version = at.value(QLatin1String(kSparkleNs), u"version").toString();
                if (at.hasAttribute(QLatin1String(kSparkleNs), u"shortVersionString"))
                    item.shortVersion = at.value(QLatin1String(kSparkleNs), u"shortVersionString").toString();
                item.sha256 = at.value(QLatin1String(kA1EditNs), u"sha256").toString().toLower();
            }
        } else if (r.isEndElement() && r.name() == u"item" && inItem) {
            inItem = false;
            if (!item.version.isEmpty() && item.url.isValid()
                && (best.version.isEmpty() || compareVersions(item.version, best.version) > 0))
                best = item;
        }
    }
    return best;
}

QString platformId()
{
    QString arch = QSysInfo::buildCpuArchitecture(); // x86_64, arm64, i386
    if (arch == u"aarch64")
        arch = QStringLiteral("arm64");
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos-") + arch;
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows-") + (arch == u"x86_64" ? QStringLiteral("x64") : arch);
#else
    return QStringLiteral("linux-") + arch;
#endif
}

} // namespace updates

#ifdef Q_OS_WIN
// WinSparkle, loaded at run time so a build without its DLL still starts.
namespace {
Updater *g_updater = nullptr;
struct WinSparkle {
    HMODULE dll = nullptr;
    void(__cdecl *init)() = nullptr;
    void(__cdecl *cleanup)() = nullptr;
    void(__cdecl *setAppcastUrl)(const char *) = nullptr;
    int(__cdecl *setEddsaPublicKey)(const char *) = nullptr;
    void(__cdecl *setAppDetails)(const wchar_t *, const wchar_t *, const wchar_t *) = nullptr;
    void(__cdecl *setAutomatic)(int) = nullptr;
    void(__cdecl *setInterval)(int) = nullptr;
    void(__cdecl *setCanShutdown)(int(__cdecl *)()) = nullptr;
    void(__cdecl *setShutdownRequest)(void(__cdecl *)()) = nullptr;
    void(__cdecl *checkWithUi)() = nullptr;
    void(__cdecl *setRegistryPath)(const char *) = nullptr;
    bool load()
    {
        const QString path = QCoreApplication::applicationDirPath() + QStringLiteral("/WinSparkle.dll");
        dll = LoadLibraryW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()));
        if (!dll)
            return false;
        auto get = [this](auto &fn, const char *name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(reinterpret_cast<void *>(GetProcAddress(dll, name)));
            return fn != nullptr;
        };
        return get(init, "win_sparkle_init") && get(cleanup, "win_sparkle_cleanup")
            && get(setAppcastUrl, "win_sparkle_set_appcast_url")
            && get(setEddsaPublicKey, "win_sparkle_set_eddsa_public_key")
            && get(setAppDetails, "win_sparkle_set_app_details")
            && get(setAutomatic, "win_sparkle_set_automatic_check_for_updates")
            && get(setInterval, "win_sparkle_set_update_check_interval")
            && get(setCanShutdown, "win_sparkle_set_can_shutdown_callback")
            && get(setShutdownRequest, "win_sparkle_set_shutdown_request_callback")
            && get(checkWithUi, "win_sparkle_check_update_with_ui")
            && get(setRegistryPath, "win_sparkle_set_registry_path");
    }
};
WinSparkle &winSparkle()
{
    static WinSparkle ws;
    return ws;
}
bool winSparkleReady = false;
} // namespace
#endif

Updater::Updater(Settings *prefs, QObject *parent)
    : QObject(parent), m_prefs(prefs)
{
    const bool asked = !qEnvironmentVariableIsEmpty("A1EDIT_UPDATE_FEED");
#ifdef A1EDIT_UPDATES
    m_available = qEnvironmentVariableIsEmpty("A1EDIT_NO_UPDATES");
#else
    m_available = asked;
#endif
    // A package manager that updates A1Edit itself (AUR, Scoop) ships a
    // no-update-check file beside the program: no menu item, no checks.
    if (QFile::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/no-update-check")))
        m_available = false;
#if defined(Q_OS_MACOS)
    m_available = m_available && a1editSparkleBundled();
#elif defined(Q_OS_WIN)
    m_available = m_available && winSparkle().load();
#endif
}

Updater::~Updater()
{
#ifdef Q_OS_MACOS
    if (m_sparkle)
        a1editSparkleRelease(m_sparkle);
#endif
#ifdef Q_OS_WIN
    if (winSparkleReady)
        winSparkle().cleanup();
    g_updater = nullptr;
#endif
}

QUrl Updater::feedUrl() const
{
    const QString env = qEnvironmentVariable("A1EDIT_UPDATE_FEED");
    if (!env.isEmpty())
        return QUrl::fromUserInput(env);
    return QUrl(QLatin1String(kFeedBase) + QStringLiteral("appcast-") + updates::platformId() + QStringLiteral(".xml"));
}

bool Updater::canInstall() const
{
#if defined(Q_OS_LINUX)
    const QString image = qEnvironmentVariable("APPIMAGE");
    if (image.isEmpty())
        return false;
    const QFileInfo info(image);
    return info.isFile() && info.isWritable() && QFileInfo(info.absolutePath()).isWritable();
#else
    return m_available;
#endif
}

void Updater::start()
{
    if (!m_available || m_started)
        return;
    m_started = true;
    startPlatform();
}

void Updater::startPlatform()
{
    const bool automatic = m_prefs->get("updateAutoCheck").toBool();
#if defined(Q_OS_MACOS)
    m_sparkle = a1editSparkleStart(feedUrl().toString(), automatic);
    if (!m_sparkle)
        m_available = false;
#elif defined(Q_OS_WIN)
    WinSparkle &ws = winSparkle();
    g_updater = this;
    ws.setAppcastUrl(feedUrl().toString().toUtf8().constData());
    // A test feed may come with its own key (A1EDIT_UPDATE_FEED and
    // A1EDIT_UPDATE_KEY together), so trying an update needs no release key.
    const QByteArray testKey = qEnvironmentVariableIsEmpty("A1EDIT_UPDATE_FEED") ? QByteArray() : qgetenv("A1EDIT_UPDATE_KEY");
    ws.setEddsaPublicKey(testKey.isEmpty() ? kPublicKey : testKey.constData());
    ws.setAppDetails(L"Pane Labs", L"A1Edit", reinterpret_cast<const wchar_t *>(QCoreApplication::applicationVersion().utf16()));
    ws.setRegistryPath("Software\\A1Edit\\Updates");
    ws.setAutomatic(automatic ? 1 : 0);
    ws.setInterval(int(kCheckEvery));
    ws.setCanShutdown([]() -> int { return 1; });
    // From WinSparkle's thread: close on the GUI thread, as File > Exit.
    ws.setShutdownRequest([]() {
        if (Updater *u = g_updater)
            QMetaObject::invokeMethod(u, [u] { emit u->quitRequested(); }, Qt::QueuedConnection);
    });
    ws.init();
    winSparkleReady = true;
#else
    // A day after the last check, a little after startup so it doesn't
    // compete with opening the project; then once a day while running.
    auto due = [this] {
        if (!m_prefs->get("updateAutoCheck").toBool() || m_state != u"idle")
            return;
        const qint64 last = m_prefs->get("updateLastCheck").toLongLong();
        if (QDateTime::currentSecsSinceEpoch() - last >= kCheckEvery)
            fetch(false);
    };
    auto *daily = new QTimer(this);
    daily->setInterval(3600 * 1000);
    connect(daily, &QTimer::timeout, this, due);
    daily->start();
    QTimer::singleShot(15000, this, due);
    Q_UNUSED(automatic)
#endif
}

void Updater::checkNow()
{
    if (!m_available)
        return;
    start();
#if defined(Q_OS_MACOS)
    if (m_sparkle)
        a1editSparkleCheck(m_sparkle);
#elif defined(Q_OS_WIN)
    if (winSparkleReady)
        winSparkle().checkWithUi();
#else
    if (m_state == u"downloading" || m_state == u"checking")
        return;
    fetch(true);
#endif
}

void Updater::setAutomatic(bool on)
{
    m_prefs->set("updateAutoCheck", on);
#if defined(Q_OS_MACOS)
    if (m_sparkle)
        a1editSparkleSetAutomatic(m_sparkle, on);
#elif defined(Q_OS_WIN)
    if (winSparkleReady)
        winSparkle().setAutomatic(on ? 1 : 0);
#endif
}

void Updater::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit changed();
}

void Updater::fail(const QString &message)
{
    m_error = message;
    setState(QStringLiteral("error"));
}

void Updater::fetch(bool userAsked)
{
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    m_error.clear();
    setState(QStringLiteral("checking"));
    QNetworkRequest request(feedUrl());
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("A1Edit/") + QCoreApplication::applicationVersion());
    request.setTransferTimeout(30000);
    QNetworkReply *reply = m_net->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, userAsked] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("Couldn't check for updates: %1").arg(reply->errorString()));
            if (userAsked)
                emit updateFound(true);
            else
                setState(QStringLiteral("idle"));
            return;
        }
        m_prefs->set("updateLastCheck", QDateTime::currentSecsSinceEpoch());
        const updates::Item item = updates::parseAppcast(reply->readAll());
        const bool newer = !item.version.isEmpty() && updates::compareVersions(item.version, QCoreApplication::applicationVersion()) > 0;
        const bool skipped = !userAsked && item.version == m_prefs->get("updateSkipped").toString();
        if (!newer || skipped) {
            m_item = newer ? item : updates::Item{};
            setState(userAsked ? QStringLiteral("current") : QStringLiteral("idle"));
            if (userAsked)
                emit updateFound(true);
            return;
        }
        m_item = item;
        setState(QStringLiteral("available"));
        emit changed();
        emit updateFound(userAsked);
    });
}

void Updater::install()
{
#ifdef Q_OS_LINUX
    if (m_state != u"available" && m_state != u"error")
        return;
    if (!canInstall()) {
        openReleasePage();
        return;
    }
    if (m_item.sha256.size() != 64) {
        fail(tr("The update has no checksum, so it can't be checked; download it from the release page."));
        return;
    }
    const QString image = qEnvironmentVariable("APPIMAGE");
    delete m_download;
    m_download = new QFile(image + QStringLiteral(".download"), this);
    if (!m_download->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(tr("Couldn't write %1").arg(m_download->fileName()));
        return;
    }
    delete m_hash;
    m_hash = new QCryptographicHash(QCryptographicHash::Sha256);
    m_progress = 0;
    emit progressChanged();
    m_error.clear();
    setState(QStringLiteral("downloading"));
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest request(m_item.url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("A1Edit/") + QCoreApplication::applicationVersion());
    QNetworkReply *reply = m_net->get(request);
    m_reply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        const QByteArray chunk = reply->readAll();
        m_hash->addData(chunk);
        if (m_download->write(chunk) != chunk.size())
            reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        if (total <= 0)
            total = m_item.length;
        if (total > 0) {
            m_progress = double(got) / double(total);
            emit progressChanged();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, image] {
        reply->deleteLater();
        const QByteArray rest = reply->readAll();
        m_hash->addData(rest);
        m_download->write(rest);
        m_download->close();
        const QString part = m_download->fileName();
        auto drop = [part] { QFile::remove(part); };
        if (reply->error() == QNetworkReply::OperationCanceledError && m_state == u"available") {
            drop();
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            drop();
            fail(tr("The download failed: %1").arg(reply->errorString()));
            return;
        }
        const QString sum = QString::fromLatin1(m_hash->result().toHex());
        if (sum != m_item.sha256) {
            drop();
            fail(tr("The download is damaged (its checksum doesn't match); nothing was changed."));
            return;
        }
        QFile::setPermissions(part, QFile::permissions(image) | QFileDevice::ExeOwner | QFileDevice::ExeGroup
                                        | QFileDevice::ExeOther | QFileDevice::ReadOwner);
        // rename() swaps the file in one step; the running AppImage keeps
        // its old inode until it quits.
        if (std::rename(QFile::encodeName(part).constData(), QFile::encodeName(image).constData()) != 0) {
            drop();
            fail(tr("Couldn't replace %1").arg(image));
            return;
        }
        m_installed = image;
        m_progress = 1;
        emit progressChanged();
        setState(QStringLiteral("ready"));
    });
#endif
}

void Updater::cancel()
{
    if (m_state == u"downloading" && m_reply) {
        setState(QStringLiteral("available"));
        m_reply->abort();
    }
}

void Updater::restart()
{
    if (m_state != u"ready" || m_installed.isEmpty())
        return;
    // Started once A1Edit really quits, so cancelling the close (unsaved
    // work) doesn't leave two running.
    if (!m_restartArmed) {
        m_restartArmed = true;
        const QString image = m_installed;
        connect(qApp, &QCoreApplication::aboutToQuit, this, [image] { QProcess::startDetached(image, {}); });
    }
    emit quitRequested();
}

void Updater::skipVersion()
{
    m_prefs->set("updateSkipped", m_item.version);
    setState(QStringLiteral("idle"));
}

void Updater::openReleasePage()
{
    const QUrl page = m_item.page.isValid() ? m_item.page : QUrl(QStringLiteral("https://github.com/panelab/a1edit/releases/latest"));
    QDesktopServices::openUrl(page);
}
