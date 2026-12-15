#pragma once
#include <QColor>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>
#ifdef A1EDIT_PORTAL
#include <QDBusContext>
#include <QVariantMap>
#endif
class QProcess;
class QWindow;
class ScreenColor : public QObject
#ifdef A1EDIT_PORTAL
    , protected QDBusContext
#endif
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString purpose READ purpose NOTIFY busyChanged)
    Q_PROPERTY(QString route READ route NOTIFY busyChanged)
    Q_PROPERTY(QString backend READ backend WRITE setBackend NOTIFY backendChanged)
    Q_PROPERTY(bool screenWide READ screenWide NOTIFY backendChanged)
public:
    explicit ScreenColor(QObject *parent = nullptr); ~ScreenColor() override;
    bool busy() const { return !m_purpose.isEmpty(); }
    QString purpose() const { return m_purpose; }
    QString route() const { return m_route; }
    QString backend() const { return m_backend; }
    void setBackend(const QString &backend);
    bool screenWide() const;
    Q_INVOKABLE QStringList routes() const;
    Q_INVOKABLE void pick(const QString &purpose);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void respond(const QString &color);
    static QColor parseHex(const QString &text);
signals:
    void picked(const QString &purpose, const QColor &color); void canceled(const QString &purpose); void busyChanged(); void backendChanged();
private slots:
#ifdef A1EDIT_PORTAL
    void onPortalResponse(uint response, const QVariantMap &results);
#endif
private:
    void next(); void finish(const QColor &color); void giveUp();
    bool tryPortal();
    bool tryHyprpicker();
    bool tryGrab();
    void closeOverlays(); void disconnectPortal();
    QString m_backend = "auto";
    QString m_purpose;
    QString m_route;
    QStringList m_queue;
    int m_serial = 0;
    QString m_handle;
    QPointer<QProcess> m_process;
    QList<QPointer<QWindow>> m_overlays;
};
