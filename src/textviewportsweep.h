#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
class QQuickWindow;
class TextViewportSweep : public QObject {
public:
    explicit TextViewportSweep(QQuickWindow *window);
    int sweep();
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    QPointer<QQuickWindow> m_window;
    QElapsedTimer m_since;
    bool m_queued = false;
};
