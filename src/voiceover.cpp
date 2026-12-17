#include "voiceover.h"

#include "mediaviews.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QAudioSource>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMediaDevices>
#include <QPermissions>
#include <QTimer>
#include <QtEndian>
#include <cmath>
#include <vector>

namespace {
QAudioDevice inputFor(const QByteArray &id)
{
    for (const QAudioDevice &device : QMediaDevices::audioInputs())
        if (!id.isEmpty() && device.id() == id)
            return device;
    return QMediaDevices::defaultAudioInput();
}
}

QByteArray VoiceOver::wavHeader(const QAudioFormat &format, qint64 dataBytes)
{
    const bool isFloat = format.sampleFormat() == QAudioFormat::Float;
    const quint16 channels = quint16(format.channelCount());
    const quint32 rate = quint32(format.sampleRate());
    const quint16 bits = quint16(format.bytesPerSample() * 8);
    const quint32 data = quint32(qMin<qint64>(dataBytes, 0xFFFFFFFFLL - 36));
    QByteArray h;
    auto u32 = [&](quint32 v) { char b[4]; qToLittleEndian(v, b); h.append(b, 4); };
    auto u16 = [&](quint16 v) { char b[2]; qToLittleEndian(v, b); h.append(b, 2); };
    h.append("RIFF");
    u32(36 + data);
    h.append("WAVEfmt ");
    u32(16);
    u16(isFloat ? 3 : 1); // IEEE float or PCM
    u16(channels);
    u32(rate);
    u32(rate * channels * (bits / 8));
    u16(quint16(channels * (bits / 8)));
    u16(bits);
    h.append("data");
    u32(data);
    return h;
}

QByteArray VoiceOver::toMono(const QByteArray &data, const QAudioFormat &format, int channel)
{
    const int channels = qMax(1, format.channelCount());
    if (channels == 1)
        return data;
    const int bytes = format.bytesPerSample();
    const qsizetype frames = data.size() / (bytes * channels);
    QByteArray out(frames * bytes, Qt::Uninitialized);
    const bool pick = channel >= 0 && channel < channels;
    const auto convert = [&](auto sample) {
        using T = decltype(sample);
        const auto *in = reinterpret_cast<const T *>(data.constData());
        auto *mono = reinterpret_cast<T *>(out.data());
        for (qsizetype f = 0; f < frames; ++f) {
            if (pick) {
                mono[f] = in[f * channels + channel];
                continue;
            }
            double sum = 0;
            for (int c = 0; c < channels; ++c)
                sum += double(in[f * channels + c]);
            mono[f] = T(sum / channels);
        }
    };
    switch (format.sampleFormat()) {
    case QAudioFormat::Float: convert(float()); break;
    case QAudioFormat::Int32: convert(qint32()); break;
    case QAudioFormat::Int16: convert(qint16()); break;
    default: return data.left(0);
    }
    return out;
}

QString VoiceOver::takePath(const QString &folder, const QString &name)
{
    const QString base = name.isEmpty() ? QStringLiteral("Voice-over") : name;
    const QDir dir(folder);
    for (int n = 1;; ++n) {
        const QString path = dir.filePath(QString("%1 %2.wav").arg(base).arg(n));
        if (!QFileInfo::exists(path))
            return path;
    }
}

VoiceOver::VoiceOver(QObject *parent)
    : QObject(parent)
    , m_fake(qEnvironmentVariableIntValue("A1EDIT_FAKE_MIC") != 0)
{
}

void VoiceOver::setFakeInput(bool on)
{
    if (on == m_fake || m_recording)
        return;
    m_fake = on;
    closeSource();
    updateMeter();
    emit recordingChanged();
}

// The fake input: a 440 Hz tone at -12 dBFS, as many samples as real time
// has asked for since it opened, so a take's length matches the clock.
void VoiceOver::fakeTick()
{
    if (!m_fakeTimer)
        return;
    const qint64 due = m_fakeClock.elapsed() * 48 - m_fakeSamples;
    if (due <= 0)
        return;
    QByteArray data(int(due) * 2, Qt::Uninitialized);
    auto *samples = reinterpret_cast<qint16 *>(data.data());
    for (qint64 i = 0; i < due; ++i)
        samples[i] = qint16(std::sin(2 * M_PI * 440 * double(m_fakeSamples + i) / 48000) * 0.25 * 32767);
    m_fakeSamples += due;
    consume(data);
}

void VoiceOver::applyGain(QByteArray &data, const QAudioFormat &format, double gain)
{
    if (std::abs(gain - 1) < 1e-6 || data.isEmpty())
        return;
    char *bytes = data.data();
    switch (format.sampleFormat()) {
    case QAudioFormat::Float: {
        auto *samples = reinterpret_cast<float *>(bytes);
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            samples[i] = float(qBound(-1.0, samples[i] * gain, 1.0));
        break;
    }
    case QAudioFormat::Int32: {
        auto *samples = reinterpret_cast<qint32 *>(bytes);
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            samples[i] = qint32(qBound(-2147483648.0, std::round(samples[i] * gain), 2147483647.0));
        break;
    }
    case QAudioFormat::Int16: {
        auto *samples = reinterpret_cast<qint16 *>(bytes);
        for (qsizetype i = 0; i < data.size() / 2; ++i)
            samples[i] = qint16(qBound(-32768.0, std::round(samples[i] * gain), 32767.0));
        break;
    }
    case QAudioFormat::UInt8: {
        auto *samples = reinterpret_cast<quint8 *>(bytes);
        for (qsizetype i = 0; i < data.size(); ++i)
            samples[i] = quint8(qBound(0.0, std::round((samples[i] - 128) * gain) + 128, 255.0));
        break;
    }
    default:
        break;
    }
}

void VoiceOver::writeTake(const QByteArray &data)
{
    if (!m_file || data.isEmpty())
        return;
    const qint64 skip = qMin<qint64>(m_skipBytes, data.size());
    m_skipBytes -= skip;
    if (skip == data.size())
        return;
    m_file->write(data.constData() + skip, data.size() - skip);
    m_dataBytes += data.size() - skip;
    livePeaks(data.constData() + skip, data.size() - skip);
}

void VoiceOver::livePeaks(const char *data, qint64 bytes)
{
    const int bytesPerSample = qMax(1, m_outFormat.bytesPerSample());
    const int channels = qMax(1, m_outFormat.channelCount());
    const qint64 bucket = qMax(1, m_outFormat.sampleRate() / WaveformStore::kBucketsPerSecond) * channels;
    const QAudioFormat::SampleFormat kind = m_outFormat.sampleFormat();
    const qint64 count = bytes / bytesPerSample;
    for (qint64 i = 0; i < count; ++i) {
        const char *p = data + i * bytesPerSample;
        float v;
        switch (kind) {
        case QAudioFormat::Float: v = *reinterpret_cast<const float *>(p); break;
        case QAudioFormat::Int32: v = float(*reinterpret_cast<const qint32 *>(p) / 2147483648.0); break;
        default: v = *reinterpret_cast<const qint16 *>(p) / 32768.0f; break;
        }
        m_bucketPeak = std::max(m_bucketPeak, std::abs(v));
        if (++m_bucketFill >= bucket) {
            m_live.append(qMin(1.0f, m_bucketPeak));
            m_bucketPeak = 0;
            m_bucketFill = 0;
        }
    }
    // Handed over ten times a second, not on every buffer.
    if (!m_livePushed.isValid() || m_livePushed.elapsed() >= 100) {
        m_livePushed.restart();
        // Only what's new: handing the whole growing list over made each
        // next append here copy it all (it was shared with the store).
        WaveformStore *store = WaveformStore::instance();
        if (m_liveSent == 0 || !store->appendLive(m_path, m_liveSent, m_live.constData() + m_liveSent, m_live.size() - m_liveSent))
            store->setLive(m_path, QVector<float>(m_live.cbegin(), m_live.cend())); // a copy of its own
        m_liveSent = m_live.size();
    }
}

void VoiceOver::playThrough(const QByteArray &data)
{
    // The mono input as floats.
    const int bytes = qMax(1, m_outFormat.bytesPerSample());
    const qsizetype count = data.size() / bytes;
    std::vector<float> &in = m_playThroughIn; // kept between buffers
    in.resize(static_cast<size_t>(count));
    for (qsizetype i = 0; i < count; ++i) {
        const char *p = data.constData() + i * bytes;
        switch (m_outFormat.sampleFormat()) {
        case QAudioFormat::Float: in[size_t(i)] = *reinterpret_cast<const float *>(p); break;
        case QAudioFormat::Int32: in[size_t(i)] = float(*reinterpret_cast<const qint32 *>(p) / 2147483648.0); break;
        default: in[size_t(i)] = *reinterpret_cast<const qint16 *>(p) / 32768.0f; break;
        }
    }
    // Linear resampling to the output's rate (it's only for listening),
    // carrying the position and last sample across chunks.
    const double step = double(m_outFormat.sampleRate()) / qMax(1, m_playThroughFormat.sampleRate());
    const int channels = qMax(1, m_playThroughFormat.channelCount());
    const bool isFloat = m_playThroughFormat.sampleFormat() == QAudioFormat::Float;
    QByteArray &out = m_playThroughOut; // kept between buffers (capacity too)
    out.resize(0);
    out.reserve(qsizetype(double(count) / step + 2) * channels * (isFloat ? 4 : 2));
    double pos = m_playThroughPos; // in input samples, -1 is m_playThroughLast
    while (pos < double(count) - 1) {
        const qsizetype i = qsizetype(std::floor(pos));
        const float a = i < 0 ? m_playThroughLast : in[size_t(i)];
        const float b = in[size_t(i + 1)];
        const float v = a + (b - a) * float(pos - double(i));
        for (int c = 0; c < channels; ++c) {
            if (isFloat) {
                out.append(reinterpret_cast<const char *>(&v), 4);
            } else {
                const qint16 s = qint16(qBound(-32768.0f, std::round(v * 32767.0f), 32767.0f));
                out.append(reinterpret_cast<const char *>(&s), 2);
            }
        }
        pos += step;
    }
    if (count > 0) {
        m_playThroughLast = in[size_t(count - 1)];
        m_playThroughPos = pos - double(count);
    }
    m_playThroughDevice->write(out);
}

void VoiceOver::consume(const QByteArray &input)
{
    if (input.isEmpty())
        return;
    // Shared with the input, copied only when there is a gain to apply.
    QByteArray data = input;
    if (m_gain != 1.0)
        applyGain(data, m_outFormat, m_gain);
    // The take and the play-through get every sample as it comes.
    if (m_recording && m_file)
        writeTake(data);
    if (m_playThroughDevice)
        playThrough(data);
    const QAudioFormat::SampleFormat kind = m_outFormat.sampleFormat();
    float peak = 0;
    if (kind == QAudioFormat::Float) {
        const auto *samples = reinterpret_cast<const float *>(data.constData());
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            peak = std::max(peak, std::abs(samples[i]));
    } else if (kind == QAudioFormat::Int32) {
        const auto *samples = reinterpret_cast<const qint32 *>(data.constData());
        for (qsizetype i = 0; i < data.size() / 4; ++i)
            peak = std::max(peak, float(std::abs(double(samples[i]) / 2147483648.0)));
    } else {
        const auto *samples = reinterpret_cast<const qint16 *>(data.constData());
        for (qsizetype i = 0; i < data.size() / 2; ++i)
            peak = std::max(peak, std::abs(samples[i] / 32768.0f));
    }
    // Falls back about 20 dB a second, as the mixer's meters do.
    m_level = std::max(double(peak), m_level * 0.9);
    // The meter redraws at most 30 times a second (buffers come about 100
    // times); the level keeps the peak in between.
    if (!m_levelClock.isValid() || m_levelClock.elapsed() >= 33) {
        m_levelClock.restart();
        emit levelChanged();
    }
}

VoiceOver::~VoiceOver()
{
    m_recording = false;
    finishFile();
    closeSource();
}

void VoiceOver::setInputDevice(const QByteArray &id)
{
    if (id == m_inputId)
        return;
    m_inputId = id;
    // The source reopens on the new input, unless a take is in progress;
    // that one keeps its input to the end.
    if (m_recording)
        return;
    closeSource();
    updateMeter();
}

void VoiceOver::setMetering(bool on)
{
    if (on == m_metering)
        return;
    m_metering = on;
    updateMeter();
    emit meteringChanged();
}

void VoiceOver::setArmedTrack(int track)
{
    track = qMax(-1, track);
    if (track == m_armed)
        return;
    m_armed = track;
    updateMeter();
    emit armedTrackChanged();
}

int VoiceOver::microphoneAccess() const
{
    if (m_fake)
        return 0;
#if QT_CONFIG(permissions)
    switch (qApp->checkPermission(QMicrophonePermission())) {
    case Qt::PermissionStatus::Granted:
        return 0;
    case Qt::PermissionStatus::Denied:
        return 2;
    case Qt::PermissionStatus::Undetermined:
        return 1;
    }
#endif
    return 0;
}

void VoiceOver::requestMicrophone()
{
    withMicrophone([] {});
}

void VoiceOver::withMicrophone(const std::function<void()> &then)
{
    // The fake input (tests, demos) has no microphone to ask for.
    if (m_fake) {
        then();
        return;
    }
#if QT_CONFIG(permissions)
    const QMicrophonePermission microphone;
    switch (qApp->checkPermission(microphone)) {
    case Qt::PermissionStatus::Granted:
        then();
        return;
    case Qt::PermissionStatus::Denied:
        emit message(tr("A1Edit isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
        return;
    case Qt::PermissionStatus::Undetermined:
        if (m_asking)
            return;
        m_asking = true;
        emit askingMicrophoneChanged();
        qApp->requestPermission(microphone, this, [this, then](const QPermission &permission) {
            m_asking = false;
            emit askingMicrophoneChanged();
            const bool allowed = permission.status() == Qt::PermissionStatus::Granted;
            if (allowed)
                then();
            else
                emit message(tr("A1Edit isn't allowed to use the microphone. Allow it in System Settings > Privacy & Security > Microphone, then try again."));
            emit microphoneAnswered(allowed);
        });
        return;
    }
#endif
    then();
}

// The input, opened once for the meter and any take, at the device's own
// rate.
bool VoiceOver::openSource()
{
    if (sourceOpen())
        return true;
    if (m_fake) {
        m_outFormat = QAudioFormat();
        m_outFormat.setSampleRate(48000);
        m_outFormat.setChannelCount(1);
        m_outFormat.setSampleFormat(QAudioFormat::Int16);
        m_fakeTimer = new QTimer(this);
        m_fakeTimer->setInterval(10);
        connect(m_fakeTimer, &QTimer::timeout, this, &VoiceOver::fakeTick);
        m_fakeSamples = 0;
        m_fakeClock.start();
        m_fakeTimer->start();
        return true;
    }
    const QAudioDevice device = inputFor(m_inputId);
    if (device.isNull())
        return false;
    // The device's own rate, in 32-bit float, every channel it has (so
    // Input can pick one; takes are mono). Asking CoreAudio's input for
    // another rate goes through a converter that hands back the wrong
    // number of samples (about 53.5k a second for 48k from a 44.1 kHz USB
    // mic), so the take came out stretched and garbled. Float keeps the
    // mic's full resolution and Gain's headroom, as Premiere records.
    const QAudioFormat preferred = device.preferredFormat();
    QAudioFormat format;
    format.setSampleRate(preferred.sampleRate() > 0 ? preferred.sampleRate() : 48000);
    format.setChannelCount(qBound(1, device.maximumChannelCount(), 8));
    format.setSampleFormat(QAudioFormat::Float);
    for (const QAudioFormat::SampleFormat kind : {QAudioFormat::Float, QAudioFormat::Int32, QAudioFormat::Int16}) {
        format.setSampleFormat(kind);
        if (device.isFormatSupported(format))
            break;
        format.setChannelCount(1);
        if (device.isFormatSupported(format))
            break;
        format.setChannelCount(qBound(1, device.maximumChannelCount(), 8));
    }
    if (!device.isFormatSupported(format))
        format = preferred;
    if (format.sampleFormat() != QAudioFormat::Int16 && format.sampleFormat() != QAudioFormat::Float
        && format.sampleFormat() != QAudioFormat::Int32) {
        format.setSampleFormat(QAudioFormat::Int16);
        if (!device.isFormatSupported(format))
            return false;
    }
    if (!m_mediaDevices) {
        m_mediaDevices = new QMediaDevices(this);
        connect(m_mediaDevices, &QMediaDevices::audioInputsChanged, this, &VoiceOver::handleAudioInputsChanged);
    }
    m_source = std::make_unique<QAudioSource>(device, format);
    m_activeInputId = device.id();
    // Half a second of room: a busy UI thread (playback, a redraw) must not
    // overrun it and drop samples from the take.
    m_source->setBufferSize(format.bytesForDuration(500'000));
    m_sourceDevice = m_source->start();
    if (!m_sourceDevice) {
        m_source.reset();
        return false;
    }
    m_outFormat = format;
    m_outFormat.setChannelCount(1);
    connect(m_sourceDevice, &QIODevice::readyRead, this, [this] {
        if (!m_sourceDevice || !m_source)
            return;
        consume(toMono(m_sourceDevice->readAll(), m_source->format(), m_channel));
    });
    return true;
}

void VoiceOver::closeSource()
{
    delete m_fakeTimer;
    m_fakeTimer = nullptr;
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    if (m_source)
        m_source->stop();
    m_source.reset();
    m_sourceDevice = nullptr;
    m_activeInputId.clear();
}

void VoiceOver::handleAudioInputsChanged()
{
    if (!m_source)
        return;
    const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
    const bool stillPresent = std::any_of(inputs.cbegin(), inputs.cend(), [&](const QAudioDevice &d) { return d.id() == m_activeInputId; });
    const QByteArray defId = QMediaDevices::defaultAudioInput().id();
    const bool defaultChanged = m_inputId.isEmpty() && !defId.isEmpty() && defId != m_activeInputId;
    if (!stillPresent) {
        if (m_recording) {
            stop();
            emit message(tr("Recording input device disconnected. Your recording so far was saved."));
            return;
        }
        closeSource();
        openSource();
    } else if (defaultChanged && !m_recording) {
        closeSource();
        openSource();
    }
}

// The input stays open while anything wants it: the mixer's Meter
// Input(s) Only, an armed track, or a take being recorded.
void VoiceOver::updateMeter()
{
    const bool want = m_metering || m_recording || m_armed >= 0;
    if (!want) {
        closeSource();
        if (m_level != 0) {
            m_level = 0;
            emit levelChanged();
        }
        return;
    }
    if (sourceOpen())
        return;
    withMicrophone([this] {
        if (m_metering || m_recording || m_armed >= 0)
            openSource();
    });
}

bool VoiceOver::start(int track, qint64 frame, const QString &folder)
{
    if (m_recording)
        return false;
    m_punchIn = m_punchOut = -1;
    return begin(track, frame, folder);
}

bool VoiceOver::startPunch(int track, qint64 frame, qint64 in, qint64 out, const QString &folder)
{
    if (m_recording || out <= in || frame > in)
        return false;
    m_punchIn = in;
    m_punchOut = out;
    if (begin(track, frame, folder))
        return true;
    m_punchIn = m_punchOut = -1;
    return false;
}

bool VoiceOver::begin(int track, qint64 frame, const QString &folder)
{
    if (!m_fake && inputFor(m_inputId).isNull()) {
        emit message(tr("No microphone found; connect one to record a voice-over."));
        return false;
    }
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't create %1 for the recording.").arg(folder));
        return false;
    }
    m_track = track;
    m_frame = frame;
    m_folder = folder;
    m_path = takePath(folder, m_takeName);
    // Recording begins once the input is open, which can wait for the
    // system to grant the microphone the first time.
    m_recording = true;
    emit recordingChanged();
    withMicrophone([this] {
        if (!m_recording)
            return;
        if (!openSource()) {
            m_recording = false;
            m_path.clear();
            emit message(tr("Recording failed: the microphone couldn't be opened. Check Preferences > Audio Hardware > Default Input."));
            emit recordingChanged();
            updateMeter();
            return;
        }
        if (!openTake()) {
            m_recording = false;
            m_path.clear();
            emit recordingChanged();
            updateMeter();
            return;
        }
        // Unless the input is muted while recording, it plays through.
        if (m_monitor) {
            // At the output's own rate too (the same converter is on that
            // side); the input is resampled to it here.
            const QAudioDevice output = QMediaDevices::defaultAudioOutput();
            QAudioFormat sink = output.preferredFormat();
            sink.setSampleFormat(QAudioFormat::Float);
            if (!output.isFormatSupported(sink))
                sink = output.preferredFormat();
            if (sink.sampleFormat() == QAudioFormat::Float || sink.sampleFormat() == QAudioFormat::Int16) {
                m_playThroughFormat = sink;
                m_playThroughPos = 0;
                m_playThroughLast = 0;
                m_playThrough = std::make_unique<QAudioSink>(output, sink);
                m_playThrough->setBufferSize(sink.bytesForDuration(40'000));
                m_playThroughDevice = m_playThrough->start();
            }
        }
    });
    // Denied: withMicrophone said so; nothing is recording.
    if (!m_recording)
        return false;
    if (!m_file && !m_asking) {
        m_recording = false;
        emit recordingChanged();
        return false;
    }
    return true;
}

// Fills in the header's sizes and closes the take.
void VoiceOver::finishFile()
{
    if (!m_file)
        return;
    const QAudioFormat format = sourceOpen() ? m_outFormat : QAudioFormat();
    if (m_sourceDevice && m_source) {
        // What's buffered belongs to the take too.
        QByteArray rest = toMono(m_sourceDevice->readAll(), m_source->format(), m_channel);
        applyGain(rest, m_outFormat, m_gain);
        writeTake(rest);
    }
    if (format.isValid() && m_file->seek(0))
        m_file->write(wavHeader(format, m_dataBytes));
    m_file->close();
    m_file.reset();
    // The landed clip reads its peaks from the finished file.
    WaveformStore::instance()->forget(m_path);
    m_live.clear();
    m_liveSent = 0;
}

bool VoiceOver::openTake()
{
    auto file = std::make_unique<QFile>(m_path);
    if (!file->open(QIODevice::WriteOnly)) {
        emit message(tr("Recording failed: couldn't write %1 (%2).").arg(m_path, file->errorString()));
        return false;
    }
    file->write(wavHeader(m_outFormat, 0));
    m_file = std::move(file);
    m_dataBytes = 0;
    m_live.clear();
    m_liveSent = 0;
    m_bucketPeak = 0;
    m_bucketFill = 0;
    m_livePushed.invalidate();
    // Peaks exist from the start, so nothing tries to read the
    // half-written file for them.
    WaveformStore::instance()->setLive(m_path, {});
    // Whole samples of the latency, dropped as they come in.
    m_skipBytes = m_outFormat.bytesForDuration(qint64(m_latencyMs) * 1000) / qMax(1, m_outFormat.bytesPerFrame())
                  * m_outFormat.bytesPerFrame();
    return true;
}

bool VoiceOver::nextTake(qint64 frame)
{
    if (!m_recording || !m_file || m_punchIn >= 0)
        return false;
    fakeTick();
    finishFile();
    const QString done = m_path;
    const qint64 doneFrame = m_frame;
    const bool kept = QFileInfo(done).size() > 44;
    if (!kept)
        QFile::remove(done);
    m_frame = frame;
    m_path = takePath(m_folder, m_takeName);
    const bool ok = openTake();
    if (!ok) {
        m_recording = false;
        m_path.clear();
        updateMeter();
    }
    emit recordingChanged();
    if (kept)
        emit recorded(done, m_track, doneFrame);
    return ok;
}

bool VoiceOver::redoTake(qint64 frame)
{
    if (!m_recording || !m_file || m_punchIn >= 0)
        return false;
    fakeTick();
    if (m_sourceDevice)
        m_sourceDevice->readAll(); // what's buffered is the discarded take's
    m_file->close();
    m_file.reset();
    WaveformStore::instance()->forget(m_path);
    QFile::remove(m_path);
    m_frame = frame;
    // The same name again: the discarded take never was.
    m_path = takePath(m_folder, m_takeName);
    const bool ok = openTake();
    if (!ok) {
        m_recording = false;
        m_path.clear();
        updateMeter();
    }
    emit recordingChanged();
    return ok;
}

void VoiceOver::discard()
{
    if (!m_recording)
        return;
    m_recording = false;
    if (m_sourceDevice)
        m_sourceDevice->readAll();
    if (m_file) {
        m_file->close();
        m_file.reset();
    }
    WaveformStore::instance()->forget(m_path);
    m_live.clear();
    m_liveSent = 0;
    if (!m_path.isEmpty())
        QFile::remove(m_path);
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    m_path.clear();
    m_punchIn = m_punchOut = -1;
    updateMeter();
    emit recordingChanged();
}

void VoiceOver::stop()
{
    if (!m_recording)
        return;
    fakeTick(); // the fake input's samples up to now belong to the take
    m_recording = false;
    finishFile();
    if (m_playThrough)
        m_playThrough->stop();
    m_playThrough.reset();
    m_playThroughDevice = nullptr;
    const QString path = m_path;
    m_path.clear();
    const qint64 in = m_punchIn, out = m_punchOut;
    m_punchIn = m_punchOut = -1;
    updateMeter();
    emit recordingChanged();
    if (!path.isEmpty() && QFileInfo(path).size() > 44 && in >= 0)
        emit punchRecorded(path, m_track, m_frame, in, out, m_outFormat.durationForBytes(qint32(qMin<qint64>(m_dataBytes, INT32_MAX))) / 1e6);
    else if (!path.isEmpty() && QFileInfo(path).size() > 44)
        emit recorded(path, m_track, m_frame);
    else if (!path.isEmpty())
        emit message(tr("Recording failed: no sound came from the microphone."));
}

void VoiceOver::cue(bool last)
{
    const QAudioDevice output = QMediaDevices::defaultAudioOutput();
    if (output.isNull())
        return;
    QAudioFormat format;
    format.setSampleRate(48000);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    // 1 kHz pips for the count, a longer 2 kHz tone as the take starts, as
    // a studio's countdown sounds; faded at both ends so they don't click.
    const double hz = last ? 2000 : 1000;
    const int count = format.sampleRate() * (last ? 300 : 120) / 1000;
    const int fade = format.sampleRate() / 200;
    QByteArray pcm(count * 2, Qt::Uninitialized);
    auto *samples = reinterpret_cast<qint16 *>(pcm.data());
    for (int i = 0; i < count; ++i) {
        const double edge = qMin(1.0, qMin(i, count - 1 - i) / double(fade));
        samples[i] = qint16(std::sin(2 * M_PI * hz * i / format.sampleRate()) * 0.35 * edge * 32767);
    }
    if (m_cue)
        m_cue->stop();
    delete m_cueBuffer;
    m_cueBuffer = new QBuffer(this);
    m_cueBuffer->setData(pcm);
    m_cueBuffer->open(QIODevice::ReadOnly);
    m_cue = std::make_unique<QAudioSink>(output, format);
    m_cue->start(m_cueBuffer);
}
