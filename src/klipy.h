#pragma once
#include <QObject>
#include <QPointer>
#include <QVariantList>
class QNetworkAccessManager;
class QNetworkReply;
class Klipy : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString apiKey READ apiKey WRITE setApiKey NOTIFY apiKeyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
public:
    explicit Klipy(const QString &configFile = {}, QObject *parent = nullptr);
    QString apiKey() const { return m_key; }
    void setApiKey(const QString &key);
    bool busy() const { return m_search != nullptr; }
    Q_INVOKABLE void search(const QString &query, int page = 1, const QString &contentFilter = QStringLiteral("medium"));
    Q_INVOKABLE void share(const QString &slug, const QString &query);
    Q_INVOKABLE void fetch(const QString &slug, const QString &url, const QString &folder);
    Q_INVOKABLE QString fetchedPath(const QString &slug, const QString &url, const QString &folder) const;
    static QVariantList itemsFrom(const QByteArray &json, bool *hasNext, QString *error);
    static QString base() { return QStringLiteral("https://api.klipy.com/api/v1/"); }
signals:
    void apiKeyChanged(); void busyChanged();
    void results(const QString &query, int page, const QVariantList &items, bool hasNext); void failed(const QString &message);
    void fetched(const QString &slug, const QString &path); void fetchFailed(const QString &slug, const QString &message);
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
