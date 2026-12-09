#include "srtstream.h"
#include <QPointer>
#include <cstring>

#include "compositor.h"
#include "player.h"

#include <QCoreApplication>
#include <QDir>
#include <QPainter>
#include <QFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cmath>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {

constexpr int kRate = 48000;

// The mix on its way from the audio device's thread to the stream's clock:
// two seconds of stereo, written under a try-lock (never waiting on the
// device's thread), read by the clock thread.
struct AudioRing {
    std::mutex mutex;
    std::vector<float> data = std::vector<float>(size_t(kRate) * 2 * 2);
    size_t write = 0, fill = 0;
    int rate = kRate;
    std::atomic<bool> on{false};

    void push(const float *stereo, int frames, int sourceRate)
    {
        std::unique_lock lock(mutex, std::try_to_lock);
        if (!lock.owns_lock())
            return;
        rate = sourceRate > 0 ? sourceRate : kRate;
        const size_t ring = data.size() / 2;
        for (int i = 0; i < frames; ++i) {
            data[write * 2] = stereo[i * 2];
            data[write * 2 + 1] = stereo[i * 2 + 1];
            write = (write + 1) % ring;
        }
        fill = std::min(ring, fill + size_t(frames));
    }
    // Up to `frames` of the oldest sound, resampled to 48 kHz; the rest of
    // `out` is silence.
    void take(float *out, int frames)
    {
        std::fill(out, out + size_t(frames) * 2, 0.0f);
        std::lock_guard lock(mutex);
        const size_t ring = data.size() / 2;
        const double step = double(rate) / kRate;
        const size_t want = std::min(fill, size_t(std::ceil(frames * step)));
        const size_t start = (write + ring - fill) % ring;
        const int produced = step == 1.0 ? int(want) : int(want / step);
        for (int i = 0; i < std::min(frames, produced); ++i) {
            const size_t at = (start + size_t(i * step)) % ring;
            out[i * 2] = data[at * 2];
            out[i * 2 + 1] = data[at * 2 + 1];
        }
        fill -= want;
    }
    void clear()
    {
        std::lock_guard lock(mutex);
        fill = 0;
    }
};

AudioRing &ring()
{
    static AudioRing instance;
    return instance;
}

#ifdef Q_OS_UNIX
// Writes all of `bytes` to a non-blocking pipe, waiting for room in 50 ms
// steps; false once `stop` is set or the pipe fails.
bool writeAll(int fd, const char *bytes, size_t size, const std::atomic<bool> &stop)
{
    while (size > 0) {
        if (stop)
            return false;
        const ssize_t n = ::write(fd, bytes, size);
        if (n > 0) {
            bytes += n;
            size -= size_t(n);
            continue;
        }
        if (n < 0 && errno != EAGAIN && errno != EINTR)
            return false;
        pollfd p{fd, POLLOUT, 0};
        ::poll(&p, 1, 50);
    }
    return true;
}
#endif

#ifdef Q_OS_WIN
// Overlapped I/O on a named pipe's server end, waited on in 50 ms steps so a
// stop is never held up by an ffmpeg that stopped reading.
bool finish(HANDLE pipe, OVERLAPPED &o, const std::atomic<bool> &stop, DWORD *done)
{
    for (;;) {
        if (WaitForSingleObject(o.hEvent, 50) == WAIT_OBJECT_0)
            return GetOverlappedResult(pipe, &o, done, FALSE) != 0;
        if (stop) {
            CancelIoEx(pipe, &o);
            GetOverlappedResult(pipe, &o, done, TRUE);
            return false;
        }
    }
}

// Waits for ffmpeg to open the pipe (it may have already).
bool connectPipe(HANDLE pipe, const std::atomic<bool> &stop)
{
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = ConnectNamedPipe(pipe, &o) != 0;
    if (!ok) {
        const DWORD error = GetLastError();
        DWORD n = 0;
        ok = error == ERROR_PIPE_CONNECTED || (error == ERROR_IO_PENDING && finish(pipe, o, stop, &n));
    }
    CloseHandle(o.hEvent);
    return ok;
}

bool writeAll(HANDLE pipe, const char *bytes, size_t size, const std::atomic<bool> &stop)
{
    OVERLAPPED o{};
    o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = true;
    while (ok && size > 0) {
        ResetEvent(o.hEvent);
        const DWORD chunk = DWORD(std::min<size_t>(size, 1 << 20));
        DWORD n = 0;
        if (!WriteFile(pipe, bytes, chunk, nullptr, &o) && GetLastError() != ERROR_IO_PENDING)
            ok = false;
        else
            ok = finish(pipe, o, stop, &n) && n > 0;
        bytes += n;
        size -= n;
    }
    CloseHandle(o.hEvent);
    return ok;
}
#endif

}

SrtStream::Settings SrtStream::Settings::fromMap(const QVariantMap &map)
{
    Settings s;
    s.mode = map.value("mode", s.mode).toString();
    s.address = map.value("address").toString().trimmed();
    s.port = map.value("port", s.port).toInt();
    s.streamId = map.value("streamId").toString();
    s.passphrase = map.value("passphrase").toString();
    s.latencyMs = map.value("latencyMs", s.latencyMs).toInt();
    s.quality = map.value("quality", s.quality).toString();
    s.video = map.value("video", s.video).toBool();
    s.audio = map.value("audio", s.audio).toBool();
    return s;
}

SrtStream::SrtStream(QObject *parent)
    : QObject(parent)
{
    m_ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_ffmpeg, &QProcess::readyReadStandardError, this, [this] {
        const QString text = QString::fromUtf8(m_ffmpeg.readAllStandardError());
        // ffmpeg names the output once it's open: a caller connected (or the
        // call went through).
        if (m_state == "waiting" && text.contains("Output #0"))
            setState("streaming");
        const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
        for (const QString &line : lines)
            if (line.contains("rror") || line.contains("failed"))
                m_message = line.trimmed();
        // The receiver is gone: ffmpeg says so, then waits on its input
        // threads (blocked on our pipes) instead of exiting; end it here so
        // a listener can listen again.
        if (text.contains("Error muxing a packet") || text.contains("Error writing trailer")
            || text.contains("Conversion failed"))
            m_ffmpeg.kill();
    });
    connect(&m_ffmpeg, &QProcess::finished, this, [this] {
        if (!running() || m_stop)
            return;
        // A listener whose receiver left listens again, as Premiere's does:
        // the whole pipeline anew, so pictures start on a frame boundary.
        if (m_settings.mode == "listener") {
            // A stop (and maybe a new stream) in the meantime wins: the
            // restart must not reuse this stream's settings over it.
            const quint64 serial = m_streamSerial;
            QTimer::singleShot(300, this, [this, serial] {
                if (!running() || serial != m_streamSerial)
                    return;
                Player *player = m_player;
                const Settings settings = m_settings;
                const QSize sequence = m_sequence;
                const double fps = m_fps;
                if (startWithFrames(sequence, fps, settings) && player) {
                    m_player = player;
                    m_frameConnection = connect(player, &Player::frameReady, this, &SrtStream::frameReady);
                    frameReady();
                }
                if (m_state == "waiting")
                    m_message = tr("The receiver disconnected; listening again.");
                emit stateChanged();
            });
            return;
        }
        const QString why = m_message;
        stop();
        setState("error", why.isEmpty() ? tr("The stream stopped.") : why);
    });
}

SrtStream::~SrtStream()
{
    stop();
    if (m_ffmpeg.state() != QProcess::NotRunning)
        m_ffmpeg.waitForFinished(300);
}

QString SrtStream::url(const Settings &s, QString *error)
{
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QString();
    };
    if (s.mode != "listener" && s.mode != "caller" && s.mode != "rendezvous")
        return fail(QObject::tr("Pick Listener, Caller or Rendezvous."));
    if (s.port < 1 || s.port > 65535)
        return fail(QObject::tr("The port is 1 to 65535."));
    if (s.mode != "listener" && s.address.isEmpty())
        return fail(QObject::tr("Caller and Rendezvous need the address to reach."));
    if (!s.passphrase.isEmpty() && (s.passphrase.size() < 10 || s.passphrase.size() > 79))
        return fail(QObject::tr("The passphrase is 10 to 79 characters."));
    const QString host = s.address.isEmpty() ? QStringLiteral("0.0.0.0") : s.address;
    QStringList query{"mode=" + s.mode, "latency=" + QString::number(qint64(std::clamp(s.latencyMs, 20, 8000)) * 1000),
                      "transtype=live"};
    if (!s.passphrase.isEmpty())
        query << "passphrase=" + QString::fromUtf8(QUrl::toPercentEncoding(s.passphrase)) << "pbkeylen=16";
    // Stream ID: only a caller announces one.
    if (s.mode == "caller" && !s.streamId.isEmpty())
        query << "streamid=" + QString::fromUtf8(QUrl::toPercentEncoding(s.streamId));
    const QString bracketed = host.contains(':') ? "[" + host + "]" : host;
    return QString("srt://%1:%2?%3").arg(bracketed).arg(s.port).arg(query.join('&'));
}

QSize SrtStream::streamSize(const QString &quality, QSize sequence)
{
    const int height = quality == "low" ? 720 : 1080;
    if (sequence.height() <= 0 || sequence.width() <= 0)
        return QSize(height * 16 / 9, height);
    const int h = std::min(height, sequence.height());
    const int w = int(std::lround(double(sequence.width()) * h / sequence.height()));
    return QSize(std::max(2, w / 2 * 2), std::max(2, h / 2 * 2));
}

int SrtStream::videoKbps(const QString &quality)
{
    return quality == "low" ? 2500 : quality == "high" ? 12000 : 6000;
}

// The picture goes down the pipe as the compositor makes it: Qt's
// premultiplied ARGB32, which is BGRA in memory on little-endian machines
// (ARGB on big-endian). Each frame was converted to RGBA8888 before.
namespace {
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
const char *const kPipeFormat = "bgra";
#else
const char *const kPipeFormat = "argb";
#endif
constexpr QImage::Format kPipeImage = QImage::Format_ARGB32_Premultiplied;
}

QStringList SrtStream::arguments(const Settings &s, QSize size, double fps, const QString &videoInput, const QString &audioInput)
{
    const QString rate = QString::number(fps, 'f', 3);
    const int kbps = videoKbps(s.quality);
    const bool video = s.video && !videoInput.isEmpty();
    const bool audio = s.audio && !audioInput.isEmpty();
    QStringList args{"-hide_banner", "-loglevel", "info", "-nostdin"};
    if (video)
        args << "-thread_queue_size" << "64" << "-use_wallclock_as_timestamps" << "1" << "-f" << "rawvideo" << "-pix_fmt"
         << kPipeFormat << "-s" << QString("%1x%2").arg(size.width()).arg(size.height()) << "-framerate" << rate << "-i"
         << videoInput;
    if (audio)
        args << "-thread_queue_size" << "512" << "-use_wallclock_as_timestamps" << "1" << "-f" << "f32le" << "-ar"
             << QString::number(kRate) << "-ac" << "2" << "-i" << audioInput;
    if (video)
        args << "-map" << "0:v";
    if (audio)
        args << "-map" << QString("%1:a").arg(video ? 1 : 0);
    if (video)
        args << "-c:v" << "libx264" << "-preset" << "veryfast" << "-tune" << "zerolatency" << "-pix_fmt" << "yuv420p" << "-b:v"
         << QString("%1k").arg(kbps) << "-maxrate" << QString("%1k").arg(kbps) << "-bufsize" << QString("%1k").arg(kbps / 2)
         << "-g" << QString::number(std::max(1, int(std::lround(fps)))) << "-fps_mode" << "cfr" << "-r" << rate;
    if (audio)
        args << "-c:a" << "aac" << "-b:a" << "160k";
    args << "-f" << "mpegts" << url(s);
    return args;
}

void SrtStream::setState(const QString &state, const QString &message)
{
    if (state == m_state && message == m_message)
        return;
    m_state = state;
    m_message = message;
    emit stateChanged();
}

QObject *SrtStream::player() const
{
    return m_player;
}

bool SrtStream::start(QObject *player, const QVariantMap &map)
{
    auto *p = qobject_cast<Player *>(player);
    if (!p)
        return false;
    const Settings s = Settings::fromMap(map);
    const QSize sequence(p->frameWidth(), p->frameHeight());
    // The sequence's rate: whole frames a second are what receivers expect.
    const double fps = std::clamp(p->fps() > 0 ? p->fps() : 30.0, 10.0, 60.0);
    if (!startWithFrames(sequence, fps, s))
        return false;
    m_player = p;
    m_frameConnection = connect(p, &Player::frameReady, this, &SrtStream::frameReady);
    frameReady(); // the picture as it stands, before anything plays
    emit stateChanged(); // the player is known now
    return true;
}

bool SrtStream::startWithFrames(QSize sequence, double fps, const Settings &s)
{
    stop();
    QString error;
    if (url(s, &error).isEmpty()) {
        setState("error", error);
        return false;
    }
    if (!s.video && !s.audio) {
        setState("error", tr("Turn on Video Stream or Audio Stream."));
        return false;
    }
    if (QStandardPaths::findExecutable("ffmpeg").isEmpty()) {
        setState("error", tr("SRT streaming needs ffmpeg."));
        return false;
    }
    m_settings = s;
    m_sequence = sequence;
    m_size = streamSize(s.quality, sequence);
    m_fps = fps;
    m_video = s.video;
    m_audio = s.audio;
    m_stop = false;
    m_written = 0;
    {
        std::lock_guard lock(m_mutex);
        m_latest = QImage(m_size, kPipeImage);
        m_latest.fill(Qt::black);
        m_pending.reset();
    }
#ifdef Q_OS_UNIX
    // The picture and the sound reach ffmpeg through two named pipes, both
    // written by the clock thread, so no frame is copied on the interface
    // thread.
    auto makeFifo = [this](const char *kind) {
        const QString path = QDir::tempPath()
                             + QString("/a1edit-srt-%1-%2.%3").arg(QCoreApplication::applicationPid()).arg(quintptr(this)).arg(kind);
        QFile::remove(path);
        return ::mkfifo(QFile::encodeName(path).constData(), 0600) == 0 ? path : QString();
    };
    if (m_video)
        m_videoFifo = makeFifo("video");
    if (m_audio)
        m_fifo = makeFifo("pcm");
#elif defined(Q_OS_WIN)
    // Named pipes: ffmpeg opens \\.\pipe\... as a file; the server end is
    // made now so the open succeeds whenever ffmpeg gets to it.
    auto makePipe = [this](const char *kind, void **handle) {
        const QString path = QString("\\\\.\\pipe\\a1edit-srt-%1-%2.%3").arg(QCoreApplication::applicationPid()).arg(quintptr(this)).arg(kind);
        const HANDLE h = CreateNamedPipeW(reinterpret_cast<LPCWSTR>(path.utf16()), PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
                                          PIPE_TYPE_BYTE | PIPE_WAIT, 1, 1 << 20, 0, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return QString();
        *handle = h;
        return path;
    };
    if (m_video)
        m_videoFifo = makePipe("video", &m_videoPipe);
    if (m_audio)
        m_fifo = makePipe("pcm", &m_audioPipe);
#endif
    if ((m_video && m_videoFifo.isEmpty()) || (m_audio && m_fifo.isEmpty())) {
        closePipes();
        setState("error", tr("Couldn't make the pipe to ffmpeg."));
        return false;
    }
    ring().clear();
    ring().on = m_audio && !m_fifo.isEmpty();
    if (m_ffmpeg.state() != QProcess::NotRunning)
        m_ffmpeg.waitForFinished(1000); // the last stream's kill, landing
    m_ffmpeg.start("ffmpeg", arguments(s, m_size, m_fps, m_videoFifo, m_fifo));
    if (!m_ffmpeg.waitForStarted(5000)) {
        setState("error", tr("ffmpeg didn't start."));
        stop();
        return false;
    }
    m_message.clear();
    setState("waiting", s.mode == "listener" ? tr("Waiting for a receiver on port %1.").arg(s.port) : tr("Connecting…"));
    m_flattener = std::thread([this] { flattenLoop(); });
    m_clock = std::thread([this] { clockLoop(); });
    return true;
}

void SrtStream::stopThreads()
{
    // Set under each wait's mutex, so a thread between testing the flag and
    // waiting can't miss the wake-up and sleep forever (hanging join()).
    {
        std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    {
        std::lock_guard lock(m_tickMutex);
    }
    m_wake.notify_all();
    m_tick.notify_all();
    if (m_flattener.joinable())
        m_flattener.join();
    if (m_clock.joinable())
        m_clock.join();
}

void SrtStream::closePipes()
{
#ifdef Q_OS_WIN
    // Only with the clock stopped (it writes to them).
    for (void **pipe : {&m_videoPipe, &m_audioPipe})
        if (*pipe) {
            CloseHandle(HANDLE(*pipe));
            *pipe = nullptr;
        }
#endif
}

void SrtStream::stop()
{
    ++m_streamSerial;
    if (m_frameConnection)
        disconnect(m_frameConnection);
    m_frameConnection = {};
    m_player = nullptr;
    ring().on = false;
    stopThreads();
    if (m_ffmpeg.state() != QProcess::NotRunning) {
        // Killed without waiting on the GUI thread (up to 2 s before); the
        // finished handler sees the stop. A start right after waits for it.
        m_ffmpeg.closeWriteChannel();
        m_ffmpeg.kill();
    }
    closePipes();
    for (QString *fifo : {&m_fifo, &m_videoFifo})
        if (!fifo->isEmpty()) {
#ifdef Q_OS_UNIX
            QFile::remove(*fifo);
#endif
            fifo->clear();
        }
    if (m_state == "waiting" || m_state == "streaming")
        setState("off");
}

void SrtStream::pushAudio(const float *stereo, int frames, int rate)
{
    AudioRing &r = ring();
    if (r.on.load(std::memory_order_relaxed) && frames > 0)
        r.push(stereo, frames, rate);
}

void SrtStream::pushImage(const QImage &image)
{
    QImage scaled = image.size() == m_size ? image : image.scaled(m_size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (scaled.size() != m_size) {
        QImage canvas(m_size, kPipeImage);
        canvas.fill(Qt::black);
        QPainter painter(&canvas);
        painter.drawImage((m_size.width() - scaled.width()) / 2, (m_size.height() - scaled.height()) / 2, scaled);
        painter.end();
        scaled = canvas;
    }
    std::lock_guard lock(m_mutex);
    // Compositor::flatten already makes m_size in this format: nothing to
    // scale or convert per frame then.
    m_latest = scaled.format() == kPipeImage ? scaled : scaled.convertToFormat(kPipeImage);
}

void SrtStream::frameReady()
{
    if (!m_player || !m_video)
        return;
    // A copy of the layers (shared pictures); flattened on the streamer's
    // thread, the newest replacing one still waiting.
    auto frame = std::make_shared<FrameLayers>(m_player->frame());
    {
        std::lock_guard lock(m_mutex);
        m_pending = std::move(frame);
    }
    m_wake.notify_one();
}

void SrtStream::flattenLoop()
{
    while (!m_stop) {
        std::shared_ptr<FrameLayers> frame;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || m_pending; });
            if (m_stop)
                return;
            frame = std::move(m_pending);
        }
        const QImage image = Compositor::flatten(*frame, m_size);
        if (!image.isNull())
            pushImage(image);
    }
}

void SrtStream::clockLoop()
{
#ifdef Q_OS_UNIX
    // Opened read-write and non-blocking: the open never waits for ffmpeg,
    // and a write never outlasts a stop.
    const int videoFd = m_video ? ::open(QFile::encodeName(m_videoFifo).constData(), O_RDWR | O_NONBLOCK) : -1;
    const int audioFd = m_audio && !m_fifo.isEmpty() ? ::open(QFile::encodeName(m_fifo).constData(), O_RDWR | O_NONBLOCK) : -1;
    // A pipe ffmpeg reads that couldn't be opened would leave it waiting on
    // that input for ever, the state stuck on "waiting": an error instead.
    if ((m_video && videoFd < 0) || (m_audio && !m_fifo.isEmpty() && audioFd < 0)) {
        const QString why = QString::fromLocal8Bit(std::strerror(errno));
        if (videoFd >= 0)
            ::close(videoFd);
        if (audioFd >= 0)
            ::close(audioFd);
        QPointer<SrtStream> self(this);
        QMetaObject::invokeMethod(this, [self, why] {
            if (!self)
                return;
            self->stop();
            self->setState("error", tr("Couldn't open the stream's pipe: %1").arg(why));
        }, Qt::QueuedConnection);
        return;
    }
    using Clock = std::chrono::steady_clock;
    const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / m_fps));
    const auto start = Clock::now();
    auto next = start;
    qint64 audioSent = 0;
    std::vector<float> sound;
    while (!m_stop && (videoFd >= 0 || audioFd >= 0)) {
        if (videoFd >= 0) {
            QImage picture;
            {
                std::lock_guard lock(m_mutex);
                picture = m_latest; // shared, not copied
            }
            if (!writeAll(videoFd, reinterpret_cast<const char *>(picture.constBits()), size_t(picture.sizeInBytes()), m_stop))
                break;
            ++m_written;
        }
        if (audioFd >= 0) {
            // The sound up to now: the mix, padded with silence while paused.
            const qint64 due = qint64(std::chrono::duration<double>(Clock::now() - start).count() * kRate);
            const int frames = int(std::clamp<qint64>(due - audioSent, 0, kRate));
            if (frames > 0) {
                sound.resize(size_t(frames) * 2);
                ring().take(sound.data(), frames);
                if (!writeAll(audioFd, reinterpret_cast<const char *>(sound.data()), sound.size() * sizeof(float), m_stop))
                    break;
                audioSent += frames;
            }
        }
        // Behind (ffmpeg was slow, or waiting for a receiver): carry on from
        // now rather than bursting to catch up.
        next = std::max(next + period, Clock::now() - period);
        std::unique_lock lock(m_tickMutex);
        m_tick.wait_until(lock, next, [this] { return bool(m_stop); });
    }
    if (videoFd >= 0)
        ::close(videoFd);
    if (audioFd >= 0)
        ::close(audioFd);
#elif defined(Q_OS_WIN)
    const HANDLE videoPipe = HANDLE(m_videoPipe), audioPipe = HANDLE(m_audioPipe);
    using Clock = std::chrono::steady_clock;
    const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / m_fps));
    const auto start = Clock::now();
    auto next = start;
    qint64 audioSent = 0;
    std::vector<float> sound;
    // ffmpeg opens the video input first, then the sound: each pipe is
    // waited for just before its first write.
    bool videoReady = false, audioReady = false;
    while (!m_stop && (videoPipe || audioPipe)) {
        if (videoPipe) {
            if (!videoReady && !(videoReady = connectPipe(videoPipe, m_stop)))
                break;
            QImage picture;
            {
                std::lock_guard lock(m_mutex);
                picture = m_latest;
            }
            if (!writeAll(videoPipe, reinterpret_cast<const char *>(picture.constBits()), size_t(picture.sizeInBytes()), m_stop))
                break;
            ++m_written;
        }
        if (audioPipe) {
            if (!audioReady && !(audioReady = connectPipe(audioPipe, m_stop)))
                break;
            const qint64 due = qint64(std::chrono::duration<double>(Clock::now() - start).count() * kRate);
            const int frames = int(std::clamp<qint64>(due - audioSent, 0, kRate));
            if (frames > 0) {
                sound.resize(size_t(frames) * 2);
                ring().take(sound.data(), frames);
                if (!writeAll(audioPipe, reinterpret_cast<const char *>(sound.data()), sound.size() * sizeof(float), m_stop))
                    break;
                audioSent += frames;
            }
        }
        next = std::max(next + period, Clock::now() - period);
        std::unique_lock lock(m_tickMutex);
        m_tick.wait_until(lock, next, [this] { return bool(m_stop); });
    }
    // Disconnected here so ffmpeg sees the end; stop() closes the handles.
    if (videoPipe)
        DisconnectNamedPipe(videoPipe);
    if (audioPipe)
        DisconnectNamedPipe(audioPipe);
#endif
}
