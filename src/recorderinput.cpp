#include "recorderinput.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QStandardPaths>
#include <algorithm>
#include <cstring>
#include <functional>

#ifdef A1EDIT_PORTAL
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#endif

#ifdef A1EDIT_XCB
#include <xcb/xcb.h>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#include <dxgi.h>
#endif

#ifdef Q_OS_MACOS
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace recinput {

namespace {

constexpr unsigned kCtrl = 1, kShift = 2, kAlt = 4, kSuper = 8;

#ifdef A1EDIT_XCB
QByteArray &displayName()
{
    static QByteArray name;
    return name;
}

// The recorder's own connection, so polling works whatever Qt's platform
// is (the tests run offscreen against Xvfb), and never queues behind the
// GUI's requests.
xcb_connection_t *connection()
{
    static xcb_connection_t *c = nullptr;
    static QByteArray opened;
    static bool tried = false;
    const QByteArray want = displayName().isEmpty() ? qgetenv("DISPLAY") : displayName();
    if (tried && opened == want)
        return c;
    if (c)
        xcb_disconnect(c);
    c = nullptr;
    tried = true;
    opened = want;
    if (want.isEmpty())
        return nullptr;
    c = xcb_connect(want.constData(), nullptr);
    if (xcb_connection_has_error(c)) {
        xcb_disconnect(c);
        c = nullptr;
    }
    return c;
}

xcb_window_t root(xcb_connection_t *c)
{
    return xcb_setup_roots_iterator(xcb_get_setup(c)).data->root;
}
#endif

}

void useDisplay(const QString &display)
{
#ifdef A1EDIT_XCB
    displayName() = display.toLocal8Bit();
#else
    Q_UNUSED(display);
#endif
}

#ifdef A1EDIT_XCB
namespace {
xcb_atom_t atom(xcb_connection_t *c, const char *name)
{
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, uint16_t(strlen(name)), name), nullptr);
    const xcb_atom_t a = r ? r->atom : xcb_atom_t(XCB_ATOM_NONE);
    free(r);
    return a;
}

QByteArray property(xcb_connection_t *c, xcb_window_t w, xcb_atom_t prop, xcb_atom_t type)
{
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, xcb_get_property(c, 0, w, prop, type, 0, 4096), nullptr);
    QByteArray out;
    if (r && r->type != XCB_ATOM_NONE)
        out = QByteArray(static_cast<const char *>(xcb_get_property_value(r)),
                         xcb_get_property_value_length(r));
    free(r);
    return out;
}

WindowInfo x11Window(xcb_connection_t *c, xcb_window_t w, xcb_atom_t netName, xcb_atom_t utf8, xcb_atom_t netPid)
{
    WindowInfo info;
    xcb_get_window_attributes_reply_t *attr = xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, w), nullptr);
    const bool viewable = attr && attr->map_state == XCB_MAP_STATE_VIEWABLE && attr->_class == XCB_WINDOW_CLASS_INPUT_OUTPUT;
    free(attr);
    if (!viewable)
        return info;
    const QByteArray pid = netPid ? property(c, w, netPid, XCB_ATOM_CARDINAL) : QByteArray();
    if (pid.size() >= 4 && *reinterpret_cast<const quint32 *>(pid.constData()) == quint32(QCoreApplication::applicationPid()))
        return info;
    QByteArray title = netName ? property(c, w, netName, utf8) : QByteArray();
    if (title.isEmpty())
        title = property(c, w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING);
    xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(c, xcb_get_geometry(c, w), nullptr);
    if (!g)
        return info;
    xcb_translate_coordinates_reply_t *t =
        xcb_translate_coordinates_reply(c, xcb_translate_coordinates(c, w, root(c), 0, 0), nullptr);
    if (t) {
        info.rect = QRect(t->dst_x, t->dst_y, g->width, g->height);
        free(t);
    }
    free(g);
    info.title = QString::fromUtf8(title);
    info.id = "0x" + QString::number(w, 16);
    return info;
}
}
#endif

#ifdef Q_OS_WIN
namespace {
WindowInfo winWindow(HWND w)
{
    WindowInfo info;
    if (!IsWindowVisible(w) || IsIconic(w) || GetWindow(w, GW_OWNER))
        return info;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId())
        return info;
    wchar_t title[512];
    const int n = GetWindowTextW(w, title, 512);
    RECT r;
    if (n <= 0 || !GetWindowRect(w, &r))
        return info;
    info.title = QString::fromWCharArray(title, n);
    info.rect = QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
    info.id = "0x" + QString::number(quintptr(w), 16);
    return info;
}

BOOL CALLBACK collectWindow(HWND w, LPARAM out)
{
    const WindowInfo info = winWindow(w);
    if (!info.id.isEmpty())
        reinterpret_cast<QVector<WindowInfo> *>(out)->append(info);
    return TRUE;
}
}
#endif

QVector<WindowInfo> windows()
{
    QVector<WindowInfo> out;
#ifdef A1EDIT_XCB
    xcb_connection_t *c = connection();
    if (!c)
        return out;
    const xcb_atom_t netName = atom(c, "_NET_WM_NAME"), utf8 = atom(c, "UTF8_STRING"), netPid = atom(c, "_NET_WM_PID");
    // The window manager's list, bottom to top; without one, the root's
    // mapped children (also bottom to top).
    QVector<xcb_window_t> ids;
    const QByteArray list = property(c, root(c), atom(c, "_NET_CLIENT_LIST_STACKING"), XCB_ATOM_WINDOW);
    for (int i = 0; i + 4 <= list.size(); i += 4)
        ids.append(*reinterpret_cast<const xcb_window_t *>(list.constData() + i));
    if (ids.isEmpty()) {
        xcb_query_tree_reply_t *tree = xcb_query_tree_reply(c, xcb_query_tree(c, root(c)), nullptr);
        if (tree) {
            const xcb_window_t *kids = xcb_query_tree_children(tree);
            ids = QVector<xcb_window_t>(kids, kids + xcb_query_tree_children_length(tree));
            free(tree);
        }
    }
    for (auto it = ids.crbegin(); it != ids.crend(); ++it) {
        const WindowInfo info = x11Window(c, *it, netName, utf8, netPid);
        if (!info.id.isEmpty() && !info.title.isEmpty())
            out.append(info);
    }
#elif defined(Q_OS_WIN)
    EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&out)); // top to bottom
#endif
    out.erase(std::remove_if(out.begin(), out.end(), [](const WindowInfo &w) { return w.rect.width() < 64 || w.rect.height() < 48; }),
              out.end());
    return out;
}

int dxgiOutput(const QRect &desktop, QRect *monitor)
{
#ifdef Q_OS_WIN
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return -1;
    IDXGIAdapter1 *adapter = nullptr;
    int found = -1;
    if (factory->EnumAdapters1(0, &adapter) == S_OK) {
        IDXGIOutput *output = nullptr;
        for (UINT i = 0; found < 0 && adapter->EnumOutputs(i, &output) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_OUTPUT_DESC desc;
            if (SUCCEEDED(output->GetDesc(&desc))) {
                const RECT &r = desc.DesktopCoordinates;
                const QRect rect(r.left, r.top, r.right - r.left, r.bottom - r.top);
                if (desc.AttachedToDesktop && rect.contains(desktop.center())) {
                    found = int(i);
                    if (monitor)
                        *monitor = rect;
                }
            }
            output->Release();
        }
        adapter->Release();
    }
    factory->Release();
    return found;
#else
    Q_UNUSED(desktop);
    Q_UNUSED(monitor);
    return -1;
#endif
}

WindowInfo window(const QString &id)
{
    bool ok = false;
    const quint64 handle = id.toULongLong(&ok, 16);
    if (!ok || !handle)
        return {};
#ifdef A1EDIT_XCB
    if (xcb_connection_t *c = connection())
        return x11Window(c, xcb_window_t(handle), atom(c, "_NET_WM_NAME"), atom(c, "UTF8_STRING"), XCB_ATOM_NONE);
#elif defined(Q_OS_WIN)
    return winWindow(reinterpret_cast<HWND>(quintptr(handle)));
#endif
    return {};
}

bool x11Pointer(QPoint *position)
{
#ifdef A1EDIT_XCB
    xcb_connection_t *c = connection();
    if (!c)
        return false;
    xcb_query_pointer_reply_t *r = xcb_query_pointer_reply(c, xcb_query_pointer(c, root(c)), nullptr);
    if (!r)
        return false;
    if (position)
        *position = QPoint(r->root_x, r->root_y);
    free(r);
    return true;
#else
    Q_UNUSED(position);
    return false;
#endif
}

bool canPollButtons()
{
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return true;
#elif defined(A1EDIT_XCB)
    return connection() != nullptr;
#else
    return false;
#endif
}

bool canPollKeys()
{
#ifdef Q_OS_WIN
    return true;
#elif defined(Q_OS_MACOS)
    // Input Monitoring (Privacy & Security), granted per app.
    return CGPreflightListenEventAccess();
#elif defined(A1EDIT_XCB)
    return connection() != nullptr;
#else
    return false;
#endif
}

bool requestKeyAccess()
{
#ifdef Q_OS_MACOS
    // Asks once (macOS shows its own prompt and lists the app under Input
    // Monitoring); the answer takes effect on the next launch.
    return CGPreflightListenEventAccess() || CGRequestListenEventAccess();
#else
    return canPollKeys();
#endif
}

unsigned buttons()
{
#ifdef Q_OS_WIN
    unsigned b = 0;
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) b |= 1;
    if (GetAsyncKeyState(VK_RBUTTON) & 0x8000) b |= 2;
    if (GetAsyncKeyState(VK_MBUTTON) & 0x8000) b |= 4;
    return b;
#elif defined(Q_OS_MACOS)
    unsigned b = 0;
    if (CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft)) b |= 1;
    if (CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonRight)) b |= 2;
    if (CGEventSourceButtonState(kCGEventSourceStateCombinedSessionState, kCGMouseButtonCenter)) b |= 4;
    return b;
#elif defined(A1EDIT_XCB)
    xcb_connection_t *c = connection();
    if (!c)
        return 0;
    xcb_query_pointer_reply_t *r = xcb_query_pointer_reply(c, xcb_query_pointer(c, root(c)), nullptr);
    if (!r)
        return 0;
    unsigned b = 0;
    if (r->mask & XCB_KEY_BUT_MASK_BUTTON_1) b |= 1;
    if (r->mask & XCB_KEY_BUT_MASK_BUTTON_3) b |= 2;
    if (r->mask & XCB_KEY_BUT_MASK_BUTTON_2) b |= 4;
    free(r);
    return b;
#else
    return 0;
#endif
}

QString modifierPrefix(unsigned bits, bool mac)
{
    QString s;
    if (mac) {
        // As a Mac names them, in its order.
        if (bits & kSuper) s += "Control+";
        if (bits & kAlt) s += "Option+";
        if (bits & kShift) s += "Shift+";
        if (bits & kCtrl) s += "Cmd+";
        return s;
    }
    if (bits & kCtrl) s += "Ctrl+";
    if (bits & kAlt) s += "Alt+";
    if (bits & kShift) s += "Shift+";
    if (bits & kSuper) s += "Super+";
    return s;
}

QString keysymName(unsigned sym, unsigned *modifierBit)
{
    if (modifierBit)
        *modifierBit = 0;
    switch (sym) {
    case 0xffe3: case 0xffe4: if (modifierBit) *modifierBit = kCtrl; return {};
    case 0xffe1: case 0xffe2: if (modifierBit) *modifierBit = kShift; return {};
    case 0xffe9: case 0xffea: case 0xff7e: case 0xfe03: if (modifierBit) *modifierBit = kAlt; return {};
    case 0xffeb: case 0xffec: case 0xffe7: case 0xffe8: if (modifierBit) *modifierBit = kSuper; return {};
    default: break;
    }
    if (sym >= 'a' && sym <= 'z')
        return QString(QChar(char(sym - 'a' + 'A')));
    if ((sym >= 'A' && sym <= 'Z') || (sym >= '0' && sym <= '9'))
        return QString(QChar(char(sym)));
    if (sym >= 0xffbe && sym <= 0xffc9) // F1..F12
        return QString("F%1").arg(sym - 0xffbe + 1);
    static const QHash<unsigned, QString> named{
        {0xff0d, "Enter"}, {0xff8d, "Enter"}, {0xff1b, "Esc"}, {0xff08, "Backspace"}, {0xff09, "Tab"}, {0x20, "Space"},
        {0xffff, "Delete"}, {0xff50, "Home"}, {0xff51, "Left"}, {0xff52, "Up"}, {0xff53, "Right"}, {0xff54, "Down"},
        {0xff55, "Page Up"}, {0xff56, "Page Down"}, {0xff57, "End"}, {0xff63, "Insert"}, {0x2d, "-"}, {0x3d, "="},
        {0x5b, "["}, {0x5d, "]"}, {0x3b, ";"}, {0x27, "'"}, {0x60, "`"}, {0x5c, "\\"}, {0x2c, ","}, {0x2e, "."}, {0x2f, "/"}};
    return named.value(sym);
}

QString virtualKeyName(int vk, unsigned *modifierBit)
{
    if (modifierBit)
        *modifierBit = 0;
    switch (vk) {
    case 0xa2: case 0xa3: if (modifierBit) *modifierBit = kCtrl; return {};
    case 0xa0: case 0xa1: if (modifierBit) *modifierBit = kShift; return {};
    case 0xa4: case 0xa5: if (modifierBit) *modifierBit = kAlt; return {};
    case 0x5b: case 0x5c: if (modifierBit) *modifierBit = kSuper; return {};
    default: break;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        return QString(QChar(char(vk)));
    if (vk >= 0x70 && vk <= 0x7b)
        return QString("F%1").arg(vk - 0x70 + 1);
    static const QHash<int, QString> named{
        {0x0d, "Enter"}, {0x1b, "Esc"}, {0x08, "Backspace"}, {0x09, "Tab"}, {0x20, "Space"}, {0x21, "Page Up"},
        {0x22, "Page Down"}, {0x23, "End"}, {0x24, "Home"}, {0x25, "Left"}, {0x26, "Up"}, {0x27, "Right"},
        {0x28, "Down"}, {0x2d, "Insert"}, {0x2e, "Delete"}, {0xbd, "-"}, {0xbb, "="}, {0xdb, "["}, {0xdd, "]"},
        {0xba, ";"}, {0xde, "'"}, {0xc0, "`"}, {0xdc, "\\"}, {0xbc, ","}, {0xbe, "."}, {0xbf, "/"}};
    return named.value(vk);
}

QString macKeyName(int code, unsigned *modifierBit)
{
    if (modifierBit)
        *modifierBit = 0;
    // Command is the shortcut modifier (Qt's Ctrl), Control is Qt's Meta.
    switch (code) {
    case 0x37: case 0x36: if (modifierBit) *modifierBit = kCtrl; return {};
    case 0x38: case 0x3c: if (modifierBit) *modifierBit = kShift; return {};
    case 0x3a: case 0x3d: if (modifierBit) *modifierBit = kAlt; return {};
    case 0x3b: case 0x3e: if (modifierBit) *modifierBit = kSuper; return {};
    default: break;
    }
    // kVK_ codes name key positions on an ANSI keyboard.
    static const QHash<int, QString> named{
        {0x00, "A"}, {0x01, "S"}, {0x02, "D"}, {0x03, "F"}, {0x04, "H"}, {0x05, "G"}, {0x06, "Z"}, {0x07, "X"},
        {0x08, "C"}, {0x09, "V"}, {0x0b, "B"}, {0x0c, "Q"}, {0x0d, "W"}, {0x0e, "E"}, {0x0f, "R"}, {0x10, "Y"},
        {0x11, "T"}, {0x12, "1"}, {0x13, "2"}, {0x14, "3"}, {0x15, "4"}, {0x16, "6"}, {0x17, "5"}, {0x18, "="},
        {0x19, "9"}, {0x1a, "7"}, {0x1b, "-"}, {0x1c, "8"}, {0x1d, "0"}, {0x1e, "]"}, {0x1f, "O"}, {0x20, "U"},
        {0x21, "["}, {0x22, "I"}, {0x23, "P"}, {0x24, "Enter"}, {0x25, "L"}, {0x26, "J"}, {0x27, "'"}, {0x28, "K"},
        {0x29, ";"}, {0x2a, "\\"}, {0x2b, ","}, {0x2c, "/"}, {0x2d, "N"}, {0x2e, "M"}, {0x2f, "."}, {0x30, "Tab"},
        {0x31, "Space"}, {0x32, "`"}, {0x33, "Backspace"}, {0x35, "Esc"}, {0x4c, "Enter"}, {0x72, "Insert"},
        {0x73, "Home"}, {0x74, "Page Up"}, {0x75, "Delete"}, {0x77, "End"}, {0x79, "Page Down"}, {0x7b, "Left"},
        {0x7c, "Right"}, {0x7d, "Down"}, {0x7e, "Up"}, {0x7a, "F1"}, {0x78, "F2"}, {0x63, "F3"}, {0x76, "F4"},
        {0x60, "F5"}, {0x61, "F6"}, {0x62, "F7"}, {0x64, "F8"}, {0x65, "F9"}, {0x6d, "F10"}, {0x67, "F11"},
        {0x6f, "F12"}};
    return named.value(code);
}

KeyPoller::KeyPoller()
{
#ifdef A1EDIT_XCB
    xcb_connection_t *c = connection();
    if (!c)
        return;
    const xcb_setup_t *setup = xcb_get_setup(c);
    m_minCode = setup->min_keycode;
    const int count = setup->max_keycode - setup->min_keycode + 1;
    xcb_get_keyboard_mapping_reply_t *mapping =
        xcb_get_keyboard_mapping_reply(c, xcb_get_keyboard_mapping(c, setup->min_keycode, uint8_t(count)), nullptr);
    if (!mapping)
        return;
    const xcb_keysym_t *syms = xcb_get_keyboard_mapping_keysyms(mapping);
    m_syms.resize(count);
    for (int k = 0; k < count; ++k)
        m_syms[k] = syms[k * mapping->keysyms_per_keycode];
    free(mapping);
#endif
}

KeyPoller::~KeyPoller() = default;

void KeyPoller::setStop(unsigned x11Keysym, unsigned windowsKey, unsigned macKey, unsigned modifiers)
{
    m_stopKeysym = x11Keysym;
    m_stopWindows = windowsKey;
    m_stopMac = macKey;
    m_stopMods = modifiers & 0xf;
}

QStringList KeyPoller::poll()
{
    QStringList pressed;
    m_stop = false;
    QVector<unsigned char> now;
    // name(code) and its modifier bit, per platform.
    std::function<QString(int, unsigned *)> name;
    int stopCode = -1;
#ifdef Q_OS_WIN
    now.resize(256);
    for (int vk = 8; vk < 256; ++vk)
        now[vk] = (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
    name = [](int code, unsigned *bit) { return virtualKeyName(code, bit); };
    stopCode = int(m_stopWindows);
#elif defined(Q_OS_MACOS)
    // Without Input Monitoring every key reads as up.
    if (!CGPreflightListenEventAccess())
        return pressed;
    now.resize(128);
    for (int k = 0; k < 128; ++k)
        now[k] = CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState, CGKeyCode(k)) ? 1 : 0;
    name = [](int code, unsigned *bit) { return macKeyName(code, bit); };
    stopCode = int(m_stopMac);
#elif defined(A1EDIT_XCB)
    xcb_connection_t *c = connection();
    if (!c || m_syms.isEmpty())
        return pressed;
    xcb_query_keymap_reply_t *r = xcb_query_keymap_reply(c, xcb_query_keymap(c), nullptr);
    if (!r)
        return pressed;
    now.resize(256);
    for (int k = 0; k < 256; ++k)
        now[k] = (r->keys[k / 8] >> (k % 8)) & 1;
    free(r);
    name = [this](int code, unsigned *bit) {
        const int i = code - m_minCode;
        return i >= 0 && i < m_syms.size() ? keysymName(m_syms[i], bit) : (*bit = 0, QString());
    };
    for (int i = 0; i < m_syms.size(); ++i)
        if (m_syms[i] == m_stopKeysym)
            stopCode = i + m_minCode;
#else
    return pressed;
#endif
    // Modifiers as held now, then the keys that went down since last time.
    unsigned mods = 0;
    for (int k = 0; k < now.size(); ++k) {
        if (!now[k])
            continue;
        unsigned bit = 0;
        name(k, &bit);
        mods |= bit;
    }
    m_modifiers = mods;
    if (!m_first && m_last.size() == now.size()) {
        for (int k = 0; k < now.size(); ++k) {
            if (!now[k] || m_last[k])
                continue;
            if (k == stopCode && (mods & 0xf) == m_stopMods) {
                m_stop = true;
                continue;
            }
            unsigned bit = 0;
            const QString n = name(k, &bit);
            if (!n.isEmpty())
                pressed.append(modifierPrefix(mods) + n);
        }
    }
    m_first = false;
    m_last = now;
    return pressed;
}

// ---- KWin -------------------------------------------------------------------------------

KWinCursor::KWinCursor(QObject *parent) : QObject(parent) {}

KWinCursor::~KWinCursor()
{
    stop();
}

QString KWinCursor::script(const QString &service)
{
    // KWin 6 (workspace.cursorPos); KWin 5.24+ has the same names.
    return QString("function a1send() {\n"
                   "    var p = workspace.cursorPos;\n"
                   "    callDBus(\"%1\", \"/cursor\", \"org.a1edit.Cursor\", \"move\", p.x, p.y);\n"
                   "}\n"
                   "workspace.cursorPosChanged.connect(a1send);\n"
                   "a1send();\n")
        .arg(service);
}

bool KWinCursor::start()
{
#ifdef A1EDIT_PORTAL
    if (m_running)
        return true;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface() || !bus.interface()->isServiceRegistered("org.kde.KWin"))
        return false;
    m_service = QString("org.a1edit.Cursor.p%1").arg(QCoreApplication::applicationPid());
    m_plugin = QString("a1edit-cursor-%1").arg(QCoreApplication::applicationPid());
    if (!bus.registerService(m_service))
        return false;
    if (!bus.registerObject("/cursor", this, QDBusConnection::ExportScriptableSlots)) {
        bus.unregisterService(m_service);
        return false;
    }
    m_file = QDir::tempPath() + "/" + m_plugin + ".js";
    QFile file(m_file);
    if (!file.open(QIODevice::WriteOnly)) {
        stop();
        return false;
    }
    file.write(script(m_service).toUtf8());
    file.close();
    QDBusInterface scripting("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", bus);
    // A script left by an earlier run of this pid goes first.
    scripting.call("unloadScript", m_plugin);
    const QDBusReply<int> id = scripting.call("loadScript", m_file, m_plugin);
    if (!id.isValid() || id.value() < 0) {
        stop();
        return false;
    }
    // KWin 6 and late 5 put the script at /Scripting/ScriptN, older 5 at /N.
    bool ran = false;
    for (const QString &path : {QString("/Scripting/Script%1").arg(id.value()), QString("/%1").arg(id.value())}) {
        const QDBusMessage reply =
            bus.call(QDBusMessage::createMethodCall("org.kde.KWin", path, "org.kde.kwin.Script", "run"));
        if (reply.type() == QDBusMessage::ReplyMessage) {
            ran = true;
            break;
        }
    }
    if (!ran) {
        stop();
        return false;
    }
    m_running = true;
    return true;
#else
    return false;
#endif
}

void KWinCursor::stop()
{
#ifdef A1EDIT_PORTAL
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!m_plugin.isEmpty() && bus.isConnected()) {
        QDBusInterface scripting("org.kde.KWin", "/Scripting", "org.kde.kwin.Scripting", bus);
        if (scripting.isValid())
            scripting.asyncCall("unloadScript", m_plugin);
    }
    if (!m_service.isEmpty()) {
        bus.unregisterObject("/cursor");
        bus.unregisterService(m_service);
    }
#endif
    if (!m_file.isEmpty())
        QFile::remove(m_file);
    m_service.clear();
    m_plugin.clear();
    m_file.clear();
    m_running = false;
}

void KWinCursor::move(int x, int y)
{
    emit moved(QPointF(x, y));
}

void KWinCursor::move(double x, double y)
{
    emit moved(QPointF(x, y));
}

}
