#pragma once
#include <QString>
#include <atomic>
#include <memory>
#include <thread>
class Loopback {
public:
    Loopback(); ~Loopback();
    static bool available();
    bool start(const QString &wavPath);
    void stop();
    bool running() const;
    bool ok() const { return m_ok.load(); }
    qint64 frames() const { return m_frames.load(); }
private:
    void run(QString path);
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_ok{false};
    std::atomic<qint64> m_frames{0};
    std::atomic<int> m_started{0};
    void *m_mac = nullptr;
};
