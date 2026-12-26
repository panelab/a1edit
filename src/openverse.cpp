#include "openverse.h"

#include <memory>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrlQuery>

static const char *kApi = "https://api.openverse.org/v1/";

static QString userAgent()
{
    return QStringLiteral("A1Edit/%1 (desktop video editor)").arg(QCoreApplication::applicationVersion());
}

namespace {
class NamedAccessManager : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &original, QIODevice *data) override
    {
        QNetworkRequest request(original);
        if (!request.hasRawHeader("User-Agent"))
            request.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
        return QNetworkAccessManager::createRequest(op, request, data);
    }
};
}

QNetworkAccessManager *AppNetworkFactory::create(QObject *parent)
{
    return new NamedAccessManager(parent);
}

Openverse::Openverse(QObject *parent)
    : QObject(parent),
      m_apiBase(QString::fromLatin1(kApi))
{
    m_clock.start();
}

QNetworkAccessManager *Openverse::network()
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    return m_network;
}

// Openverse asks API clients to say who they are.
QNetworkReply *Openverse::get(const QUrl &url, int timeoutMs)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    request.setTransferTimeout(timeoutMs);
    return network()->get(request);
}

QString Openverse::licenseName(const QString &code, const QString &version)
{
    if (code == QLatin1String("cc0"))
        return QStringLiteral("CC0");
    if (code == QLatin1String("pdm"))
        return tr("Public Domain Mark");
    if (code == QLatin1String("sampling+"))
        return QStringLiteral("Sampling+");
    return (QStringLiteral("CC ") + code.toUpper() + (version.isEmpty() ? QString() : QStringLiteral(" ") + version));
}

QVariantList Openverse::itemsFrom(const QString &kind, const QByteArray &json, bool *hasNext, QString *error)
{
    QVariantList out;
    QJsonParseError parse;
    const QJsonObject root = QJsonDocument::fromJson(json, &parse).object();
    if (parse.error != QJsonParseError::NoError || !root.contains("results")) {
        if (error)
            *error = root.value("detail").toString(tr("Openverse didn't answer as expected."));
        return out;
    }
    if (hasNext)
        *hasNext = root.value("page").toInt() < root.value("page_count").toInt();
    for (const QJsonValue value : root.value("results").toArray()) {
        const QJsonObject r = value.toObject();
        const QString code = r.value("license").toString();
        QVariantMap item{{"id", r.value("id").toString()},
                         {"title", r.value("title").toString().trimmed()},
                         {"creator", r.value("creator").toString()},
                         {"license", licenseName(code, r.value("license_version").toString())},
                         {"licenseCode", code},
                         {"needsCredit", needsCredit(code)},
                         {"licenseUrl", r.value("license_url").toString()},
                         {"attribution", r.value("attribution").toString()},
                         {"url", r.value("url").toString()},
                         {"provider", r.value("source").toString(r.value("provider").toString())},
                         {"landing", r.value("foreign_landing_url").toString()}};
        if (item.value("url").toString().isEmpty())
            continue;
        QString ext = r.value("filetype").toString().toLower();
        if (ext.isEmpty())
            ext = QFileInfo(QUrl(item.value("url").toString()).path()).suffix().toLower();
        if (kind == QLatin1String("audio")) {
            if (ext.isEmpty())
                ext = "mp3";
            item.insert("duration", r.value("duration").toDouble() / 1000.0); // seconds
        } else {
            if (ext.isEmpty() || ext.size() > 5)
                ext = "jpg";
            item.insert("width", r.value("width").toInt());
            item.insert("height", r.value("height").toInt());
            item.insert("thumb", r.value("thumbnail").toString());
        }
        item.insert("ext", ext);
        out.append(item);
    }
    return out;
}

void Openverse::storeSearchCache(const QString &key, const QVariantList &items, bool hasNext)
{
    m_searchCacheOrder.removeOne(key);
    while (m_searchCache.size() >= kMaxSearchCache && !m_searchCacheOrder.isEmpty())
        m_searchCache.remove(m_searchCacheOrder.takeFirst());
    m_searchCache.insert(key, SearchCacheEntry{items, hasNext, m_clock.elapsed()});
    m_searchCacheOrder.append(key);
}

void Openverse::search(const QString &kind, const QString &query, int page, const QString &licenseMode, const QString &category)
{
    const QString normalizedKind = kind == QLatin1String("audio") ? QStringLiteral("audio") : QStringLiteral("images");
    const QString q = query.trimmed();
    const int pageNum = qMax(1, page);
    const QString normalizedLicense = licenseMode == QLatin1String("cc0")
        ? QStringLiteral("cc0")
        : (licenseMode == QLatin1String("any") ? QStringLiteral("any") : QStringLiteral("commercial"));
    const QString normalizedCategory = category.trimmed();
    const QString cacheKey = normalizedKind + QLatin1Char('\x1f') + q.toLower() + QLatin1Char('\x1f')
        + normalizedLicense + QLatin1Char('\x1f') + normalizedCategory + QLatin1Char('\x1f') + QString::number(pageNum);

    const bool wasBusy = m_search.value(normalizedKind) != nullptr;
    if (QNetworkReply *old = m_search.take(normalizedKind))
        old->abort();

    if (auto it = m_searchCache.find(cacheKey); it != m_searchCache.end()) {
        if (m_clock.elapsed() - it->storedMs < m_searchCacheTtlMs) {
            const QVariantList items = it->items;
            const bool hasNext = it->hasNext;
            m_searchCacheOrder.removeOne(cacheKey);
            m_searchCacheOrder.append(cacheKey);
            if (wasBusy)
                emit busyChanged();
            emit results(kind, q, pageNum, items, hasNext);
            return;
        }
        m_searchCache.erase(it);
        m_searchCacheOrder.removeOne(cacheKey);
    }

    QUrl url(m_apiBase + (normalizedKind == QLatin1String("audio") ? "audio/" : "images/"));
    QUrlQuery params;
    // Openverse needs words to search for; an empty box shows a broad pick.
    params.addQueryItem("q", q.isEmpty() ? (normalizedKind == QLatin1String("audio") ? "sound effect" : "background") : q);
    params.addQueryItem("page", QString::number(pageNum));
    params.addQueryItem("page_size", "20");
    if (normalizedLicense == QLatin1String("cc0"))
        params.addQueryItem("license", "cc0,pdm");
    else if (normalizedLicense != QLatin1String("any"))
        params.addQueryItem("license_type", "commercial");
    // Sound effects by source: Openverse leaves Freesound's (the effects
    // library) without a category, so category=sound_effect found nothing.
    if (normalizedCategory == QLatin1String("sound_effect"))
        params.addQueryItem("source", "freesound");
    else if (!normalizedCategory.isEmpty())
        params.addQueryItem("category", normalizedCategory);
    params.addQueryItem("mature", "false");
    url.setQuery(params);
    QNetworkReply *reply = get(url, 20000);
    m_search.insert(normalizedKind, reply);
    if (!wasBusy)
        emit busyChanged();
    connect(reply, &QNetworkReply::finished, this, [this, reply, kind, normalizedKind, q, pageNum, cacheKey] {
        reply->deleteLater();
        const bool newest = m_search.value(normalizedKind) == reply;
        if (newest) {
            m_search.remove(normalizedKind);
            emit busyChanged();
        }
        if (!newest || reply->error() == QNetworkReply::OperationCanceledError)
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 429) {
            emit failed(kind, tr("Openverse's free limit is used up for now (100 searches a minute, 1,000 a day). Try again a little later."));
            return;
        }
        bool hasNext = false;
        QString error;
        const QVariantList items = itemsFrom(kind, reply->readAll(), &hasNext, &error);
        if (!error.isEmpty() || reply->error() != QNetworkReply::NoError) {
            emit failed(kind, !error.isEmpty() && reply->error() == QNetworkReply::NoError ? error
                                                                                           : tr("Couldn't reach Openverse: %1").arg(reply->errorString()));
        } else {
            storeSearchCache(cacheKey, items, hasNext);
            emit results(kind, q, pageNum, items, hasNext);
        }
    });
}

void Openverse::waveform(const QString &id)
{
    if (id.isEmpty())
        return;
    if (auto it = m_waveforms.constFind(id); it != m_waveforms.constEnd()) {
        const QVariantList cached = it.value();
        m_waveformOrder.removeOne(id);
        m_waveformOrder.append(id);
        emit waveformReady(id, cached);
        return;
    }
    if (m_waveformInFlight.contains(id))
        return;
    m_waveformInFlight.insert(id);
    QNetworkReply *reply = get(QUrl(m_apiBase + "audio/" + QUrl::toPercentEncoding(id) + "/waveform/"), 20000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        m_waveformInFlight.remove(id);
        if (reply->error() != QNetworkReply::NoError)
            return;
        QVariantList points;
        for (const QJsonValue v : QJsonDocument::fromJson(reply->readAll()).object().value("points").toArray())
            points.append(v.toDouble());
        if (points.isEmpty())
            return;
        // Kept compact: a few hundred points draw any row.
        if (points.size() > 400) {
            QVariantList fewer;
            const double step = points.size() / 400.0;
            for (int i = 0; i < 400; ++i) {
                double peak = 0;
                for (int k = int(i * step); k < int((i + 1) * step) && k < points.size(); ++k)
                    peak = qMax(peak, points[k].toDouble());
                fewer.append(peak);
            }
            points = fewer;
        }
        m_waveformOrder.removeOne(id);
        while (m_waveforms.size() >= kMaxWaveforms && !m_waveformOrder.isEmpty())
            m_waveforms.remove(m_waveformOrder.takeFirst());
        m_waveforms.insert(id, points);
        m_waveformOrder.append(id);
        emit waveformReady(id, points);
    });
}

QString Openverse::fetchedPath(const QString &id, const QString &folder, const QString &name, const QString &ext) const
{
    QString base = name.left(60).trimmed();
    base.replace(QRegularExpression("[^A-Za-z0-9 _.-]"), " ");
    base = base.simplified();
    if (base.isEmpty())
        base = "openverse";
    QString e = ext;
    e.remove(QRegularExpression("[^A-Za-z0-9]"));
    return QDir(folder).filePath(base + " - " + id.left(8) + "." + (e.isEmpty() ? QStringLiteral("bin") : e));
}

bool Openverse::addCredit(const QString &folder, const QString &line)
{
    if (line.trimmed().isEmpty())
        return false;
    QDir().mkpath(folder);
    QFile file(QDir(folder).filePath("CREDITS.txt"));
    if (file.open(QIODevice::ReadOnly) && QString::fromUtf8(file.readAll()).contains(line.trimmed()))
        return false; // already credited
    file.close();
    if (!file.open(QIODevice::Append | QIODevice::Text))
        return false;
    file.write((line.trimmed() + "\n").toUtf8());
    return true;
}

void Openverse::fetch(const QString &id, const QString &url, const QString &folder, const QString &name, const QString &ext,
                      const QString &attribution)
{
    const QString path = fetchedPath(id, folder, name, ext);
    const QFileInfo existing(path);
    if (existing.isFile() && existing.size() > 0) {
        addCredit(folder, attribution);
        emit fetched(id, path);
        return;
    }
    if (m_fetches.value(path))
        return;
    if (!QDir().mkpath(folder)) {
        emit fetchFailed(id, tr("Couldn't create %1.").arg(folder));
        return;
    }
    // Stream chunks straight to QSaveFile as they arrive so large stock
    // downloads never buffer whole in RAM; fail fast before starting network I/O.
    auto file = std::make_shared<QSaveFile>(path);
    if (!file->open(QIODevice::WriteOnly)) {
        emit fetchFailed(id, tr("Couldn't save %1.").arg(path));
        return;
    }
    QNetworkReply *reply = get(QUrl(url), 60000);
    reply->setReadBufferSize(256 * 1024);
    m_fetches.insert(path, reply);
    m_lastFetchStreamedBytes = 0;
    m_lastFetchPeakChunkBytes = 0;
    auto written = std::make_shared<qint64>(0);
    auto ok = std::make_shared<bool>(true);
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, file, written, ok] {
        if (!*ok)
            return;
        while (reply->bytesAvailable() > 0) {
            const QByteArray chunk = reply->read(64 * 1024);
            if (chunk.isEmpty())
                break;
            m_lastFetchPeakChunkBytes = qMax(m_lastFetchPeakChunkBytes, qint64(chunk.size()));
            if (file->write(chunk) != chunk.size()) {
                *ok = false;
                file->cancelWriting();
                reply->abort();
                return;
            }
            *written += chunk.size();
            m_lastFetchStreamedBytes += chunk.size();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, path, folder, attribution, file, written, ok] {
        reply->deleteLater();
        m_fetches.remove(path);
        if (!*ok) {
            file->cancelWriting();
            emit fetchFailed(id, tr("Couldn't save %1.").arg(path));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            file->cancelWriting();
            emit fetchFailed(id, tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        while (reply->bytesAvailable() > 0) {
            const QByteArray rest = reply->read(64 * 1024);
            if (rest.isEmpty())
                break;
            m_lastFetchPeakChunkBytes = qMax(m_lastFetchPeakChunkBytes, qint64(rest.size()));
            if (file->write(rest) != rest.size()) {
                *ok = false;
                break;
            }
            *written += rest.size();
        }
        if (!*ok || *written <= 0 || !file->commit()) {
            file->cancelWriting();
            emit fetchFailed(id, tr("Couldn't save %1.").arg(path));
            return;
        }
        addCredit(folder, attribution);
        emit fetched(id, path);
    });
}
