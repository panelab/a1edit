#pragma once

#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QObject>

// Key releases for QML, which its Shortcuts never report: Premiere's
// momentary tools (hold a tool's key to use it, let go to get the last tool
// back) need to know when the key comes up. A held key's auto-repeats are
// left out; `released` carries the key as a shortcut would name it ("C").
class KeyWatch : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

signals:
    void released(const QString &key);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            // Each window in the chain sees the same release: report it once.
            if (!key->isAutoRepeat() && (key->timestamp() != m_lastTime || key->key() != m_lastKey)) {
                m_lastTime = key->timestamp();
                m_lastKey = key->key();
                emit released(QKeySequence(key->key()).toString());
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    quint64 m_lastTime = 0;
    int m_lastKey = 0;
};
