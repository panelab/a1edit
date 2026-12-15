#pragma once
#include <QObject>
#include <QPointF>
#include <QPointer>
class QQuickItem;
class QQuickWindow;
class QWindow;
class PointerScrub : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
public:
    explicit PointerScrub(QObject *parent = nullptr); ~PointerScrub() override;
    bool active() const { return m_window != nullptr; }
    Q_INVOKABLE bool begin(QQuickItem *item, qreal x, qreal y);
    Q_INVOKABLE void end();
    void relativeMotion(double dx, double dy);
    struct Wl;
signals:
    void moved(qreal dx, qreal dy, int modifiers); void activeChanged();
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    bool beginWayland(QQuickWindow *window, QPointF at);
    void endWayland(); void releaseLock();
    bool beginWrap(QWindow *window);
    QPointer<QWindow> m_window;
    bool m_wayland = false;
    QPointF m_last;
    QPointF m_at;
    QPointer<QQuickItem> m_drawn;
    Wl *m_wl = nullptr;
};
