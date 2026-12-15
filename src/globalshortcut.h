#pragma once
#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QString>
class GlobalShortcut : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    struct Key {
        bool valid = false;
        QString sequence;
        QString portal;
        unsigned x11Keysym = 0; unsigned x11Mods = 0; unsigned windowsKey = 0; unsigned windowsMods = 0; unsigned macKey = 0; unsigned macMods = 0;
        int inputCode = -1;
        unsigned inputMods = 0;
    };
    static Key parse(const QString &sequence);
    static constexpr const char *kDefault = "Ctrl+Shift+F10";
    explicit GlobalShortcut(const QString &id, const QString &description, QObject *parent = nullptr); ~GlobalShortcut() override;
    bool setKey(const QString &sequence);
    const Key &key() const { return m_key; }
    bool enable();
    void disable();
    bool enabled() const { return !m_method.isEmpty(); }
    QString method() const { return m_method; }
    QString text() const;
    static QString text(const QString &sequence);
    bool x11Matches(unsigned state) const;
    bool inputMatches(int code, unsigned modifiers) const;
    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;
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
    unsigned m_keycode = 0; void *m_carbonRef = nullptr; void *m_carbonHandler = nullptr;
};
