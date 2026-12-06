#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QString>

// One system-wide shortcut (A1 47: stop recording from anywhere), pressed
// while another app has the focus:
//
//   Wayland  the desktop portal's GlobalShortcuts (KDE, GNOME 48+, Hyprland's
//            portal): the desktop may ask the user to confirm or rebind it.
//   X11      a passive grab of the key on the root window (XGrabKey), with
//            and without Num Lock and Caps Lock.
//   Windows  RegisterHotKey.
//   macOS    Carbon's RegisterEventHotKey, which needs no Accessibility
//            permission.
//
// Ctrl+Shift+F10 (Cmd+Shift+F10 on macOS). The recorder also watches for
// it in the input devices it already reads (Linux, the input group), so it
// works on a desktop without any of these.
class GlobalShortcut : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit GlobalShortcut(const QString &id, const QString &description, QObject *parent = nullptr);
    ~GlobalShortcut() override;

    // Registers it; false where no method works (the portal answers later:
    // method() is "portal" while it is asked, "" if it refuses).
    bool enable();
    void disable();
    bool enabled() const { return !m_method.isEmpty(); }
    // "portal", "x11", "windows", "macos" or "" (none).
    QString method() const { return m_method; }
    // The key as shown: "Ctrl+Shift+F10", "⌘⇧F10".
    static QString text();

    // X11 key state (modifier mask) that counts as the shortcut: Control
    // and Shift, ignoring Num Lock (Mod2) and Caps Lock (Lock).
    static bool x11Matches(unsigned state);
    // A Linux input key code with the modifier bits the recorder tracks
    // (1 Ctrl, 2 Shift, 4 Alt, 8 Super).
    static bool inputMatches(int code, unsigned modifiers);

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

    // Called by the Carbon handler and the portal's signal.
    void fire();

signals:
    void activated();

private:
    bool enablePortal();
    bool enableX11();
    void disableX11();

    QString m_id, m_description, m_method;
    QString m_portalSession;
    QObject *m_portalListener = nullptr;
    unsigned m_keycode = 0;
    void *m_carbonRef = nullptr;
    void *m_carbonHandler = nullptr;
};
