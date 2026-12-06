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
// The key is set as a Qt key sequence (A1 140: Preferences rebinds it);
// Ctrl+Shift+F10 by default, Cmd+Shift+F10 on macOS where Qt's Ctrl is
// Command. The recorder also watches for it in the input devices it reads
// (Linux, the input group), so it works on a desktop without any of these.
class GlobalShortcut : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    // A key sequence in each backend's terms. Modifier bits for `input`:
    // 1 Ctrl, 2 Shift, 4 Alt, 8 Super (Meta).
    struct Key {
        bool valid = false;
        QString sequence;       // portable text, "Ctrl+Shift+F10"
        QString portal;         // the portal's trigger, "CTRL+SHIFT+F10"
        unsigned x11Keysym = 0;
        unsigned x11Mods = 0;   // X modifier mask: Shift 1, Control 4, Mod1 8, Mod4 64
        unsigned windowsKey = 0;
        unsigned windowsMods = 0; // MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4, MOD_WIN 8
        unsigned macKey = 0;      // kVK_ code
        unsigned macMods = 0;     // cmdKey 0x100, shiftKey 0x200, optionKey 0x800, controlKey 0x1000
        int inputCode = -1;       // linux/input-event-codes.h
        unsigned inputMods = 0;
    };
    // The keys it can take: F1 to F12, letters, digits, Space, Insert,
    // Delete, Home, End, Page Up, Page Down, Pause, Print and Scroll Lock;
    // letters, digits and Space need a modifier (they'd steal typing).
    static Key parse(const QString &sequence);
    static constexpr const char *kDefault = "Ctrl+Shift+F10";

    explicit GlobalShortcut(const QString &id, const QString &description, QObject *parent = nullptr);
    ~GlobalShortcut() override;

    // A new key (re-registered when enabled); false, keeping the old one,
    // when it can't be a global shortcut.
    bool setKey(const QString &sequence);
    const Key &key() const { return m_key; }

    // Registers it; false where no method works (the portal answers later:
    // method() is "portal" while it is asked, "" if it refuses).
    bool enable();
    void disable();
    bool enabled() const { return !m_method.isEmpty(); }
    // "portal", "x11", "windows", "macos" or "" (none).
    QString method() const { return m_method; }
    // The key as shown: "Ctrl+Shift+F10", "⌘⇧F10".
    QString text() const;
    static QString text(const QString &sequence);

    // X11 key state (modifier mask) that counts as the shortcut's
    // modifiers, ignoring Num Lock (Mod2) and Caps Lock (Lock).
    bool x11Matches(unsigned state) const;
    // A Linux input key code with the modifier bits the recorder tracks.
    bool inputMatches(int code, unsigned modifiers) const;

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
    Key m_key;
    QString m_portalSession;
    QObject *m_portalListener = nullptr;
    unsigned m_keycode = 0;
    void *m_carbonRef = nullptr;
    void *m_carbonHandler = nullptr;
};
