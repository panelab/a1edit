#pragma once

#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

// Where the recorder's sidecar gets the pointer, clicks and keys from when
// it can't read /dev/input or Hyprland's socket (A1 46):
//
//   X11      QCursor::pos for the pointer, xcb_query_pointer for the
//            buttons, xcb_query_keymap for the keys.
//   Windows  QCursor::pos, GetAsyncKeyState for buttons and keys.
//   macOS    QCursor::pos, CGEventSourceButtonState for the buttons; keys
//            need Input Monitoring, so none.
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
// Bits: 1 left, 2 right, 4 middle. 0 where they can't be read.
unsigned buttons();
// Whether buttons() and KeyPoller work on this platform and session.
bool canPollButtons();
bool canPollKeys();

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
    // Whether the last poll saw Ctrl+Shift+F10 go down (kept out of the
    // returned keys), for the recorder's stop key.
    bool stopPressed() const { return m_stop; }

private:
    unsigned m_modifiers = 0;
    bool m_stop = false;
    bool m_first = true;
    QVector<unsigned char> m_last;
    QVector<unsigned> m_syms; // X11: the first keysym of each key code
    int m_minCode = 0;
};

// An X keysym or a Windows virtual key as the sidecar names it; empty for
// modifiers and keys it doesn't show. Bits for modifiers via the out arg.
QString keysymName(unsigned keysym, unsigned *modifierBit = nullptr);
QString virtualKeyName(int vk, unsigned *modifierBit = nullptr);
// "Ctrl+Alt+Shift+Super+" for the bits.
QString modifierPrefix(unsigned bits);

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
