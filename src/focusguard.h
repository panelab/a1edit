#pragma once
#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickItem>
#include <QQuickWindow>
class FocusGuard : public QObject {
public:
    using QObject::QObject;
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() != QEvent::MouseButtonPress) return false;
        auto *window = qobject_cast<QQuickWindow *>(watched);
        if (!window) return false;
        QQuickItem *focus = window->activeFocusItem();
        if (!focus || !(focus->inherits("QQuickTextInput") || focus->inherits("QQuickTextEdit"))) return false;
        const QPointF scene = static_cast<QMouseEvent *>(event)->scenePosition();
        if (!focus->contains(focus->mapFromScene(scene))) focus->setFocus(false);
        return false;
    }
};
