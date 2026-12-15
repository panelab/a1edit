#pragma once
#include <QObject>
#include <QPixmap>
#include <QPointF>
class QQuickItem;
class TrimCursors : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    Q_INVOKABLE void apply(QQuickItem *item, const QString &kind, bool head) const;
    Q_INVOKABLE bool save(const QString &kind, bool head, const QString &path) const;
    Q_INVOKABLE void setCursorSize(int pixels);
    static int cursorSize();
    static QPixmap pixmap(const QString &kind, bool head = false);
    Q_INVOKABLE int cursorShapeAt(QQuickItem *anyItem, double sceneX, double sceneY) const;
    Q_INVOKABLE QPointF pointerIn(QQuickItem *item) const;
    static bool drawnInWindow();
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private slots: void heldChanged();
};
