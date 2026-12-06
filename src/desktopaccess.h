#pragma once

#include <QObject>
#include <QVariantMap>
#ifdef A1EDIT_PORTAL
#include <QDBusVariant>
#endif

// The desktop's accessibility settings the interface follows: high
// contrast, reduced motion, text scale and cursor size. On Linux they come
// from the XDG desktop portal (org.freedesktop.appearance and GNOME's
// interface keys), read once asynchronously and then kept by the portal's
// SettingChanged signal, so nothing is polled. XCURSOR_SIZE and
// QT_SCALE_FACTOR-style environment overrides count as well.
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

    // One portal setting (namespace, key, value) applied; true if it changed
    // anything. Public for tests.
    Q_INVOKABLE bool apply(const QString &group, const QString &key, const QVariant &value);

signals:
    void changed();

#ifdef A1EDIT_PORTAL
private slots:
    void settingChanged(const QString &group, const QString &key, const QDBusVariant &value);
#endif

private:
    void readPortal();
    bool m_highContrast = false;
    bool m_reduceMotion = false;
    double m_textScale = 1;
    int m_cursorSize = 24;
};
