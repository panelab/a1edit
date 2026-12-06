#pragma once

#include <QObject>
#include <QPointer>
#include <QVariantList>

class QNetworkAccessManager;
class QNetworkReply;

// KLIPY's GIF API (docs.klipy.com), for the GIF search window: Search and
// Trending, the share trigger when a GIF is used, and the download that
// brings one into the project. Requests go straight from this app to
// api.klipy.com, as KLIPY's integration requirements ask, with a stable
// anonymous customer id. The free key comes from partner.klipy.com (a
// testing key allows 100 requests an hour; Production access, also free,
// lifts that). It is kept in the app's config folder, never in a project.
class Klipy : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString apiKey READ apiKey WRITE setApiKey NOTIFY apiKeyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    explicit Klipy(const QString &configFile = {}, QObject *parent = nullptr);

    QString apiKey() const { return m_key; }
    void setApiKey(const QString &key);
    bool busy() const { return m_search != nullptr; }

    // Search for `query` (Trending when it's empty), page 1 and up. Only the
    // newest request answers: a new one cancels the one in flight.
    Q_INVOKABLE void search(const QString &query, int page = 1, const QString &contentFilter = QStringLiteral("medium"));
    // Tells KLIPY a GIF was used (from `query`, empty for Trending).
    Q_INVOKABLE void share(const QString &slug, const QString &query);
    // Downloads `url` to `folder`/<slug>.<ext> once; fetched() gives the path
    // (at once when it's already there), fetchFailed() says why not.
    Q_INVOKABLE void fetch(const QString &slug, const QString &url, const QString &folder);
    Q_INVOKABLE QString fetchedPath(const QString &slug, const QString &url, const QString &folder) const;

    // A search answer's items as the window shows them: slug, title, width,
    // height, thumb (a small still), preview (a small GIF), mp4 and gif (full
    // size). Items that aren't GIFs (ads, when a partner turns them on) are
    // left out: this app has no ad renderer.
    static QVariantList itemsFrom(const QByteArray &json, bool *hasNext, QString *error);
    static QString base() { return QStringLiteral("https://api.klipy.com/api/v1/"); }

signals:
    void apiKeyChanged();
    void busyChanged();
    void results(const QString &query, int page, const QVariantList &items, bool hasNext);
    void failed(const QString &message);
    void fetched(const QString &slug, const QString &path);
    void fetchFailed(const QString &slug, const QString &message);

private:
    void save() const;
    QNetworkAccessManager *network();
    QString m_file;
    QString m_key;
    QString m_customer;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_search;
    QHash<QString, QPointer<QNetworkReply>> m_fetches;
};
