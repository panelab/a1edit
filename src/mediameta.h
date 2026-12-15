#pragma once
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
namespace mediameta {
QString sidecarPath(const QString &path);
struct XmpMarker {
    double startSeconds = 0;
    double durationSeconds = 0;
    QString name;
    QString comment;
};
struct Xmp {
    QString instanceId;
    QString documentId;
    QString title;
    QString description;
    QString logComment;
    QStringList keywords;
    int rating = 0;
    QVector<XmpMarker> markers;
};
Xmp readXmp(const QString &mediaPath, bool *found = nullptr);
bool writeXmp(const QString &mediaPath, const Xmp &xmp);
bool ensureXmpId(const QString &mediaPath);
bool writeMarkers(const QString &mediaPath, const QVector<XmpMarker> &markers);
QStringList ixmlTrackNames(const QString &path);
QVariantMap contentCredentials(const QString &path);
QString captionsFor(const QString &path, bool *closed = nullptr);
}

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>
class MediaMetaService : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(int readsRevision READ readsRevision NOTIFY readsRevisionChanged)
public:
    explicit MediaMetaService(QObject *parent = nullptr); ~MediaMetaService() override;
    int revision() const { return m_revision; }
    Q_INVOKABLE void imported(const QStringList &paths, bool writeId, bool includeCaptions);
    QString captions(const QString &path) const;
    bool closedCaptions(const QString &path) const;
    void syncMarkers(const QHash<QString, QVector<mediameta::XmpMarker>> &markers);
    Q_INVOKABLE QVariantMap xmp(const QString &path);
    Q_INVOKABLE QStringList channelNames(const QString &path);
    int readsRevision() const { return m_readsRevision; }
    Q_INVOKABLE QVariantMap credentials(const QString &path);
    Q_INVOKABLE QString logProfile(const QString &path);
    Q_INVOKABLE bool hasCaptions(const QString &path) const { return !captions(path).isEmpty(); }
signals:
    void changed(); void captionsFound(const QString &path, int count);
    void channelNamesReady(const QString &path); void logProfileReady(const QString &path, const QString &profile); void readsRevisionChanged();
private:
    void bump(); mutable QMutex m_mutex;
    QHash<QString, QString> m_captions;
    QSet<QString> m_closedCaptions;
    QHash<QString, QVariantMap> m_credentials;
    QSet<QString> m_credentialsPending;
    QHash<QString, QStringList> m_channelNames;
    QSet<QString> m_channelNamesPending, m_logPending;
    int m_readsRevision = 0;
    void readArrived();
    QHash<QString, QVector<mediameta::XmpMarker>> m_writtenMarkers;
    int m_revision = 0;
    QHash<QString, QPair<QString, QVariantMap>> m_xmpCache;
};
