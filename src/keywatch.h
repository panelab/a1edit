#pragma once
#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QObject>
class KeyWatch : public QObject {
    Q_OBJECT
    Q_PROPERTY(int modifiers READ modifiers NOTIFY modifiersChanged)
public:
    using QObject::QObject;
    int modifiers() const { return m_modifiers; }
signals:
    void released(const QString &key); void modifiersChanged();
public:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            int mods = int(key->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
            const int own = key->key() == Qt::Key_Shift ? int(Qt::ShiftModifier) : key->key() == Qt::Key_Control ? int(Qt::ControlModifier)
                          : key->key() == Qt::Key_Alt ? int(Qt::AltModifier) : key->key() == Qt::Key_Meta ? int(Qt::MetaModifier) : 0;
            if (own) mods = event->type() == QEvent::KeyPress ? (mods | own) : (mods & ~own);
            setModifiers(mods);
        } else if (event->type() == QEvent::ApplicationDeactivate) { setModifiers(0); }
        if (event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (!key->isAutoRepeat() && (key->timestamp() != m_lastTime || key->key() != m_lastKey)) {
                m_lastTime = key->timestamp(); m_lastKey = key->key(); emit released(QKeySequence(key->key()).toString());
            }
        }
        return QObject::eventFilter(watched, event);
    }
    void releaseAll() { setModifiers(0); }
private:
    void setModifiers(int mods) {
        if (mods == m_modifiers) return;
        m_modifiers = mods; emit modifiersChanged();
    }
    int m_modifiers = 0;
    quint64 m_lastTime = 0;
    int m_lastKey = 0;
};
