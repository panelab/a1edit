#include "openverse.h"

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

Openverse::Openverse(QObject *parent) : QObject(parent) {}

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

void Openverse::search(const QString &kind, const QString &query, int page, const QString &licenseMode, const QString &category)
{
    if (QNetworkReply *old = m_search.value(kind))
        old->abort();
    QUrl url(QString::fromLatin1(kApi) + (kind == QLatin1String("audio") ? "audio/" : "images/"));
    QUrlQuery params;
    const QString q = query.trimmed();
    // Openverse needs words to search for; an empty box shows a broad pick.
    params.addQueryItem("q", q.isEmpty() ? (kind == QLatin1String("audio") ? "sound effect" : "background") : q);
    params.addQueryItem("page", QString::number(qMax(1, page)));
    params.addQueryItem("page_size", "20");
    if (licenseMode == QLatin1String("cc0"))
        params.addQueryItem("license", "cc0,pdm");
    else if (licenseMode != QLatin1String("any"))
        params.addQueryItem("license_type", "commercial");
    // Sound effects by source: Openverse leaves Freesound's (the effects
    // library) without a category, so category=sound_effect found nothing.
    if (category == QLatin1String("sound_effect"))
        params.addQueryItem("source", "freesound");
    else if (!category.isEmpty())
        params.addQueryItem("category", category);
    params.addQueryItem("mature", "false");
    url.setQuery(params);
    QNetworkReply *reply = get(url, 20000);
    m_search.insert(kind, reply);
    emit busyChanged();
    connect(reply, &QNetworkReply::finished, this, [this, reply, kind, q, page] {
        reply->deleteLater();
        const bool newest = m_search.value(kind) == reply;
        if (newest) {
            m_search.remove(kind);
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
        if (!error.isEmpty() || reply->error() != QNetworkReply::NoError)
            emit failed(kind, !error.isEmpty() && reply->error() == QNetworkReply::NoError ? error
                                                                                       : tr("Couldn't reach Openverse: %1").arg(reply->errorString()));
        else
            emit results(kind, q, page, items, hasNext);
    });
}

void Openverse::waveform(const QString &id)
{
    if (m_waveforms.contains(id)) {
        emit waveformReady(id, m_waveforms.value(id));
        return;
    }
    QNetworkReply *reply = get(QUrl(QString::fromLatin1(kApi) + "audio/" + QUrl::toPercentEncoding(id) + "/waveform/"), 20000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        QVariantList points;
        for (const QJsonValue v : QJsonDocument::fromJson(reply->readAll()).object().value("points").toArray())
            points.append(v.toDouble());
        if (points.isEmpty())
            return;
        // Kept small: a few hundred points draw any row.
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
        m_waveforms.insert(id, points);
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
    if (QFileInfo(path).size() > 0) {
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
    QNetworkReply *reply = get(QUrl(url), 60000);
    m_fetches.insert(path, reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, path, folder, attribution] {
        reply->deleteLater();
        m_fetches.remove(path);
        if (reply->error() != QNetworkReply::NoError) {
            emit fetchFailed(id, tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(reply->readAll()) <= 0 || !file.commit()) {
            emit fetchFailed(id, tr("Couldn't save %1.").arg(path));
            return;
        }
        addCredit(folder, attribution);
        emit fetched(id, path);
    });
}
