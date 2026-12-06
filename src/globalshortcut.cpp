#include "globalshortcut.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <cstring>
#include <QKeySequence>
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

GlobalShortcut::Key GlobalShortcut::parse(const QString &sequence)
{
    Key k;
    const QKeySequence keys = QKeySequence::fromString(sequence, QKeySequence::PortableText);
    if (keys.count() != 1)
        return k;
    const QKeyCombination combo = keys[0];
    const Qt::KeyboardModifiers mods = combo.keyboardModifiers();
    const int key = combo.key();
    QString name; // the portal's (xkb) key name
    bool needsModifier = false;
    // Linux input codes for letters, by keyboard row.
    static const char *rows[] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const int rowStart[] = {16, 30, 44};
    // macOS virtual key codes (HIToolbox Events.h): A to Z, 0 to 9, F1 to F12.
    static const unsigned macLetters[26] = {0x00, 0x0B, 0x08, 0x02, 0x0E, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25, 0x2E,
                                            0x2D, 0x1F, 0x23, 0x0C, 0x0F, 0x01, 0x11, 0x20, 0x09, 0x0D, 0x07, 0x10, 0x06};
    static const unsigned macDigits[10] = {0x1D, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C, 0x19};
    static const unsigned macF[12] = {0x7A, 0x78, 0x63, 0x76, 0x60, 0x61, 0x62, 0x64, 0x65, 0x6D, 0x67, 0x6F};
    if (key >= Qt::Key_F1 && key <= Qt::Key_F12) {
        const int n = key - Qt::Key_F1;
        k.x11Keysym = 0xffbe + unsigned(n);
        k.windowsKey = 0x70 + unsigned(n);
        k.macKey = macF[n];
        k.inputCode = n < 10 ? 59 + n : 87 + (n - 10);
        name = QString("F%1").arg(n + 1);
    } else if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        const char c = char('A' + (key - Qt::Key_A));
        k.x11Keysym = unsigned(c - 'A' + 'a');
        k.windowsKey = unsigned(c);
        k.macKey = macLetters[c - 'A'];
        for (int r = 0; r < 3; ++r)
            if (const char *at = std::strchr(rows[r], c))
                k.inputCode = rowStart[r] + int(at - rows[r]);
        name = QString(QChar(c).toLower());
        needsModifier = true;
    } else if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        const int d = key - Qt::Key_0;
        k.x11Keysym = unsigned('0' + d);
        k.windowsKey = unsigned('0' + d);
        k.macKey = macDigits[d];
        k.inputCode = d == 0 ? 11 : 1 + d;
        name = QString::number(d);
        needsModifier = true;
    } else {
        struct Named {
            int qt;
            unsigned x11, windows, mac;
            int input;
            const char *portal;
            bool modifier;
        };
        static const Named named[] = {
            {Qt::Key_Space, 0x20, 0x20, 0x31, 57, "space", true},
            {Qt::Key_Insert, 0xff63, 0x2D, 0x72, 110, "Insert", false},
            {Qt::Key_Delete, 0xffff, 0x2E, 0x75, 111, "Delete", false},
            {Qt::Key_Home, 0xff50, 0x24, 0x73, 102, "Home", false},
            {Qt::Key_End, 0xff57, 0x23, 0x77, 107, "End", false},
            {Qt::Key_PageUp, 0xff55, 0x21, 0x74, 104, "Page_Up", false},
            {Qt::Key_PageDown, 0xff56, 0x22, 0x79, 109, "Page_Down", false},
            {Qt::Key_Pause, 0xff13, 0x13, 0x71, 119, "Pause", false},           // F15 on a Mac keyboard
            {Qt::Key_Print, 0xff61, 0x2C, 0x69, 99, "Print", false},            // F13
            {Qt::Key_ScrollLock, 0xff14, 0x91, 0x6B, 70, "Scroll_Lock", false}, // F14
        };
        const Named *found = nullptr;
        for (const Named &n : named)
            if (n.qt == key)
                found = &n;
        if (!found)
            return k;
        k.x11Keysym = found->x11;
        k.windowsKey = found->windows;
        k.macKey = found->mac;
        k.inputCode = found->input;
        name = QString::fromLatin1(found->portal);
        needsModifier = found->modifier;
    }
    if (needsModifier && !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return k;
    QStringList portal;
    if (mods & Qt::ControlModifier) {
        k.x11Mods |= 4;
        k.windowsMods |= 0x2;
        k.macMods |= 0x100; // Qt's Ctrl is Command on macOS
        k.inputMods |= 1;
        portal << "CTRL";
    }
    if (mods & Qt::AltModifier) {
        k.x11Mods |= 8;
        k.windowsMods |= 0x1;
        k.macMods |= 0x800;
        k.inputMods |= 4;
        portal << "ALT";
    }
    if (mods & Qt::ShiftModifier) {
        k.x11Mods |= 1;
        k.windowsMods |= 0x4;
        k.macMods |= 0x200;
        k.inputMods |= 2;
        portal << "SHIFT";
    }
    if (mods & Qt::MetaModifier) {
        k.x11Mods |= 64;
        k.windowsMods |= 0x8;
        k.macMods |= 0x1000; // Qt's Meta is Control on macOS
        k.inputMods |= 8;
        portal << "LOGO";
    }
    portal << name;
    k.portal = portal.join('+');
    k.sequence = keys.toString(QKeySequence::PortableText);
    k.valid = true;
    return k;
}

GlobalShortcut::GlobalShortcut(const QString &id, const QString &description, QObject *parent)
    : QObject(parent), m_id(id), m_description(description), m_key(parse(QString::fromLatin1(kDefault)))
{
}

bool GlobalShortcut::setKey(const QString &sequence)
{
    const Key key = parse(sequence);
    if (!key.valid)
        return false;
    if (key.sequence == m_key.sequence)
        return true;
    const bool was = enabled();
    if (was)
        disable();
    m_key = key;
    if (was)
        enable();
    return true;
}

GlobalShortcut::~GlobalShortcut()
{
    disable();
}

QString GlobalShortcut::text() const
{
    return text(m_key.sequence);
}

QString GlobalShortcut::text(const QString &sequence)
{
    // Native text: "⌘⇧F10" on macOS, "Ctrl+Shift+F10" elsewhere.
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

bool GlobalShortcut::x11Matches(unsigned state) const
{
    // Exactly the key's Shift, Control, Alt (Mod1) and Super (Mod4); Num
    // Lock (Mod2) and Caps Lock (Lock) don't matter.
    return (state & (4u | 1u | 8u | 64u)) == m_key.x11Mods;
}

bool GlobalShortcut::inputMatches(int code, unsigned modifiers) const
{
    return m_key.valid && code == m_key.inputCode && (modifiers & 0xfu) == m_key.inputMods;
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
    if (RegisterHotKey(nullptr, kWindowsId, m_key.windowsMods | MOD_NOREPEAT, m_key.windowsKey)) {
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
    if (RegisterEventHotKey(m_key.macKey, m_key.macMods, hotKeyId, GetApplicationEventTarget(), 0, &ref) != noErr) {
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
            {m_id, {{"description", m_description}, {"preferred_trigger", m_key.portal}}}};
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
        if (syms[(k - min) * per] == m_key.x11Keysym)
            code = xcb_keycode_t(k);
    free(mapping);
    if (!code)
        return false;
    // Grabbed with and without Num Lock and Caps Lock; another client
    // holding it (BadAccess) means no.
    bool ok = true;
    for (const uint16_t locks : {uint16_t(0), uint16_t(XCB_MOD_MASK_2), uint16_t(XCB_MOD_MASK_LOCK), uint16_t(XCB_MOD_MASK_2 | XCB_MOD_MASK_LOCK)}) {
        xcb_generic_error_t *error = xcb_request_check(
            c, xcb_grab_key_checked(c, 1, screen->root, uint16_t(m_key.x11Mods | locks), code,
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
            xcb_ungrab_key(c, xcb_keycode_t(m_keycode), screen->root, uint16_t(m_key.x11Mods | locks));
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
