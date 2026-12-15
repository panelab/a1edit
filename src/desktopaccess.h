#pragma once
#include <QObject>
#include <QVariantMap>
#ifdef A1EDIT_PORTAL
#include <QDBusVariant>
#endif
class DesktopAccess : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool highContrast READ highContrast NOTIFY changed)
    Q_PROPERTY(bool reduceMotion READ reduceMotion NOTIFY changed)
    Q_PROPERTY(double textScale READ textScale NOTIFY changed)
    Q_PROPERTY(int cursorSize READ cursorSize NOTIFY changed)
public:
    explicit DesktopAccess(QObject *parent = nullptr, bool listen = true);
    bool highContrast() const { return m_highContrast; }
    bool reduceMotion() const { return m_reduceMotion; }
    double textScale() const { return m_textScale; }
    int cursorSize() const { return m_cursorSize; }
    Q_INVOKABLE bool apply(const QString &group, const QString &key, const QVariant &value);
signals:
    void changed();
#ifdef A1EDIT_PORTAL
private slots: void settingChanged(const QString &group, const QString &key, const QDBusVariant &value);
#endif
private:
    void readPortal();
    bool m_highContrast = false;
    bool m_reduceMotion = false;
    double m_textScale = 1;
    int m_cursorSize = 24;
};
