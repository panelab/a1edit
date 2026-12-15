#pragma once
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QNetworkAccessManager>
#include <QQmlNetworkAccessManagerFactory>
class QNetworkReply;
class AppNetworkFactory : public QQmlNetworkAccessManagerFactory {
public:
    QNetworkAccessManager *create(QObject *parent) override;
};
class Openverse : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool audioBusy READ audioBusy NOTIFY busyChanged)
    Q_PROPERTY(bool imagesBusy READ imagesBusy NOTIFY busyChanged)
public:
    explicit Openverse(QObject *parent = nullptr);
    bool audioBusy() const { return m_search.value("audio") != nullptr; }
    bool imagesBusy() const { return m_search.value("images") != nullptr; }
    Q_INVOKABLE void search(const QString &kind, const QString &query, int page, const QString &licenseMode, const QString &category);
    Q_INVOKABLE void waveform(const QString &id);
    Q_INVOKABLE void fetch(const QString &id, const QString &url, const QString &folder, const QString &name, const QString &ext, const QString &attribution);
    Q_INVOKABLE QString fetchedPath(const QString &id, const QString &folder, const QString &name, const QString &ext) const;
    static QVariantList itemsFrom(const QString &kind, const QByteArray &json, bool *hasNext, QString *error);
    static QString licenseName(const QString &code, const QString &version);
    static bool needsCredit(const QString &code) { return code != QLatin1String("cc0") && code != QLatin1String("pdm"); }
    static bool addCredit(const QString &folder, const QString &line);
signals:
    void busyChanged(); void results(const QString &kind, const QString &query, int page, const QVariantList &items, bool hasNext);
    void failed(const QString &kind, const QString &message); void waveformReady(const QString &id, const QVariantList &points);
    void fetched(const QString &id, const QString &path); void fetchFailed(const QString &id, const QString &message);
private:
    QNetworkAccessManager *network();
    QNetworkReply *get(const QUrl &url, int timeoutMs);
    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, QPointer<QNetworkReply>> m_search;
    QHash<QString, QPointer<QNetworkReply>> m_fetches;
    QHash<QString, QVariantList> m_waveforms;
};
