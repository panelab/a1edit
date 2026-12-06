#pragma once

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

// Where the recorder's sidecar gets the pointer, clicks and keys from when
// it can't read /dev/input or Hyprland's socket (A1 46):
//
//   X11      QCursor::pos for the pointer, xcb_query_pointer for the
//            buttons, xcb_query_keymap for the keys.
//   Windows  QCursor::pos, GetAsyncKeyState for buttons and keys.
//   macOS    QCursor::pos, CGEventSourceButtonState for the buttons,
//            CGEventSourceKeyState for the keys once the app has Input
//            Monitoring (requestKeyAccess asks for it).
//   KDE      on Wayland, a KWin script that sends the pointer over D-Bus
//            (KWinCursor below).
//
// Everything here is polled at the sidecar's rate (60 Hz) and only while
// recording.
namespace recinput {

// The X display the X11 polling reads (default $DISPLAY), set by the
// recorder for the display it records.
void useDisplay(const QString &display);
// X11: the pointer on the root window, in the display's pixels.
bool x11Pointer(QPoint *position);
// A top-level window the recorder can follow (A1 139): X11 by window id
// (x11grab's window_id), Windows by its title (gdigrab's title=). Its
// rectangle is in the desktop's pixels, for the sidecar.
struct WindowInfo {
    QString id;    // X11: "0x2a00007"; Windows: the HWND in hex
    QString title;
    QRect rect;
};
// The windows on the desktop, front to back where known; not this app's,
// minimized or tiny ones. Empty where it can't list them (Wayland, macOS).
QVector<WindowInfo> windows();
WindowInfo window(const QString &id);
// Windows (A1 138): the DXGI output of the default adapter (the one
// ffmpeg's ddagrab opens) that shows the middle of this desktop
// rectangle, with that output's rectangle; -1 where there's none.
int dxgiOutput(const QRect &desktop, QRect *monitor = nullptr);
// Bits: 1 left, 2 right, 4 middle. 0 where they can't be read.
unsigned buttons();
// Whether buttons() and KeyPoller work on this platform and session.
bool canPollButtons();
bool canPollKeys();
// macOS: asks for Input Monitoring if not granted (the system's prompt,
// once); elsewhere canPollKeys().
bool requestKeyAccess();

// Keys pressed since the last poll, as the sidecar names them ("Ctrl+S").
// The first poll only takes the state, so held keys don't count.
class KeyPoller {
public:
    KeyPoller();
    ~KeyPoller();
    QStringList poll();
    // The modifier bits held at the last poll (1 Ctrl, 2 Shift, 4 Alt,
    // 8 Super), as Recorder::readInput tracks them.
    unsigned modifiers() const { return m_modifiers; }
    // The recorder's stop key (GlobalShortcut::Key's X keysym, Windows
    // key, kVK_ code and input modifier bits): kept out of the returned
    // keys, and stopPressed() says whether the last poll saw it go down.
    void setStop(unsigned x11Keysym, unsigned windowsKey, unsigned macKey, unsigned modifiers);
    bool stopPressed() const { return m_stop; }

private:
    unsigned m_modifiers = 0;
    bool m_stop = false;
    unsigned m_stopKeysym = 0xffc7, m_stopWindows = 0x79, m_stopMac = 0x6d, m_stopMods = 1 | 2; // Ctrl+Shift+F10
    bool m_first = true;
    QVector<unsigned char> m_last;
    QVector<unsigned> m_syms; // X11: the first keysym of each key code
    int m_minCode = 0;
};

// An X keysym or a Windows virtual key as the sidecar names it; empty for
// modifiers and keys it doesn't show. Bits for modifiers via the out arg.
QString keysymName(unsigned keysym, unsigned *modifierBit = nullptr);
QString virtualKeyName(int vk, unsigned *modifierBit = nullptr);
// A macOS kVK_ key code; Command counts as Ctrl and Control as Super, as
// in Qt.
QString macKeyName(int code, unsigned *modifierBit = nullptr);
// "Ctrl+Alt+Shift+Super+" for the bits; on a Mac "Control+Option+Shift+Cmd+".
#ifdef Q_OS_MACOS
QString modifierPrefix(unsigned bits, bool mac = true);
#else
QString modifierPrefix(unsigned bits, bool mac = false);
#endif

// KDE Plasma on Wayland: loads a KWin script that calls back with the
// pointer's position whenever it moves, in the desktop's logical pixels.
class KWinCursor : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.a1edit.Cursor")
public:
    explicit KWinCursor(QObject *parent = nullptr);
    ~KWinCursor() override;
    // False where there is no KWin to ask.
    bool start();
    void stop();
    bool running() const { return m_running; }
    QString service() const { return m_service; }
    // The script KWin runs, for the tests.
    static QString script(const QString &service);

public slots:
    Q_SCRIPTABLE void move(int x, int y);
    Q_SCRIPTABLE void move(double x, double y);

signals:
    void moved(QPointF position);

private:
    QString m_service, m_plugin, m_file;
    bool m_running = false;
};

}
