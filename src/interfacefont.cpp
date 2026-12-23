#include "interfacefont.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QHash>
#include <QMutex>
#include <QQuickItem>
#include <QSet>

namespace {
struct Bundled {
    const char *family;
    const char *files[3];
};
// Regular, semibold and bold: the weights the interface uses.
constexpr Bundled kBundled[] = {
    {"Inter", {"Inter-Regular", "Inter-SemiBold", "Inter-Bold"}},
    {"Source Sans 3", {"SourceSans3-Regular", "SourceSans3-Semibold", "SourceSans3-Bold"}},
    {"Open Sans", {"OpenSans-Regular", "OpenSans-SemiBold", "OpenSans-Bold"}},
};
}

InterfaceFont::InterfaceFont(const QFont &base, std::function<QString()> system, QObject *parent)
    : QObject(parent), m_base(base), m_system(std::move(system))
{
}

QStringList InterfaceFont::bundledFamilies()
{
    QStringList out;
    for (const Bundled &b : kBundled)
        out.append(QString::fromLatin1(b.family));
    return out;
}

bool InterfaceFont::loadBundled(const QString &family)
{
    static QMutex mutex;
    static QHash<QString, bool> loaded;
    for (const Bundled &b : kBundled) {
        if (family != QLatin1String(b.family))
            continue;
        QMutexLocker lock(&mutex);
        if (const auto it = loaded.constFind(family); it != loaded.constEnd())
            return *it;
        bool ok = true;
        for (const char *file : b.files)
            ok = QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/%1.ttf").arg(QLatin1String(file))) >= 0 && ok;
        loaded.insert(family, ok);
        return ok;
    }
    return false;
}

QString InterfaceFont::systemFamily()
{
    if (m_systemFamily.isEmpty())
        m_systemFamily = m_system();
    return m_systemFamily;
}

QString InterfaceFont::resolve(const QString &choice)
{
    if (choice == QLatin1String("system"))
        return systemFamily();
    if (choice.isEmpty()) {
#ifndef Q_OS_MACOS
        if (loadBundled(QStringLiteral("Inter")))
            return QStringLiteral("Inter");
#endif
        return systemFamily();
    }
    if (loadBundled(choice))
        return choice;
    // One since uninstalled: the system's, not whatever Qt puts in its place.
    // (QFontInfo opens the one font; hasFamily would list every one.)
    return QFontInfo(QFont(choice)).family().compare(choice, Qt::CaseInsensitive) == 0 ? choice : systemFamily();
}

void InterfaceFont::choose(const QString &choice)
{
    const QString before = m_family, now = resolve(choice);
    if (now == before)
        return;
    m_family = now;
    QFont font = m_base;
    font.setFamily(now);
    QGuiApplication::setFont(font);
    emit familyChanged();
    if (before.isEmpty())
        return;
    // Text that names no family took the application's font when it was made
    // and keeps it: moved over here. One showing a family of its own (a font
    // list's samples) is left alone.
    visit([&](QObject *object) {
        const QVariant value = object->property("font");
        if (value.typeId() != QMetaType::QFont)
            return;
        QFont own = value.value<QFont>();
        if (own.family() != before)
            return;
        own.setFamily(now);
        object->setProperty("font", own);
    });
    repaintCanvases();
}

void InterfaceFont::visit(const std::function<void(QObject *)> &each) const
{
    if (!m_roots)
        return;
    QSet<QObject *> seen;
    QObjectList open = m_roots();
    while (!open.isEmpty()) {
        QObject *object = open.takeLast();
        if (!object || seen.contains(object))
            continue;
        seen.insert(object);
        each(object);
        open.append(object->children());
        if (auto *item = qobject_cast<QQuickItem *>(object))
            for (QQuickItem *child : item->childItems())
                open.append(child);
    }
}

void InterfaceFont::repaintCanvases()
{
    visit([](QObject *object) {
        if (object->inherits("QQuickCanvasItem"))
            QMetaObject::invokeMethod(object, "requestPaint");
    });
}
