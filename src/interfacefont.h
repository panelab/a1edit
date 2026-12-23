#pragma once

#include <QFont>
#include <QObject>
#include <QStringList>
#include <functional>

// The interface's font (Preferences > Appearance > Interface font).
// "" is the platform's best: SF Pro (the system's) on macOS, the bundled
// Inter on Windows and Linux, whose own fonts differ from one machine to the
// next. "system" is the desktop's font, anything else a family by name.
class InterfaceFont : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString family READ family NOTIFY familyChanged)
    Q_PROPERTY(QStringList bundled READ bundledFamilies CONSTANT)

public:
    // `base` carries the size and hinting; `system` answers the desktop's
    // family, asked once and only when it is needed (on Linux it is a call to
    // the settings portal).
    InterfaceFont(const QFont &base, std::function<QString()> system, QObject *parent = nullptr);

    QString family() const { return m_family; }
    void choose(const QString &choice);
    QString resolve(const QString &choice);
    // Where the items to update live (the engine's root objects).
    void setRoots(std::function<QObjectList()> roots) { m_roots = std::move(roots); }

    static QStringList bundledFamilies();
    // Registers a bundled family the first time it is asked for; false for
    // any other family. From any thread: titles and exports use them too.
    static bool loadBundled(const QString &family);

    // A canvas draws its colours itself: draw them all again (theme changed).
    Q_INVOKABLE void repaintCanvases();

signals:
    void familyChanged();

private:
    QString systemFamily();
    void visit(const std::function<void(QObject *)> &each) const;

    QFont m_base;
    std::function<QString()> m_system;
    std::function<QObjectList()> m_roots;
    QString m_systemFamily, m_family;
};
