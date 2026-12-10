#include "screencolor.h"

#include "scopes.h"

#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QProcess>
#include <QRasterWindow>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <algorithm>
#include <functional>
#include <utility>

#ifdef A1EDIT_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRandomGenerator>
#endif

namespace {

bool onWayland() { return QGuiApplication::platformName().startsWith("wayland"); }

// X11 and Windows let an app read the whole screen.
bool canGrab()
{
#if defined(Q_OS_WIN)
    return true;
#elif defined(Q_OS_MACOS)
    return false; // needs the Screen Recording permission; the Program monitor it is
#else
    return QGuiApplication::platformName() == "xcb";
#endif
}

// One per screen: the screen as it was grabbed, frozen under a crosshair. A
// click reads the pixel under it, Esc or right-click cancels. A small chip
// by the pointer shows the color it would pick.
class GrabOverlay : public QRasterWindow {
public:
    GrabOverlay(QScreen *screen, const QPixmap &shot, std::function<void(const QColor &)> done)
        : m_shot(shot), m_image(shot.toImage()), m_done(std::move(done))
    {
        setScreen(screen);
        setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool);
        setGeometry(screen->geometry());
        setCursor(Qt::CrossCursor);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.drawPixmap(QRect(0, 0, width(), height()), m_shot);
        if (!m_hover.isValid())
            return;
        const QRect chip(m_at + QPoint(16, 16), QSize(28, 28));
        p.fillRect(chip, m_hover);
        p.setPen(Qt::black);
        p.drawRect(chip.adjusted(0, 0, -1, -1));
        p.setPen(Qt::white);
        p.drawRect(chip.adjusted(1, 1, -2, -2));
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        m_at = event->position().toPoint();
        m_hover = colorAt(event->position());
        update();
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            m_done(colorAt(event->position()));
        else
            m_done(QColor());
    }
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Escape)
            m_done(QColor());
    }

private:
    QColor colorAt(const QPointF &at) const
    {
        if (m_image.isNull() || width() <= 0 || height() <= 0)
            return {};
        // The grab is in device pixels, the window in logical ones.
        const int x = std::clamp(int(at.x() * m_image.width() / width()), 0, m_image.width() - 1);
        const int y = std::clamp(int(at.y() * m_image.height() / height()), 0, m_image.height() - 1);
        QColor c = m_image.pixelColor(x, y);
        c.setAlpha(255);
        return c;
    }

    QPixmap m_shot;
    QImage m_image;
    std::function<void(const QColor &)> m_done;
    QPoint m_at;
    QColor m_hover;
};

} // namespace

ScreenColor::ScreenColor(QObject *parent)
    : QObject(parent)
{
    // UI scripts run under Xvfb: no desktop picker may come up and wait.
    if (qEnvironmentVariableIsSet("A1EDIT_SCRIPT"))
        m_backend = "window";
}

ScreenColor::~ScreenColor()
{
    closeOverlays();
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(500);
    }
}

void ScreenColor::setBackend(const QString &backend)
{
    if (backend == m_backend)
        return;
    cancel();
    m_backend = backend;
    emit backendChanged();
}

QStringList ScreenColor::routes() const
{
    if (m_backend == "stub")
        return {"stub"};
    if (m_backend == "window")
        return {"window"};
    QStringList list;
    if (onWayland()) {
#ifdef A1EDIT_PORTAL
        list << "portal";
#endif
        if (!QStandardPaths::findExecutable("hyprpicker").isEmpty())
            list << "hyprpicker";
    } else if (canGrab()) {
        list << "grab";
    }
    list << "window";
    return list;
}

bool ScreenColor::screenWide() const { return routes().first() != "window"; }

QColor ScreenColor::parseHex(const QString &text)
{
    static const QRegularExpression hex("#?([0-9a-fA-F]{6})\\b");
    const QRegularExpressionMatch m = hex.match(text);
    if (!m.hasMatch())
        return {};
    return QColor("#" + m.captured(1));
}

void ScreenColor::pick(const QString &purpose)
{
    if (purpose.isEmpty())
        return;
    cancel();
    ++m_serial;
    m_purpose = purpose;
    m_queue = routes();
    next();
}

// Tries the next route; the last, the Program monitor, always takes it.
void ScreenColor::next()
{
    while (!m_queue.isEmpty()) {
        m_route = m_queue.takeFirst();
        if (m_route == "stub") {
            emit busyChanged();
            return;
        }
        if (m_route == "portal" && tryPortal())
            return;
        if (m_route == "hyprpicker" && tryHyprpicker())
            return;
        if (m_route == "grab" && tryGrab())
            return;
        if (m_route == "window") {
            // Hand over to the in-window eyedropper: its picked() carries
            // the same purpose to the swatch.
            const QString purpose = m_purpose;
            m_purpose.clear();
            emit busyChanged();
            ScopeSource::instance()->startPick(purpose);
            return;
        }
    }
    giveUp();
}

void ScreenColor::finish(const QColor &color)
{
    if (!color.isValid()) {
        giveUp();
        return;
    }
    const QString purpose = m_purpose;
    m_purpose.clear();
    m_queue.clear();
    ++m_serial;
    emit busyChanged();
    emit picked(purpose, color);
}

void ScreenColor::giveUp()
{
    const QString purpose = m_purpose;
    m_purpose.clear();
    m_queue.clear();
    ++m_serial;
    closeOverlays();
    emit busyChanged();
    if (!purpose.isEmpty())
        emit canceled(purpose);
}

void ScreenColor::cancel()
{
    if (m_purpose.isEmpty())
        return;
#ifdef A1EDIT_PORTAL
    if (!m_handle.isEmpty()) {
        // Hyprland's backend keeps its hyprpicker up after Close (it takes
        // all input, so only Esc there ends it); others take it down.
        QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(
            "org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request", "Close"));
        disconnectPortal();
    }
#endif
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->deleteLater();
    }
    giveUp();
}

void ScreenColor::respond(const QString &color)
{
    if (m_route != "stub" || m_purpose.isEmpty())
        return;
    finish(color.isEmpty() ? QColor() : QColor(color));
}

// ---- The desktop portal ------------------------------------------------------------

#ifdef A1EDIT_PORTAL
bool ScreenColor::tryPortal()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    // Listen at the handle the portal will answer on before asking, as the
    // file chooser does (portalfilepicker.cpp).
    const QString token = QString("a1color%1_%2").arg(m_serial).arg(QRandomGenerator::global()->generate());
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    m_handle = QString("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    bus.connect("org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request", "Response", this,
                SLOT(onPortalResponse(uint, QVariantMap)));
    emit busyChanged();

    QDBusMessage message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                          "org.freedesktop.portal.Screenshot", "PickColor");
    message << QString() << QVariantMap{{"handle_token", token}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, 30 * 60 * 1000), this);
    const int serial = m_serial;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, serial] {
        watcher->deleteLater();
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        if (!reply.isError() || serial != m_serial || m_route != "portal")
            return;
        // No portal, or one without PickColor: the next route.
        qInfo("eyedropper: portal PickColor unavailable (%s)", qPrintable(reply.error().message()));
        disconnectPortal();
        next();
    });
    return true;
}

void ScreenColor::disconnectPortal()
{
    if (m_handle.isEmpty())
        return;
    QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request",
                                             "Response", this, SLOT(onPortalResponse(uint, QVariantMap)));
    m_handle.clear();
}

void ScreenColor::onPortalResponse(uint response, const QVariantMap &results)
{
    if (message().path() != m_handle || m_route != "portal")
        return;
    disconnectPortal();
    if (response == 1) { // canceled: Esc
        giveUp();
        return;
    }
    QColor color;
    const QVariant value = results.value("color");
    if (value.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = value.value<QDBusArgument>();
        double r = 0, g = 0, b = 0;
        arg.beginStructure();
        arg >> r >> g >> b;
        arg.endStructure();
        color = QColor::fromRgbF(float(std::clamp(r, 0.0, 1.0)), float(std::clamp(g, 0.0, 1.0)),
                                 float(std::clamp(b, 0.0, 1.0)));
    }
    if (response == 0 && color.isValid()) {
        finish(color);
        return;
    }
    // The backend couldn't pick (no picker behind it): the next route.
    qInfo("eyedropper: portal PickColor answered %u", response);
    next();
}
#else
bool ScreenColor::tryPortal() { return false; }
void ScreenColor::disconnectPortal() {}
#endif

// ---- hyprpicker ---------------------------------------------------------------------

bool ScreenColor::tryHyprpicker()
{
    const QString program = QStandardPaths::findExecutable("hyprpicker");
    if (program.isEmpty())
        return false;
    auto *process = new QProcess(this);
    m_process = process;
    const int serial = m_serial;
    connect(process, &QProcess::errorOccurred, this, [this, process, serial](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        if (serial == m_serial)
            next();
    });
    connect(process, &QProcess::finished, this, [this, process, serial] {
        process->deleteLater();
        if (serial != m_serial)
            return;
        // Esc leaves nothing on stdout: canceled.
        finish(parseHex(QString::fromUtf8(process->readAllStandardOutput())));
    });
    emit busyChanged();
    process->start(program, {"--format=hex", "--no-fancy", "--quiet", "--lowercase-hex"});
    return true;
}

// ---- X11 and Windows: grab the screens ------------------------------------------

bool ScreenColor::tryGrab()
{
    QList<QPair<QScreen *, QPixmap>> shots;
    for (QScreen *screen : QGuiApplication::screens()) {
        const QPixmap shot = screen->grabWindow(0);
        if (!shot.isNull())
            shots.append({screen, shot});
    }
    if (shots.isEmpty())
        return false;
    const int serial = m_serial;
    for (const auto &[screen, shot] : shots) {
        auto *overlay = new GrabOverlay(screen, shot, [this, serial](const QColor &color) {
            if (serial != m_serial)
                return;
            closeOverlays();
            finish(color);
        });
        m_overlays.append(overlay);
        overlay->show();
    }
    // The one under the pointer takes the keys, for Esc.
    QWindow *first = m_overlays.first();
    for (const auto &overlay : std::as_const(m_overlays))
        if (overlay && overlay->geometry().contains(QCursor::pos()))
            first = overlay;
    first->requestActivate();
    first->setKeyboardGrabEnabled(true);
    emit busyChanged();
    return true;
}

void ScreenColor::closeOverlays()
{
    const auto overlays = std::exchange(m_overlays, {});
    for (const auto &overlay : overlays)
        if (overlay) {
            overlay->setKeyboardGrabEnabled(false);
            overlay->hide();
            overlay->deleteLater();
        }
}
