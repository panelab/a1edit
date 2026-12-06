#include "globalshortcut.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QRandomGenerator>

#ifdef A1EDIT_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

#ifdef A1EDIT_XCB
#include <QtGui/qguiapplication_platform.h>
#include <xcb/xcb.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#endif

namespace {

constexpr unsigned kF10Keysym = 0xffc7; // XK_F10
constexpr int kInputF10 = 68;           // KEY_F10 in linux/input-event-codes.h
#ifdef Q_OS_WIN
constexpr int kWindowsId = 0xA1ED;
#endif

#ifdef A1EDIT_PORTAL
// One shortcut as the portal takes it: (sa{sv}).
struct PortalShortcut {
    QString id;
    QVariantMap properties;
};

QDBusArgument &operator<<(QDBusArgument &argument, const PortalShortcut &s)
{
    argument.beginStructure();
    argument << s.id << s.properties;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalShortcut &s)
{
    argument.beginStructure();
    argument >> s.id >> s.properties;
    argument.endStructure();
    return argument;
}
#endif

}

#ifdef A1EDIT_PORTAL
Q_DECLARE_METATYPE(PortalShortcut)

// Catches the portal's signals for one shortcut: each request's Response
// and the shortcut's Activated.
class PortalListener : public QObject {
    Q_OBJECT
public:
    PortalListener(GlobalShortcut *owner, QString id) : QObject(owner), m_owner(owner), m_id(std::move(id)) {}

    // Waits for the Response on `handle` (connected before the call, so a
    // quick answer isn't missed), then calls `next`.
    void expect(const QString &handle, std::function<void(uint, const QVariantMap &)> next)
    {
        m_handle = handle;
        m_next = std::move(next);
        QDBusConnection::sessionBus().connect("org.freedesktop.portal.Desktop", handle, "org.freedesktop.portal.Request",
                                              "Response", this, SLOT(onResponse(uint, QVariantMap)));
    }
    void listen()
    {
        QDBusConnection::sessionBus().connect("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                              "org.freedesktop.portal.GlobalShortcuts", "Activated", this,
                                              SLOT(onActivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));
    }
    QString session;

public slots:
    void onResponse(uint response, const QVariantMap &results)
    {
        QDBusConnection::sessionBus().disconnect("org.freedesktop.portal.Desktop", m_handle, "org.freedesktop.portal.Request",
                                                 "Response", this, SLOT(onResponse(uint, QVariantMap)));
        auto next = std::move(m_next);
        if (next)
            next(response, results);
    }
    void onActivated(const QDBusObjectPath &sessionPath, const QString &id, qulonglong, const QVariantMap &)
    {
        if (sessionPath.path() == session && id == m_id)
            m_owner->fire();
    }

private:
    GlobalShortcut *m_owner;
    QString m_id, m_handle;
    std::function<void(uint, const QVariantMap &)> m_next;
};

namespace {

// The object path a request with `token` will have (the portal's rule:
// the sender's unique name without the colon, dots as underscores).
QString requestPath(const QString &token)
{
    QString sender = QDBusConnection::sessionBus().baseService().mid(1);
    sender.replace('.', '_');
    return "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
}

QString newToken()
{
    return QString("a1edit%1").arg(QRandomGenerator::global()->generate());
}

}
#endif

#ifdef Q_OS_MACOS
static OSStatus carbonHotKey(EventHandlerCallRef, EventRef, void *data)
{
    static_cast<GlobalShortcut *>(data)->fire();
    return noErr;
}
#endif

GlobalShortcut::GlobalShortcut(const QString &id, const QString &description, QObject *parent)
    : QObject(parent), m_id(id), m_description(description)
{
}

GlobalShortcut::~GlobalShortcut()
{
    disable();
}

QString GlobalShortcut::text()
{
#ifdef Q_OS_MACOS
    return QStringLiteral("⌘⇧F10");
#else
    return QStringLiteral("Ctrl+Shift+F10");
#endif
}

bool GlobalShortcut::x11Matches(unsigned state)
{
    // Control (4) and Shift (1); not Alt (Mod1, 8) or Super (Mod4, 64).
    // Num Lock (Mod2) and Caps Lock (Lock) don't matter.
    return (state & (4u | 1u | 8u | 64u)) == (4u | 1u);
}

bool GlobalShortcut::inputMatches(int code, unsigned modifiers)
{
    return code == kInputF10 && (modifiers & 0xfu) == (1u | 2u);
}

void GlobalShortcut::fire()
{
    // Off the native callback's stack, in the event loop.
    QMetaObject::invokeMethod(this, &GlobalShortcut::activated, Qt::QueuedConnection);
}

bool GlobalShortcut::enable()
{
    if (enabled())
        return true;
#ifdef Q_OS_WIN
    if (RegisterHotKey(nullptr, kWindowsId, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F10)) {
        QCoreApplication::instance()->installNativeEventFilter(this);
        m_method = "windows";
        return true;
    }
    return false;
#elif defined(Q_OS_MACOS)
    EventTypeSpec spec{kEventClassKeyboard, kEventHotKeyPressed};
    EventHandlerRef handler = nullptr;
    if (InstallEventHandler(GetApplicationEventTarget(), NewEventHandlerUPP(carbonHotKey), 1, &spec, this, &handler) != noErr)
        return false;
    EventHotKeyRef ref = nullptr;
    const EventHotKeyID hotKeyId{'a1ed', 1};
    if (RegisterEventHotKey(kVK_F10, cmdKey | shiftKey, hotKeyId, GetApplicationEventTarget(), 0, &ref) != noErr) {
        RemoveEventHandler(handler);
        return false;
    }
    m_carbonHandler = handler;
    m_carbonRef = ref;
    m_method = "macos";
    return true;
#else
    const QString platform = QGuiApplication::platformName();
    if (platform == "xcb" && enableX11())
        return true;
    if (platform.startsWith("wayland") || qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland")
        return enablePortal();
    return false;
#endif
}

void GlobalShortcut::disable()
{
    if (m_method.isEmpty())
        return;
#ifdef Q_OS_WIN
    if (m_method == "windows") {
        UnregisterHotKey(nullptr, kWindowsId);
        QCoreApplication::instance()->removeNativeEventFilter(this);
    }
#endif
#ifdef Q_OS_MACOS
    if (m_carbonRef)
        UnregisterEventHotKey(static_cast<EventHotKeyRef>(m_carbonRef));
    if (m_carbonHandler)
        RemoveEventHandler(static_cast<EventHandlerRef>(m_carbonHandler));
    m_carbonRef = m_carbonHandler = nullptr;
#endif
    if (m_method == "x11")
        disableX11();
#ifdef A1EDIT_PORTAL
    if (m_method == "portal") {
        if (!m_portalSession.isEmpty())
            QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", m_portalSession,
                                                                                   "org.freedesktop.portal.Session", "Close"));
        m_portalSession.clear();
        if (m_portalListener)
            m_portalListener->deleteLater();
        m_portalListener = nullptr;
    }
#endif
    m_method.clear();
}

bool GlobalShortcut::enablePortal()
{
#ifdef A1EDIT_PORTAL
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalShortcut>();
        qDBusRegisterMetaType<QList<PortalShortcut>>();
        return true;
    }();
    Q_UNUSED(registered);
    auto *listener = new PortalListener(this, m_id);
    m_portalListener = listener;
    m_method = "portal";
    const QString token = newToken();
    listener->expect(requestPath(token), [this, listener](uint response, const QVariantMap &results) {
        if (response != 0 || m_portalListener != listener) {
            if (m_portalListener == listener)
                disable();
            return;
        }
        m_portalSession = results.value("session_handle").toString();
        listener->session = m_portalSession;
        const QString bindToken = newToken();
        listener->expect(requestPath(bindToken), [this, listener](uint bound, const QVariantMap &) {
            if (m_portalListener != listener)
                return;
            if (bound != 0) {
                disable();
                return;
            }
            listener->listen();
        });
        QDBusMessage bind = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                           "org.freedesktop.portal.GlobalShortcuts", "BindShortcuts");
        const QList<PortalShortcut> shortcuts{
            {m_id, {{"description", m_description}, {"preferred_trigger", QStringLiteral("CTRL+SHIFT+F10")}}}};
        bind << QVariant::fromValue(QDBusObjectPath(m_portalSession)) << QVariant::fromValue(shortcuts) << QString()
             << QVariantMap{{"handle_token", bindToken}};
        QDBusConnection::sessionBus().asyncCall(bind);
    });
    QDBusMessage create = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                                         "org.freedesktop.portal.GlobalShortcuts", "CreateSession");
    create << QVariantMap{{"handle_token", token}, {"session_handle_token", newToken()}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(create), listener);
    connect(watcher, &QDBusPendingCallWatcher::finished, listener, [this, watcher, listener] {
        watcher->deleteLater();
        // No GlobalShortcuts on this desktop's portal.
        if (watcher->isError() && m_portalListener == listener)
            disable();
    });
    // A bus without the portal can answer with the error at once.
    return enabled();
#else
    return false;
#endif
}

bool GlobalShortcut::enableX11()
{
#ifdef A1EDIT_XCB
    auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t *c = x11 ? x11->connection() : nullptr;
    if (!c)
        return false;
    const xcb_setup_t *setup = xcb_get_setup(c);
    const xcb_screen_t *screen = xcb_setup_roots_iterator(setup).data;
    // The key code that types F10 on this keyboard.
    const xcb_keycode_t min = setup->min_keycode, max = setup->max_keycode;
    xcb_get_keyboard_mapping_reply_t *mapping =
        xcb_get_keyboard_mapping_reply(c, xcb_get_keyboard_mapping(c, min, uint8_t(max - min + 1)), nullptr);
    if (!mapping)
        return false;
    const xcb_keysym_t *syms = xcb_get_keyboard_mapping_keysyms(mapping);
    const int per = mapping->keysyms_per_keycode;
    xcb_keycode_t code = 0;
    for (int k = min; k <= max && !code; ++k)
        if (syms[(k - min) * per] == kF10Keysym)
            code = xcb_keycode_t(k);
    free(mapping);
    if (!code)
        return false;
    // Grabbed with and without Num Lock and Caps Lock; another client
    // holding it (BadAccess) means no.
    bool ok = true;
    for (const uint16_t locks : {uint16_t(0), uint16_t(XCB_MOD_MASK_2), uint16_t(XCB_MOD_MASK_LOCK), uint16_t(XCB_MOD_MASK_2 | XCB_MOD_MASK_LOCK)}) {
        xcb_generic_error_t *error = xcb_request_check(
            c, xcb_grab_key_checked(c, 1, screen->root, uint16_t(XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_SHIFT | locks), code,
                                    XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC));
        if (error) {
            free(error);
            ok = false;
        }
    }
    m_keycode = code;
    if (!ok) {
        disableX11();
        m_keycode = 0;
        return false;
    }
    QCoreApplication::instance()->installNativeEventFilter(this);
    m_method = "x11";
    return true;
#else
    return false;
#endif
}

void GlobalShortcut::disableX11()
{
#ifdef A1EDIT_XCB
    auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t *c = x11 ? x11->connection() : nullptr;
    if (c && m_keycode) {
        const xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
        for (const uint16_t locks : {uint16_t(0), uint16_t(XCB_MOD_MASK_2), uint16_t(XCB_MOD_MASK_LOCK), uint16_t(XCB_MOD_MASK_2 | XCB_MOD_MASK_LOCK)})
            xcb_ungrab_key(c, xcb_keycode_t(m_keycode), screen->root, uint16_t(XCB_MOD_MASK_CONTROL | XCB_MOD_MASK_SHIFT | locks));
        xcb_flush(c);
    }
    QCoreApplication::instance()->removeNativeEventFilter(this);
#endif
}

bool GlobalShortcut::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result)
{
    Q_UNUSED(result);
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG") {
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message == WM_HOTKEY && msg->wParam == WPARAM(kWindowsId)) {
            fire();
            return true;
        }
    }
#endif
#ifdef A1EDIT_XCB
    if (eventType == "xcb_generic_event_t" && m_method == "x11") {
        const auto *event = static_cast<const xcb_generic_event_t *>(message);
        if ((event->response_type & ~0x80) == XCB_KEY_PRESS) {
            const auto *key = reinterpret_cast<const xcb_key_press_event_t *>(event);
            if (key->detail == m_keycode && x11Matches(key->state)) {
                fire();
                return true;
            }
        }
    }
#endif
    Q_UNUSED(eventType);
    Q_UNUSED(message);
    return false;
}

#ifdef A1EDIT_PORTAL
#include "globalshortcut.moc"
#endif
