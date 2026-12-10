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

// The color swatches' eyedropper, reading a pixel anywhere on screen: other
// windows, other apps, the desktop. One call, pick(purpose); the color comes
// back through picked(purpose, color), or canceled(purpose) on Esc.
//
// Each platform tries its routes in order and moves on when one isn't there:
//   Wayland   the desktop portal's Screenshot.PickColor, then hyprpicker,
//             then the Program monitor
//   X11, Windows  a full-screen overlay over a grab of every screen, then
//             the Program monitor
//   elsewhere (macOS)  the Program monitor
// "The Program monitor" is the in-window eyedropper ScopeSource arms: its
// color arrives through ScopeSource::picked() like it always did.
class ScreenColor : public QObject
#ifdef A1EDIT_PORTAL
    , protected QDBusContext
#endif
{
    Q_OBJECT
    // A pick is out (the portal, hyprpicker or the overlay is up).
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString purpose READ purpose NOTIFY busyChanged)
    // Which route is out, or answered last: portal, hyprpicker, grab,
    // window, stub.
    Q_PROPERTY(QString route READ route NOTIFY busyChanged)
    // auto: the platform's routes. window: the Program monitor only (UI
    // scripts default to it, so a run never waits on a desktop picker).
    // stub: nothing opens; respond() answers, for scripts.
    Q_PROPERTY(QString backend READ backend WRITE setBackend NOTIFY backendChanged)
    // Some route here reads beyond the app's own window.
    Q_PROPERTY(bool screenWide READ screenWide NOTIFY backendChanged)

public:
    explicit ScreenColor(QObject *parent = nullptr);
    ~ScreenColor() override;

    bool busy() const { return !m_purpose.isEmpty(); }
    QString purpose() const { return m_purpose; }
    QString route() const { return m_route; }
    QString backend() const { return m_backend; }
    void setBackend(const QString &backend);
    bool screenWide() const;
    // The routes pick() tries, in order, for this platform and backend.
    Q_INVOKABLE QStringList routes() const;

    Q_INVOKABLE void pick(const QString &purpose);
    Q_INVOKABLE void cancel();
    // backend "stub": answers the pick that is out; "" cancels it.
    Q_INVOKABLE void respond(const QString &color);

    // "#rrggbb" (or "rrggbb") from hyprpicker's hex output; invalid when it
    // isn't one.
    static QColor parseHex(const QString &text);

signals:
    void picked(const QString &purpose, const QColor &color);
    void canceled(const QString &purpose);
    void busyChanged();
    void backendChanged();

private slots:
#ifdef A1EDIT_PORTAL
    void onPortalResponse(uint response, const QVariantMap &results);
#endif

private:
    void next();
    void finish(const QColor &color);
    void giveUp();
    bool tryPortal();
    bool tryHyprpicker();
    bool tryGrab();
    void closeOverlays();
    void disconnectPortal();

    QString m_backend = "auto";
    QString m_purpose;
    QString m_route;
    QStringList m_queue; // the routes still to try for this pick
    int m_serial = 0;    // bumped by every pick and cancel, so late answers drop
    QString m_handle;    // the portal request out
    QPointer<QProcess> m_process;
    QList<QPointer<QWindow>> m_overlays;
};
