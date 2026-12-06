#pragma once

#include <QString>

#include <atomic>
#include <memory>
#include <thread>

// What the computer plays, recorded as a WAV file, one per take segment:
//
//   Windows  WASAPI loopback on the default output (A1 136), in the
//            device's own format (usually 48 kHz float stereo). ffmpeg has
//            no WASAPI input, and DirectShow only sees a loopback device
//            when one is installed. WASAPI sends nothing while nothing
//            plays, so gaps are filled with silence by the clock.
//   macOS    ScreenCaptureKit's audio (A1 137, macOS 13 and later; the
//            screen recording permission covers it), 48 kHz float stereo,
//            this app's own sound left out. Gaps are filled from the
//            buffers' timestamps (loopback_mac.mm).
//
// Either way the file stays as long as the take and in step with the
// screen. Elsewhere available() is false and start() fails.
class Loopback {
public:
    Loopback();
    ~Loopback();
    // Whether there's an output device to record.
    static bool available();
    bool start(const QString &wavPath);
    // Finishes the file (its header's sizes); waits for the thread.
    void stop();
    bool running() const;
    // Set by the thread: false if the device couldn't be opened.
    bool ok() const { return m_ok.load(); }
    // Frames written (for the tests).
    qint64 frames() const { return m_frames.load(); }

private:
    void run(QString path);
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_ok{false};
    std::atomic<qint64> m_frames{0};
    std::atomic<int> m_started{0}; // 0 waiting, 1 running, -1 failed
    void *m_mac = nullptr;         // macOS: the capture (loopback_mac.mm)
};
