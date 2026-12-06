#include "desktopaccess.h"

#include <QtGlobal>
#include <algorithm>
#include <cmath>

#ifdef A1EDIT_PORTAL
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#endif

#ifdef A1EDIT_PORTAL
namespace {
const char *kService = "org.freedesktop.portal.Desktop";
const char *kPath = "/org/freedesktop/portal/desktop";
const char *kInterface = "org.freedesktop.portal.Settings";
}
#endif

DesktopAccess::DesktopAccess(QObject *parent, bool listen)
    : QObject(parent)
{
    bool ok = false;
    const int size = qEnvironmentVariableIntValue("XCURSOR_SIZE", &ok);
    if (ok && size >= 8 && size <= 256)
        m_cursorSize = size;
    if (listen)
        readPortal();
}

bool DesktopAccess::apply(const QString &group, const QString &key, const QVariant &raw)
{
    QVariant value = raw;
#ifdef A1EDIT_PORTAL
    // Read() wraps the value in one more variant than ReadAll() does.
    while (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>())
        value = value.value<QDBusVariant>().variant();
#endif
    const bool contrast = m_highContrast, motion = m_reduceMotion;
    const double scale = m_textScale;
    const int cursor = m_cursorSize;
    if (group == "org.freedesktop.appearance" && key == "contrast")
        m_highContrast = value.toUInt() == 1;
    else if (group == "org.gnome.desktop.a11y.interface" && key == "high-contrast")
        m_highContrast = value.toBool();
    else if (group == "org.freedesktop.appearance" && key == "reduced-motion")
        m_reduceMotion = value.toUInt() == 1;
    else if (group == "org.gnome.desktop.interface" && key == "enable-animations")
        m_reduceMotion = !value.toBool();
    else if (group == "org.gnome.desktop.interface" && key == "text-scaling-factor")
        m_textScale = std::clamp(value.toDouble() > 0 ? value.toDouble() : 1.0, 0.75, 3.0);
    else if (group == "org.gnome.desktop.interface" && key == "cursor-size")
        m_cursorSize = std::clamp(value.toInt() > 0 ? value.toInt() : 24, 8, 256);
    else
        return false;
    const bool differs = contrast != m_highContrast || motion != m_reduceMotion || std::abs(scale - m_textScale) > 1e-6
                         || cursor != m_cursorSize;
    if (differs)
        emit changed();
    return differs;
}

void DesktopAccess::readPortal()
{
#ifdef A1EDIT_PORTAL
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    bus.connect(kService, kPath, kInterface, "SettingChanged", this,
                SLOT(settingChanged(QString, QString, QDBusVariant)));
    // Each key asked for on its own: ReadAll's namespace globs differ
    // between portal versions, and a missing key just errors.
    const QList<QPair<QString, QString>> keys{{"org.freedesktop.appearance", "contrast"},
                                              {"org.freedesktop.appearance", "reduced-motion"},
                                              {"org.gnome.desktop.a11y.interface", "high-contrast"},
                                              {"org.gnome.desktop.interface", "enable-animations"},
                                              {"org.gnome.desktop.interface", "text-scaling-factor"},
                                              {"org.gnome.desktop.interface", "cursor-size"}};
    for (const auto &[group, key] : keys) {
        QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, "Read");
        call << group << key;
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 2000), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, group, key](QDBusPendingCallWatcher *w) {
            const QDBusPendingReply<QDBusVariant> reply = *w;
            if (!reply.isError())
                apply(group, key, QVariant::fromValue(reply.value()));
            w->deleteLater();
        });
    }
#endif
}

#ifdef A1EDIT_PORTAL
void DesktopAccess::settingChanged(const QString &group, const QString &key, const QDBusVariant &value)
{
    apply(group, key, value.variant());
}
#endif
