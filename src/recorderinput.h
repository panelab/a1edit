#pragma once
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>
namespace recinput {
void useDisplay(const QString &display);
bool x11Pointer(QPoint *position);
struct WindowInfo {
    QString id;
    QString title;
    QRect rect;
};
QVector<WindowInfo> windows();
WindowInfo window(const QString &id);
int dxgiOutput(const QRect &desktop, QRect *monitor = nullptr);
unsigned buttons();
bool canPollButtons();
bool canPollKeys();
bool requestKeyAccess();
class KeyPoller {
public:
    KeyPoller(); ~KeyPoller();
    QStringList poll();
    unsigned modifiers() const { return m_modifiers; }
    void setStop(unsigned x11Keysym, unsigned windowsKey, unsigned macKey, unsigned modifiers);
    bool stopPressed() const { return m_stop; }
private:
    unsigned m_modifiers = 0;
    bool m_stop = false;
    unsigned m_stopKeysym = 0xffc7, m_stopWindows = 0x79, m_stopMac = 0x6d, m_stopMods = 1 | 2;
    bool m_first = true;
    QVector<unsigned char> m_last;
    QVector<unsigned> m_syms;
    int m_minCode = 0;
};
QString keysymName(unsigned keysym, unsigned *modifierBit = nullptr);
QString virtualKeyName(int vk, unsigned *modifierBit = nullptr);
QString macKeyName(int code, unsigned *modifierBit = nullptr);
#ifdef Q_OS_MACOS
QString modifierPrefix(unsigned bits, bool mac = true);
#else
QString modifierPrefix(unsigned bits, bool mac = false);
#endif
class KWinCursor : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.a1edit.Cursor")
public:
    explicit KWinCursor(QObject *parent = nullptr); ~KWinCursor() override;
    bool start();
    void stop();
    bool running() const { return m_running; }
    QString service() const { return m_service; }
    static QString script(const QString &service);
public slots: Q_SCRIPTABLE void move(int x, int y);
    Q_SCRIPTABLE void move(double x, double y);
signals:
    void moved(QPointF position);
private:
    QString m_service, m_plugin, m_file;
    bool m_running = false;
};
}
