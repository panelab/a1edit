#include "loopback.h"

#include <QElapsedTimer>
#include <QFile>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#endif

#include <vector>

#ifndef Q_OS_MACOS // macOS: loopback_mac.mm

Loopback::Loopback() = default;

Loopback::~Loopback() { stop(); }

#ifdef Q_OS_WIN
namespace {
template<typename T>
struct Com {
    T *p = nullptr;
    ~Com() { if (p) p->Release(); }
    T **operator&() { return &p; }
    T *operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct ComInit {
    bool ok;
    ComInit() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComInit() { if (ok) CoUninitialize(); }
};

bool defaultOutput(IMMDevice **device)
{
    Com<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                reinterpret_cast<void **>(&enumerator))))
        return false;
    return SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device));
}

void put32(QFile &f, quint32 v) { f.write(reinterpret_cast<const char *>(&v), 4); }
}
#endif

bool Loopback::available()
{
#ifdef Q_OS_WIN
    ComInit com;
    Com<IMMDevice> device;
    return defaultOutput(&device);
#else
    return false;
#endif
}

bool Loopback::start(const QString &wavPath)
{
    stop();
#ifdef Q_OS_WIN
    m_stop = false;
    m_ok = false;
    m_frames = 0;
    m_started = 0;
    m_thread = std::thread([this, wavPath] { run(wavPath); });
    // The device opens in a few milliseconds; wait so the file starts with
    // the take (and a failure is known now).
    QElapsedTimer t;
    t.start();
    while (m_started.load() == 0 && t.elapsed() < 2000)
        QThread::msleep(1);
    if (m_started.load() != 1) {
        stop();
        return false;
    }
    return true;
#else
    Q_UNUSED(wavPath);
    return false;
#endif
}

bool Loopback::running() const { return m_thread.joinable(); }

void Loopback::stop()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

void Loopback::run(QString path)
{
#ifdef Q_OS_WIN
    ComInit com;
    Com<IMMDevice> device;
    Com<IAudioClient> client;
    Com<IAudioCaptureClient> capture;
    WAVEFORMATEX *format = nullptr;
    const auto failed = [this, &format] {
        if (format)
            CoTaskMemFree(format);
        m_started = -1;
    };
    if (!com.ok || !defaultOutput(&device)
        || FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&client)))
        || FAILED(client->GetMixFormat(&format))) {
        failed();
        return;
    }
    // A second of buffer: the thread wakes every 10 ms.
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, format, nullptr))
        || FAILED(client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void **>(&capture)))) {
        failed();
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        failed();
        return;
    }
    const quint32 fmtSize = sizeof(WAVEFORMATEX) + format->cbSize;
    const int frameBytes = format->nBlockAlign;
    const quint32 rate = format->nSamplesPerSec;
    file.write("RIFF", 4);
    put32(file, 0); // sizes filled in at the end
    file.write("WAVEfmt ", 8);
    put32(file, fmtSize);
    file.write(reinterpret_cast<const char *>(format), fmtSize);
    file.write("data", 4);
    const qint64 dataSizeAt = file.pos();
    put32(file, 0);
    CoTaskMemFree(format);
    format = nullptr;

    if (FAILED(client->Start())) {
        file.close();
        QFile::remove(path);
        m_started = -1;
        return;
    }
    m_ok = true;
    m_started = 1;
    QElapsedTimer clock;
    clock.start();
    qint64 written = 0;
    std::vector<char> silence;
    const auto writeSilence = [&](qint64 frames) {
        silence.assign(size_t(frames * frameBytes), 0);
        file.write(silence.data(), qint64(silence.size()));
        written += frames;
    };
    qint64 lastPacket = 0; // ms on the clock
    while (!m_stop.load()) {
        Sleep(10);
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE *data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr)))
                break;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                writeSilence(frames);
            else {
                file.write(reinterpret_cast<const char *>(data), qint64(frames) * frameBytes);
                written += frames;
            }
            capture->ReleaseBuffer(frames);
            lastPacket = clock.elapsed();
        }
        // Nothing playing: no packets for a while. Keep the file as long
        // as the clock says, 50 ms behind so a packet arriving late still
        // fits in order. Not while packets flow, so the sound card's clock
        // drifting from this one never puts silence inside a sound.
        if (clock.elapsed() - lastPacket > 100) {
            const qint64 due = clock.nsecsElapsed() * rate / 1000000000LL - rate / 20;
            if (due > written)
                writeSilence(due - written);
        }
        m_frames = written;
    }
    client->Stop();
    // Up to the moment it stopped.
    const qint64 due = clock.nsecsElapsed() * rate / 1000000000LL;
    if (due > written)
        writeSilence(due - written);
    m_frames = written;
    const qint64 end = file.pos();
    file.seek(4);
    put32(file, quint32(end - 8));
    file.seek(dataSizeAt);
    put32(file, quint32(end - dataSizeAt - 4));
    file.close();
#else
    Q_UNUSED(path);
    m_started = -1;
#endif
}

#endif
