// The processes Audition and Audacity have that were missing here: Gain and
// Fade Envelope, Pitch Bender, a pitch curve (Manual Pitch Correction's
// job, with numbers) and Sound Remover.
#include "audioprocess.h"

#include "audiodsp.h"
#include "audiofx.h"
#include "effects.h"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <complex>

namespace audioprocess {

void gainEnvelope(Buffer &b, int64_t from, int64_t to, const std::vector<std::pair<double, double>> &points, bool smooth)
{
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    if (points.empty() || to <= from)
        return;
    std::vector<std::pair<double, double>> p = points;
    std::sort(p.begin(), p.end());
    // The gain in dB at x (0..1): straight lines between the points, or
    // with `smooth` an eased step between each pair, so the level has no
    // corner at a point.
    auto dbAt = [&](double x) {
        if (x <= p.front().first)
            return p.front().second;
        for (size_t k = 0; k + 1 < p.size(); ++k)
            if (x <= p[k + 1].first) {
                const double span = p[k + 1].first - p[k].first;
                double f = span > 0 ? (x - p[k].first) / span : 1.0;
                if (smooth)
                    f = f * f * (3 - 2 * f);
                return p[k].second + (p[k + 1].second - p[k].second) * f;
            }
        return p.back().second;
    };
    const double length = double(to - from);
    for (int64_t i = from; i < to; ++i) {
        const double db = dbAt(double(i - from) / length);
        const float g = db <= -119 ? 0.0f : float(std::pow(10.0, db / 20));
        b[size_t(i) * 2] *= g;
        b[size_t(i) * 2 + 1] *= g;
    }
}

Buffer pitchBend(const Buffer &b, int rate, double fromSemitones, double toSemitones)
{
    fromSemitones = std::clamp(fromSemitones, -48.0, 48.0);
    toSemitones = std::clamp(toSemitones, -48.0, 48.0);
    const int64_t in = frames(b);
    if (in < 4)
        return b;
    // Faster than the original folds what is above the new Nyquist back
    // down: filtered off first, at the highest speed reached.
    Buffer source(b);
    const double top = std::pow(2.0, std::max(fromSemitones, toSemitones) / 12);
    if (top > 1.001) {
        dsp::Biquad low[2];
        for (dsp::Biquad &f : low)
            f.design(dsp::LowPass, std::min(rate * 0.45, rate * 0.5 / top * 0.92), 0, M_SQRT1_2, rate);
        for (int64_t i = 0; i < in; ++i)
            for (int c = 0; c < 2; ++c)
                source[size_t(i) * 2 + size_t(c)] = low[1].run(low[0].run(source[size_t(i) * 2 + size_t(c)], c), c);
    }
    Buffer out;
    out.reserve(b.size());
    // The read point moves on by the speed where it is: 2^(semitones/12),
    // the semitones gliding in a straight line across the source. Read
    // with a Hermite curve through four samples.
    double position = 0;
    const double last = double(in - 1);
    while (position < last) {
        const int64_t i1 = int64_t(position);
        const int64_t i0 = std::max<int64_t>(0, i1 - 1), i2 = std::min<int64_t>(in - 1, i1 + 1), i3 = std::min<int64_t>(in - 1, i1 + 2);
        const float f = float(position - double(i1));
        for (int c = 0; c < 2; ++c) {
            const float y0 = source[size_t(i0) * 2 + size_t(c)], y1 = source[size_t(i1) * 2 + size_t(c)];
            const float y2 = source[size_t(i2) * 2 + size_t(c)], y3 = source[size_t(i3) * 2 + size_t(c)];
            const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            out.push_back(((c3 * f + c2) * f + c1) * f + y1);
        }
        const double semitones = fromSemitones + (toSemitones - fromSemitones) * (position / last);
        position += std::pow(2.0, semitones / 12);
        // An hour at most, as Paulstretch: a long glide far down asked for
        // more memory than there is.
        if (out.size() > size_t(3600) * size_t(rate) * 2)
            break;
    }
    return out;
}

Buffer pitchCurve(const Buffer &b, int rate, double start, double middle, double end, bool keepFormants)
{
    // The Pitch Shifter itself, its Semitones moved a block at a time along
    // the curve (start to middle over the first half, middle to end over
    // the second): the length stays, as that effect keeps it.
    Effect e = effects::make(QStringLiteral("pitch"));
    e.params[QStringLiteral("cents")] = Param{0, {}};
    e.params[QStringLiteral("formant")] = Param{keepFormants ? 1.0 : 0.0, {}};
    e.params[QStringLiteral("precision")] = Param{2, {}};
    e.params[QStringLiteral("mix")] = Param{100, {}};
    e.params[QStringLiteral("semitones")] = Param{std::clamp(start, -24.0, 24.0), {}};
    QVector<Effect> chain{e};
    const int latency = AudioFx::latency(chain, 0, rate);
    const int64_t body = frames(b);
    Buffer padded(b);
    padded.resize(b.size() + size_t(latency) * 2, 0.0f);
    AudioFx fx;
    const int block = 512;
    for (int64_t at = 0; at < frames(padded); at += block) {
        // What comes out now went in `latency` samples ago: the curve is
        // read there, so the pitch lands where it was drawn.
        const double x = body > 1 ? std::clamp(double(at - latency) / double(body - 1), 0.0, 1.0) : 0.0;
        const double semitones = x < 0.5 ? start + (middle - start) * (x * 2) : middle + (end - middle) * (x * 2 - 1);
        chain[0].params[QStringLiteral("semitones")] = Param{std::clamp(semitones, -24.0, 24.0), {}};
        fx.process(chain, 0, padded.data() + size_t(at) * 2, int(std::min<int64_t>(block, frames(padded) - at)), rate);
    }
    return Buffer(padded.begin() + ptrdiff_t(latency) * 2, padded.end());
}

namespace {

// 16-bit PCM out of a WAV file, as stereo at its own rate.
Buffer readPcmWav(const QString &path, int *rate)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.readAll();
    if (bytes.size() < 44 || !bytes.startsWith("RIFF") || bytes.mid(8, 4) != "WAVE")
        return {};
    int channels = 1, bits = 16;
    *rate = 22050;
    qsizetype at = 12;
    while (at + 8 <= bytes.size()) {
        const QByteArray id = bytes.mid(at, 4);
        const quint32 length = qFromLittleEndian<quint32>(bytes.constData() + at + 4);
        const qsizetype body = at + 8;
        if (id == "fmt " && body + 16 <= bytes.size()) {
            channels = qFromLittleEndian<quint16>(bytes.constData() + body + 2);
            *rate = int(qFromLittleEndian<quint32>(bytes.constData() + body + 4));
            bits = qFromLittleEndian<quint16>(bytes.constData() + body + 14);
        } else if (id == "data") {
            if (bits != 16 || channels < 1)
                return {};
            // Some writers leave the length as 0 or all ones: to the end then.
            const qsizetype size = length == 0 || length == 0xffffffffu || body + qsizetype(length) > bytes.size()
                                       ? bytes.size() - body : qsizetype(length);
            const qsizetype count = size / (2 * channels);
            Buffer out(size_t(count) * 2);
            for (qsizetype i = 0; i < count; ++i) {
                const char *frame = bytes.constData() + body + i * 2 * channels;
                const float l = qFromLittleEndian<qint16>(frame) / 32768.0f;
                const float r = channels > 1 ? qFromLittleEndian<qint16>(frame + 2) / 32768.0f : l;
                out[size_t(i) * 2] = l;
                out[size_t(i) * 2 + 1] = r;
            }
            return out;
        }
        at = body + qsizetype(length) + (length & 1);
    }
    return {};
}

}

Buffer speech(const QString &text, const QString &voice, int wordsPerMinute, int rate, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return Buffer();
    };
    const QString words = text.simplified();
    if (words.isEmpty())
        return fail(QCoreApplication::translate("AudioProcess", "There is no text to read out."));
    QTemporaryDir dir;
    if (!dir.isValid())
        return fail(QCoreApplication::translate("AudioProcess", "Couldn't make a temporary folder for the speech."));
    const QString path = dir.filePath("speech.wav");
    const int pace = std::clamp(wordsPerMinute, 60, 400);
    QString program;
    QStringList arguments;
#if defined(Q_OS_MACOS)
    program = QStringLiteral("/usr/bin/say");
    arguments << "-o" << path << QStringLiteral("--data-format=LEI16@%1").arg(std::clamp(rate, 8000, 48000)) << "-r" << QString::number(pace);
    if (!voice.trimmed().isEmpty())
        arguments << "-v" << voice.trimmed();
    arguments << "--" << words;
#elif defined(Q_OS_WIN)
    // PowerShell's speech synthesizer; the text and the path go in through
    // the environment, so nothing in them is read as script.
    program = QStringLiteral("powershell");
    arguments << "-NoProfile" << "-NonInteractive" << "-Command"
              << QStringLiteral("Add-Type -AssemblyName System.Speech; $s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                                "if ($env:A1EDIT_SPEECH_VOICE) { $s.SelectVoice($env:A1EDIT_SPEECH_VOICE) }; "
                                "$s.Rate = [int]$env:A1EDIT_SPEECH_RATE; $s.SetOutputToWaveFile($env:A1EDIT_SPEECH_OUT); "
                                "$s.Speak($env:A1EDIT_SPEECH_TEXT); $s.Dispose()");
#else
    program = QStandardPaths::findExecutable("espeak-ng");
    if (program.isEmpty())
        program = QStandardPaths::findExecutable("espeak");
    if (program.isEmpty())
        return fail(QCoreApplication::translate("AudioProcess", "Speech needs espeak-ng (or espeak) installed."));
    arguments << "-w" << path << "-s" << QString::number(pace);
    if (!voice.trimmed().isEmpty())
        arguments << "-v" << voice.trimmed();
    arguments << "--" << words;
#endif
    QProcess process;
#if defined(Q_OS_WIN)
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("A1EDIT_SPEECH_TEXT", words);
    env.insert("A1EDIT_SPEECH_OUT", path);
    env.insert("A1EDIT_SPEECH_VOICE", voice.trimmed());
    // The synthesizer's rate runs -10..10 about its normal pace (some 180 words a minute).
    env.insert("A1EDIT_SPEECH_RATE", QString::number(std::clamp((pace - 180) / 20, -10, 10)));
    process.setProcessEnvironment(env);
#endif
    process.start(program, arguments);
    if (!process.waitForStarted(5000))
        return fail(QCoreApplication::translate("AudioProcess", "The system's speech (%1) couldn't be started.").arg(program));
    // A page of text takes a while; ten minutes is the most it gets.
    if (!process.waitForFinished(600000)) {
        process.kill();
        process.waitForFinished(2000);
        return fail(QCoreApplication::translate("AudioProcess", "The speech took too long and was stopped."));
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return fail(QCoreApplication::translate("AudioProcess", "The system's speech failed: %1")
                        .arg(QString::fromLocal8Bit(process.readAllStandardError()).simplified().left(200)));
    int spokenRate = rate;
    Buffer spoken = readPcmWav(path, &spokenRate);
    if (spoken.empty())
        return fail(QCoreApplication::translate("AudioProcess", "The speech came back empty (is the voice's name right?)."));
    if (spokenRate != rate && spokenRate > 0)
        spoken = resample(spoken, double(spokenRate) / rate);
    return spoken;
}

bool soundRemover(Buffer &b, int rate, int64_t from, int64_t to, double strength, double reduceDb)
{
    Q_UNUSED(rate)
    const int size = 2048, bins = size / 2 + 1;
    from = std::clamp<int64_t>(from, 0, frames(b));
    to = std::clamp<int64_t>(to, from, frames(b));
    if (to - from < size * 2)
        return false; // too short a sample of the sound to learn it from
    // What the sound is: its mean level in each bin, over the range picked.
    std::vector<double> print(size_t(bins), 0.0);
    int64_t counted = 0;
    {
        dsp::Stft learn;
        learn.setup(size);
        Buffer sample(b.begin() + ptrdiff_t(from) * 2, b.begin() + ptrdiff_t(to) * 2);
        sample.resize(sample.size() + size_t(size) * 2, 0.0f);
        learn.processStereo(sample.data(), int(frames(sample)), [&](std::complex<float> *l, std::complex<float> *r) {
            for (int k = 0; k < bins; ++k)
                print[size_t(k)] += 0.5 * (std::abs(l[k]) + std::abs(r[k]));
            ++counted;
        });
    }
    if (counted == 0)
        return false;
    for (double &v : print)
        v /= double(counted);
    // Out of everything: each bin keeps what is over the print (times the
    // strength), down to the floor; a bin's gain may fall at once but rises
    // over a few frames, and is evened with its neighbours, so what is left
    // doesn't chirp.
    const float floor = float(std::pow(10.0, -std::clamp(reduceDb, 0.0, 96.0) / 20));
    const double over = std::clamp(strength, 0.0, 4.0);
    std::vector<float> gain[2], raw(static_cast<size_t>(bins));
    gain[0].assign(size_t(bins), 1.0f);
    gain[1].assign(size_t(bins), 1.0f);
    dsp::Stft stft;
    stft.setup(size);
    const int64_t body = frames(b);
    Buffer padded(b);
    padded.resize(b.size() + size_t(size) * 2, 0.0f);
    stft.processStereo(padded.data(), int(frames(padded)), [&](std::complex<float> *l, std::complex<float> *r) {
        std::complex<float> *channel[2] = {l, r};
        for (int c = 0; c < 2; ++c) {
            for (int k = 0; k < bins; ++k) {
                const double level = std::abs(channel[c][k]);
                raw[size_t(k)] = level > 1e-12 ? float(std::clamp(1 - over * print[size_t(k)] / level, double(floor), 1.0)) : floor;
            }
            for (int k = 0; k < bins; ++k) {
                const float near = (raw[size_t(std::max(0, k - 1))] + 2 * raw[size_t(k)] + raw[size_t(std::min(bins - 1, k + 1))]) * 0.25f;
                float &g = gain[c][size_t(k)];
                g = near < g ? near : g + (near - g) * 0.4f;
                channel[c][k] *= g;
            }
        }
    });
    // The transform hands the sound back one frame late.
    std::copy(padded.begin() + ptrdiff_t(size) * 2, padded.begin() + ptrdiff_t(size + body) * 2, b.begin());
    return true;
}

}
