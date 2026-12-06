#include "klipy.h"
#include <memory>
#include "apppaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QUuid>

Klipy::Klipy(const QString &configFile, QObject *parent)
    : QObject(parent),
      m_file(configFile.isEmpty() ? apppaths::writable(QStandardPaths::GenericConfigLocation) + "/a1edit/klipy.json" : configFile)
{
    QFile file(m_file);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        m_key = o.value("apiKey").toString();
        m_customer = o.value("customerId").toString();
    }
    if (m_customer.isEmpty()) { // anonymous and stable, as KLIPY asks
        m_customer = QUuid::createUuid().toString(QUuid::WithoutBraces);
        save();
    }
}

void Klipy::save() const
{
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(QJsonObject{{"apiKey", m_key}, {"customerId", m_customer}}).toJson());
    file.commit();
    QFile::setPermissions(m_file, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

void Klipy::setApiKey(const QString &key)
{
    const QString trimmed = key.trimmed();
    if (trimmed == m_key)
        return;
    m_key = trimmed;
    save();
    emit apiKeyChanged();
}

QNetworkAccessManager *Klipy::network()
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    return m_network;
}

static QString pick(const QJsonObject &file, const char *size, const char *format)
{
    return file.value(QLatin1String(size)).toObject().value(QLatin1String(format)).toObject().value("url").toString();
}

QVariantList Klipy::itemsFrom(const QByteArray &json, bool *hasNext, QString *error)
{
    QVariantList out;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (!root.value("result").toBool()) {
        const QJsonValue messages = root.value("errors").toObject().value("message");
        if (error)
            *error = messages.isArray() && !messages.toArray().isEmpty() ? messages.toArray().first().toString()
                                                                         : tr("KLIPY didn't answer as expected.");
        return out;
    }
    const QJsonObject data = root.value("data").toObject();
    if (hasNext)
        *hasNext = data.value("has_next").toBool();
    for (const QJsonValue value : data.value("data").toArray()) {
        const QJsonObject item = value.toObject();
        const QString type = item.value("type").toString("gif");
        if (type != QLatin1String("gif"))
            continue;
        const QJsonObject file = item.value("file").toObject();
        const QJsonObject hdMp4 = file.value("hd").toObject().value("mp4").toObject();
        const QJsonObject smJpg = file.value("sm").toObject().value("jpg").toObject();
        QString mp4 = pick(file, "hd", "mp4"), gif = pick(file, "hd", "gif");
        if (mp4.isEmpty())
            mp4 = pick(file, "md", "mp4");
        if (gif.isEmpty())
            gif = pick(file, "md", "gif");
        out.append(QVariantMap{{"slug", item.value("slug").toString()},
                               {"title", item.value("title").toString()},
                               {"width", hdMp4.value("width").toInt(smJpg.value("width").toInt())},
                               {"height", hdMp4.value("height").toInt(smJpg.value("height").toInt())},
                               {"thumb", pick(file, "sm", "jpg")},
                               {"preview", pick(file, "sm", "gif")},
                               {"mp4", mp4},
                               {"gif", gif}});
    }
    return out;
}

void Klipy::search(const QString &query, int page, const QString &contentFilter)
{
    if (m_search)
        m_search->abort();
    if (m_key.isEmpty()) {
        emit failed(tr("Add your free KLIPY API key to search."));
        return;
    }
    const QString q = query.trimmed();
    QUrl url(base() + QUrl::toPercentEncoding(m_key) + (q.isEmpty() ? "/gifs/trending" : "/gifs/search"));
    QUrlQuery params;
    if (!q.isEmpty())
        params.addQueryItem("q", q);
    params.addQueryItem("page", QString::number(qMax(1, page)));
    params.addQueryItem("per_page", "30");
    params.addQueryItem("customer_id", m_customer);
    const QString country = QLocale::territoryToCode(QLocale::system().territory()).toLower();
    if (!country.isEmpty())
        params.addQueryItem("locale", country);
    params.addQueryItem("content_filter", contentFilter);
    url.setQuery(params);
    QNetworkRequest request(url);
    request.setTransferTimeout(15000);
    QNetworkReply *reply = network()->get(request);
    m_search = reply;
    emit busyChanged();
    connect(reply, &QNetworkReply::finished, this, [this, reply, q, page] {
        reply->deleteLater();
        const bool newest = m_search == reply;
        if (newest) {
            m_search = nullptr;
            emit busyChanged();
        }
        if (!newest || reply->error() == QNetworkReply::OperationCanceledError)
            return;
        bool hasNext = false;
        QString error;
        const QVariantList items = itemsFrom(reply->readAll(), &hasNext, &error);
        if (!error.isEmpty())
            emit failed(error);
        else if (reply->error() != QNetworkReply::NoError)
            emit failed(tr("Couldn't reach KLIPY: %1").arg(reply->errorString()));
        else
            emit results(q, page, items, hasNext);
    });
}

void Klipy::share(const QString &slug, const QString &query)
{
    if (m_key.isEmpty() || slug.isEmpty())
        return;
    QNetworkRequest request(QUrl(base() + QUrl::toPercentEncoding(m_key) + "/gifs/share/" + QUrl::toPercentEncoding(slug)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(15000);
    QJsonObject body{{"customer_id", m_customer}};
    if (!query.trimmed().isEmpty())
        body.insert("q", query.trimmed());
    QNetworkReply *reply = network()->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

QString Klipy::fetchedPath(const QString &slug, const QString &url, const QString &folder) const
{
    QString ext = QFileInfo(QUrl(url).path()).suffix().toLower();
    if (ext.isEmpty())
        ext = "mp4";
    QString name = slug;
    name.replace(QRegularExpression("[^A-Za-z0-9_-]"), "-");
    return QDir(folder).filePath(name + "." + ext);
}

void Klipy::fetch(const QString &slug, const QString &url, const QString &folder)
{
    const QString path = fetchedPath(slug, url, folder);
    if (QFileInfo(path).size() > 0) {
        emit fetched(slug, path);
        return;
    }
    if (m_fetches.value(path))
        return; // under way
    if (!QDir().mkpath(folder)) {
        emit fetchFailed(slug, tr("Couldn't create %1.").arg(folder));
        return;
    }
    QNetworkRequest request{QUrl(url)};
    request.setTransferTimeout(30000);
    QNetworkReply *reply = network()->get(request);
    m_fetches.insert(path, reply);
    // Written as it arrives (the whole GIF or MP4 sat in memory and went to
    // disk in one write at the end); committed only when it all came.
    auto file = std::make_shared<QSaveFile>(path);
    auto written = std::make_shared<qint64>(0);
    auto ok = std::make_shared<bool>(file->open(QIODevice::WriteOnly));
    connect(reply, &QNetworkReply::readyRead, this, [reply, file, written, ok] {
        if (!*ok)
            return;
        const QByteArray chunk = reply->readAll();
        if (file->write(chunk) != chunk.size())
            *ok = false;
        *written += chunk.size();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, slug, path, file, written, ok] {
        reply->deleteLater();
        m_fetches.remove(path);
        if (reply->error() != QNetworkReply::NoError) {
            file->cancelWriting();
            emit fetchFailed(slug, tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        if (*ok) {
            const QByteArray rest = reply->readAll();
            *ok = file->write(rest) == rest.size();
            *written += rest.size();
        }
        if (!*ok || *written <= 0 || !file->commit()) {
            file->cancelWriting();
            emit fetchFailed(slug, tr("Couldn't save %1.").arg(path));
            return;
        }
        emit fetched(slug, path);
    });
}
