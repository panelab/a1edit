#include "transcriber.h"
#include <QtEndian>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>
#include <QCoreApplication>
#include <QPointer>

#include "mediainfo.h"
#include "parallel.h"
#include "timeline.h"
#include "transcriptedit.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

QString findOnPath(const QStringList &names)
{
    for (const QString &name : names)
        if (const QString found = QStandardPaths::findExecutable(name); !found.isEmpty())
            return found;
    return {};
}

// whisper.cpp needs a ggml model file; look where people keep them, best
// model first.
QString findGgmlModel()
{
    const QString home = QDir::homePath();
    const QStringList folders{home + "/.cache/whisper.cpp", home + "/.local/share/whisper.cpp/models", home + "/.local/share/whisper.cpp",
                              home + "/whisper.cpp/models", home + "/.cache/whisper", home + "/models",
                              "/usr/share/whisper.cpp/models", "/usr/local/share/whisper.cpp/models", "/usr/share/whisper-cpp/models",
                              "/usr/local/share/whisper-cpp/models", "/opt/homebrew/share/whisper-cpp", "/opt/homebrew/share/whisper-cpp/models"};
    const QStringList preference{"large-v3-turbo", "large-v3", "medium", "small", "base", "tiny"};
    QString best;
    int bestRank = 1000;
    for (const QString &folder : folders) {
        const QFileInfoList files = QDir(folder).entryInfoList({"ggml-*.bin"}, QDir::Files);
        for (const QFileInfo &file : files) {
            const QString name = file.completeBaseName().mid(5); // after "ggml-"
            int rank = 500;
            for (int i = 0; i < preference.size(); ++i)
                if (name.startsWith(preference[i])) {
                    rank = i * 2 + (name.contains(".en") ? 1 : 0) + (name.contains("q5") || name.contains("q8") ? 0 : 0);
                    break;
                }
            if (rank < bestRank) {
                bestRank = rank;
                best = file.absoluteFilePath();
            }
        }
    }
    return best;
}

// Whisper writes what was meant, not what was said, unless its prompt
// shows disfluencies; this one does.
QString fillerPrompt()
{
    return QStringLiteral("Umm, let me think, uh... Hmm, so, um, I was, uh, like, thinking.");
}

double secondsOfStamp(const QString &stamp)
{
    // "00:01:02,345" or "01:02.345"
    static const QRegularExpression pattern("(?:(\\d+):)?(\\d+):(\\d+)[,.](\\d+)");
    const QRegularExpressionMatch m = pattern.match(stamp);
    if (!m.hasMatch())
        return 0;
    return m.captured(1).toDouble() * 3600 + m.captured(2).toDouble() * 60 + m.captured(3).toDouble()
           + m.captured(4).leftJustified(3, '0').left(3).toDouble() / 1000;
}

} // namespace

Transcriber::Transcriber(Timeline *timeline, QObject *parent)
    : QObject(parent)
    , m_timeline(timeline)
{
    // Connected before anything else, so the cached sequence transcript is
    // dropped before any listener re-reads it.
    const auto invalidate = [this] { m_sequenceTranscriptValid = false; };
    connect(this, &Transcriber::changed, this, invalidate);
    if (m_timeline) {
        connect(m_timeline, &Timeline::changed, this, invalidate);
        connect(m_timeline, &Timeline::stateChanged, this, invalidate);
        connect(m_timeline, &Timeline::sequencesChanged, this, invalidate);
    }
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        // Killed by Cancel: not a failure (it would land in m_failed, never
        // tried again, with a "Couldn't transcribe" message).
        if (m_cancelling)
            return;
        const bool ok = code == 0 && status == QProcess::NormalExit;
        const QString error = QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed().section('\n', -1);
        if (m_step == 1) {
            if (!ok) {
                finish(false, tr("couldn't read its audio"));
                return;
            }
            startEngine();
            return;
        }
        finish(ok, ok ? QString() : error);
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false, m_step == 1 ? tr("ffmpeg isn't installed") : tr("the speech engine didn't start"));
    });
    // Progress: whisper.cpp prints "progress = 42%" on stderr; Whisper
    // prints each segment as "[00:12.000 --> 00:15.000] text".
    auto read = [this](const QByteArray &bytes) {
        static const QRegularExpression percent("progress\\s*=\\s*(\\d+)%");
        static const QRegularExpression stamp("\\[([\\d:.,]+)\\s*-->\\s*([\\d:.,]+)\\]");
        const QString text = QString::fromLocal8Bit(bytes);
        double value = -1;
        for (auto it = percent.globalMatch(text); it.hasNext();)
            value = it.next().captured(1).toDouble() / 100;
        if (value < 0 && m_durationUs > 0)
            for (auto it = stamp.globalMatch(text); it.hasNext();)
                value = secondsOfStamp(it.next().captured(2)) / (m_durationUs / 1e6);
        if (value >= 0 && m_step == 2) {
            m_progress = 0.1 + 0.9 * qBound(0.0, value, 1.0);
            emit changed();
        }
    };
    connect(&m_process, &QProcess::readyReadStandardError, this, [this, read] { read(m_process.readAllStandardError()); });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this, read] { read(m_process.readAllStandardOutput()); });
}

Transcriber::~Transcriber()
{
    cancelAll();
}

void Transcriber::setOptions(const Options &options)
{
    m_options = options;
    m_failed.clear();
    // New cache place, engine or model: what was known absent, and the
    // engine and model found, are asked again.
    m_absent.clear();
    m_engineKnown = false;
    m_modelKnown = false;
    bump();
}

// Each changed path is taken off the negative cache where it changes:
// clearing all of it here re-read every store file on the next check
// (auto-sync checks the whole sequence two seconds after every edit).
void Transcriber::bump()
{
    ++m_revision;
    emit changed();
}

// Found once per set of options: it was a PATH search for up to five names
// on every read, and QML re-reads it on every progress line.
QString Transcriber::engine() const
{
    if (m_engineKnown)
        return m_engine;
    if (!m_options.command.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(m_options.command);
        m_engine = !found.isEmpty() ? found : (QFileInfo(m_options.command).isExecutable() ? m_options.command : QString());
    } else {
        m_engine = findOnPath({"whisper-cli", "whisper-cpp", "whisper.cpp", "whisper", "whisper-ctranslate2"});
    }
    m_engineKnown = true;
    return m_engine;
}

bool Transcriber::isCpp() const
{
    const QString name = QFileInfo(engine()).fileName();
    return name.contains("cli") || name.contains("cpp") || name == "main";
}

QString Transcriber::model() const
{
    if (!isCpp())
        return m_options.model.isEmpty() ? QStringLiteral("base") : m_options.model;
    if (!m_options.model.isEmpty() && QFileInfo::exists(m_options.model))
        return m_options.model;
    // The folder scan (twelve places) once per set of options.
    if (!m_modelKnown) {
        m_model = findGgmlModel();
        m_modelKnown = true;
    }
    return m_model;
}

QString Transcriber::storePath(const QString &path) const
{
    if (m_options.cache == "none")
        return {};
    if (m_options.cache == "nextToMedia" && QFileInfo(QFileInfo(path).absolutePath()).isWritable())
        return path + ".transcript.json";
    const QString key = QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24));
    return QDir(m_options.cacheFolder).filePath("transcripts/" + key + ".json");
}

bool Transcriber::hasTranscript(const QString &path) const
{
    // A stored transcript of an older version of the file (one re-encoded
    // or replaced at the same path) doesn't count as one. The store is
    // written compact with sorted keys, so "modified" comes before the
    // segments: the head of the file answers without parsing all of it
    // (the context menu and auto-sync ask this for whole sequences).
    if (m_memory.contains(path))
        return true;
    if (m_absent.contains(path))
        return false;
    const QString store = storePath(path);
    QFile file(store);
    if (store.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        m_absent.insert(path);
        return false;
    }
    static const QRegularExpression stamp(QStringLiteral("\"modified\":\"([^\"]*)\""));
    const QRegularExpressionMatch m = stamp.match(QString::fromUtf8(file.read(4096)));
    if (!m.hasMatch())
        return loadStore(path); // an older layout: read it all
    if (m.captured(1) != QFileInfo(path).lastModified().toString(Qt::ISODate)) {
        m_absent.insert(path);
        return false;
    }
    return true;
}

bool Transcriber::loadStore(const QString &path) const
{
    if (m_memory.contains(path))
        return true;
    if (m_absent.contains(path))
        return false;
    const QString store = storePath(path);
    QFile file(store);
    if (store.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        m_absent.insert(path);
        return false;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    if (root.value("modified").toString() != QFileInfo(path).lastModified().toString(Qt::ISODate)) {
        m_absent.insert(path);
        return false;
    }
    const_cast<Transcriber *>(this)->m_memory.insert(path, root.value("segments").toArray().toVariantList());
    return true;
}

QVariantList Transcriber::transcriptOf(const QString &path) const
{
    if (!loadStore(path))
        return {};
    return m_memory.value(path);
}

QVariantList Transcriber::searchTranscripts(const QStringList &paths, const QString &needle, int limit) const
{
    QVariantList out;
    const QString q = needle.trimmed();
    if (q.isEmpty() || limit <= 0)
        return out;
    for (const QString &path : paths) {
        if (path.isEmpty() || !loadStore(path))
            continue;
        for (const QVariant &v : m_memory.value(path)) {
            const QVariantMap seg = v.toMap();
            const QString text = seg.value("text").toString().trimmed();
            if (!text.contains(q, Qt::CaseInsensitive))
                continue;
            out.append(QVariantMap{{"path", path}, {"start", seg.value("start")}, {"end", seg.value("end")}, {"text", text}});
            if (out.size() >= limit)
                return out;
        }
    }
    return out;
}

void Transcriber::cancelSearchTranscripts()
{
    m_searchGen->fetch_add(1, std::memory_order_acq_rel);
}

int Transcriber::startSearchTranscripts(const QStringList &paths, const QString &needle, int limit)
{
    const int gen = m_searchGen->fetch_add(1, std::memory_order_acq_rel) + 1;
    const QString q = needle.trimmed();
    if (q.isEmpty() || limit <= 0 || paths.isEmpty()) {
        QMetaObject::invokeMethod(this, [this, gen] {
            if (m_searchGen->load(std::memory_order_acquire) == gen)
                emit transcriptSearchReady(gen, {});
        }, Qt::QueuedConnection);
        return gen;
    }

    // Snapshot cached transcripts + disk store paths on GUI thread (no disk I/O).
    struct Entry {
        QString path;
        QString store;
        bool hasMemory = false;
        QVariantList segments;
    };
    QVector<Entry> work;
    work.reserve(paths.size());
    for (const QString &path : paths) {
        if (path.isEmpty() || m_absent.contains(path))
            continue;
        if (m_memory.contains(path)) {
            work.append({path, {}, true, m_memory.value(path)});
        } else {
            const QString sp = storePath(path);
            if (!sp.isEmpty())
                work.append({path, sp, false, {}});
        }
    }

    QPointer<Transcriber> self(this);
    auto genRef = m_searchGen;
    ioPool()->start([self, genRef, gen, work = std::move(work), q, limit] {
        lowerThisThreadPriority();
        QVariantList out;
        QHash<QString, QVariantList> loaded;
        QSet<QString> absent;
        for (const Entry &entry : work) {
            if (genRef->load(std::memory_order_acquire) != gen || shuttingDown())
                return;
            QVariantList segs;
            if (entry.hasMemory) {
                segs = entry.segments;
            } else {
                QFile file(entry.store);
                if (!file.open(QIODevice::ReadOnly)) {
                    absent.insert(entry.path);
                    continue;
                }
                const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
                if (!root.contains("segments")) {
                    absent.insert(entry.path);
                    continue;
                }
                segs = root.value("segments").toArray().toVariantList();
                loaded.insert(entry.path, segs);
            }
            for (const QVariant &v : segs) {
                if (genRef->load(std::memory_order_acquire) != gen || shuttingDown())
                    return;
                const QVariantMap seg = v.toMap();
                const QString text = seg.value("text").toString().trimmed();
                if (!text.contains(q, Qt::CaseInsensitive))
                    continue;
                out.append(QVariantMap{{"path", entry.path}, {"start", seg.value("start")}, {"end", seg.value("end")}, {"text", text}});
                if (out.size() >= limit)
                    break;
            }
            if (out.size() >= limit)
                break;
        }
        QMetaObject::invokeMethod(qApp, [self, genRef, gen, out = std::move(out), loaded = std::move(loaded), absent = std::move(absent)] {
            if (!self)
                return;
            for (const QString &p : absent)
                self->m_absent.insert(p);
            for (auto it = loaded.cbegin(); it != loaded.cend(); ++it) {
                self->m_absent.remove(it.key());
                self->m_memory.insert(it.key(), it.value());
            }
            if (genRef->load(std::memory_order_acquire) == gen)
                emit self->transcriptSearchReady(gen, out);
        }, Qt::QueuedConnection);
    });
    return gen;
}

bool Transcriber::replaceTranscript(const QString &path, const QVariantList &segments)
{
    if (path.isEmpty())
        return false;
    m_absent.remove(path);
    m_memory.insert(path, segments);
    writeStore(path, segments);
    bump();
    return true;
}

void Transcriber::writeStore(const QString &path, const QVariantList &segments) const
{
    writeStoreFile(storePath(path), path, QFileInfo(engine()).fileName(), segments);
}

void Transcriber::writeStoreFile(const QString &store, const QString &path, const QString &engineName, const QVariantList &segments)
{
    if (store.isEmpty())
        return;
    QDir().mkpath(QFileInfo(store).absolutePath());
    QSaveFile file(store);
    if (file.open(QIODevice::WriteOnly)) {
        const QJsonObject root{{"media", path}, {"modified", QFileInfo(path).lastModified().toString(Qt::ISODate)},
                               {"engine", engineName}, {"segments", QJsonArray::fromVariantList(segments)}};
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

bool Transcriber::clearTranscript(const QString &path)
{
    m_memory.remove(path);
    const QString store = storePath(path);
    const bool removed = !store.isEmpty() && QFile::remove(store);
    m_absent.insert(path);
    bump();
    return removed;
}

void Transcriber::transcribe(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (path.isEmpty() || path.contains("://") || m_queue.contains(path) || path == m_current)
            continue;
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.hasAudio)
            continue;
        m_queue.append(path);
    }
    emit changed();
    if (m_current.isEmpty())
        next();
}

void Transcriber::transcribeWith(const QStringList &paths, const QVariantMap &options)
{
    for (const QString &path : paths)
        if (!path.isEmpty())
            m_jobOptions.insert(path, options);
    transcribe(paths);
}

QStringList Transcriber::sequencePathsWithout() const
{
    QStringList paths;
    QSet<QString> seen; // each file looked at once, however many clips use it
    const TimelineState &state = m_timeline->state();
    for (const Clip &clip : state.clips) {
        if (clip.video || clip.path.isEmpty() || seen.contains(clip.path))
            continue;
        seen.insert(clip.path);
        if (!clip.path.contains("://") && !hasTranscript(clip.path) && !m_failed.contains(clip.path))
            paths.append(clip.path);
    }
    return paths;
}

void Transcriber::setAutoScope(const QString &scope)
{
    const QString next = scope == "all" || scope == "sequence" ? scope : QString();
    if (next == m_autoScope)
        return;
    m_autoScope = next;
    if (!m_autoSync) {
        m_autoSync = new QTimer(this);
        m_autoSync->setSingleShot(true);
        m_autoSync->setInterval(2000);
        connect(m_autoSync, &QTimer::timeout, this, [this] {
            if (m_autoScope == "sequence" && !engine().isEmpty())
                transcribeSequence();
        });
        // Edits restart the wait, so a drag or a run of edits checks once.
        connect(m_timeline, &Timeline::stateChanged, m_autoSync, [this] {
            if (m_autoScope == "sequence")
                m_autoSync->start();
        });
    }
    if (m_autoScope == "sequence")
        m_autoSync->start();
    else
        m_autoSync->stop();
}

void Transcriber::mediaImported(const QStringList &paths)
{
    if (m_autoScope == "all" && !engine().isEmpty())
        transcribe(paths);
}

int Transcriber::transcribeSequence()
{
    const QStringList paths = sequencePathsWithout();
    transcribe(paths);
    return int(paths.size());
}

void Transcriber::cancelAll()
{
    ++m_jobSerial; // whatever a worker is still doing for the job is dropped
    m_queue.clear();
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelling = true;
        m_process.kill();
        m_process.waitForFinished(2000);
        m_cancelling = false;
    }
    m_current.clear();
    m_jobOptions.clear();
    m_job.clear();
    m_work.reset();
    emit changed();
}

void Transcriber::cancelPaths(const QStringList &paths)
{
    const QSet<QString> drop(paths.begin(), paths.end());
    m_queue.removeIf([&](const QString &p) { return drop.contains(p); });
    for (const QString &p : paths)
        m_jobOptions.remove(p);
    if (m_current.isEmpty() || !drop.contains(m_current)) {
        emit changed();
        return;
    }
    ++m_jobSerial; // a worker's late result for it is dropped
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelling = true;
        m_process.kill();
        m_process.waitForFinished(2000);
        m_cancelling = false;
    }
    m_current.clear();
    m_job.clear();
    next();
}

void Transcriber::next()
{
    m_work.reset();
    if (m_queue.isEmpty()) {
        m_current.clear();
        emit changed();
        return;
    }
    m_current = m_queue.takeFirst();
    m_job = m_jobOptions.take(m_current);
    m_progress = 0;
    m_lastError.clear();
    if (engine().isEmpty()) {
        finish(false, tr("no speech engine is installed (whisper.cpp's whisper-cli or OpenAI Whisper)"));
        return;
    }
    if (model().isEmpty()) {
        finish(false, tr("whisper.cpp needs a model file (ggml-base.bin, say); set it in Preferences > Media Analysis & Transcription"));
        return;
    }
    m_work = std::make_unique<QTemporaryDir>();
    ++m_jobSerial;
    // The length (only for the progress of engines that print times) is
    // probed on a worker: it opens the file and reads into it.
    m_durationUs = 0;
    {
        const QString path = m_current;
        const quint64 job = m_jobSerial;
        QPointer<Transcriber> self(this);
        (void)QtConcurrent::run([self, path, job] {
            const qint64 us = MediaInfo::probe(path).durationUs;
            QMetaObject::invokeMethod(qApp, [self, job, us] {
                if (self && self->m_jobSerial == job)
                    self->m_durationUs = us;
            }, Qt::QueuedConnection);
        });
    }
    emit changed();
    // Step 1: the sound as 16 kHz mono, what whisper models take.
    m_step = 1;
    // One channel of a multichannel recording (a lav on channel 2, say),
    // or every channel mixed.
    const int channel = m_job.value("channel", 0).toInt();
    QStringList mix{"-ac", "1"};
    if (channel >= 1)
        mix = {"-af", QStringLiteral("pan=mono|c0=c%1").arg(channel - 1)};
    m_process.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-y", "-i", m_current, "-vn"} + mix
                                  + QStringList{"-ar", "16000", "-c:a", "pcm_s16le", m_work->filePath("audio.wav")});
}

QString Transcriber::promptText() const
{
    // The project's vocabulary (names, product terms) leads, so whisper
    // spells them as I do; the filler sample keeps "um" and "uh".
    QStringList parts;
    if (!m_options.vocabulary.trimmed().isEmpty())
        parts << m_options.vocabulary.trimmed();
    if (m_options.keepFillers)
        parts << fillerPrompt();
    return parts.join(' ');
}

QString Transcriber::vadModel() const
{
    if (!isCpp() || !m_options.skipSilence)
        return {};
    if (m_vadChecked != engine()) {
        m_vadChecked = engine();
        m_vadFound = findVadModel(engine(), model());
    }
    return m_vadFound;
}

// Whether this whisper.cpp build has --vad (it asks the engine's --help,
// up to five seconds) and a VAD model installed. Any thread.
QString Transcriber::findVadModel(const QString &engine, const QString &model)
{
    QProcess help;
    help.start(engine, {"--help"});
    help.waitForFinished(5000);
    const QByteArray text = help.readAllStandardOutput() + help.readAllStandardError();
    if (!text.contains("--vad"))
        return {};
    const QString home = QDir::homePath();
    for (const QString &folder : {QFileInfo(model).absolutePath(), home + "/.cache/whisper.cpp", home + "/.local/share/whisper.cpp/models",
                                  QString("/usr/share/whisper.cpp/models"), QString("/usr/local/share/whisper.cpp/models")}) {
        const QFileInfoList files = QDir(folder).entryInfoList({"ggml-silero*.bin", "*vad*.bin"}, QDir::Files);
        if (!files.isEmpty())
            return files.first().absoluteFilePath();
    }
    return {};
}

// Without whisper's VAD, an energy gate: the quiet stretches come out of
// the audio before decoding (less to decode, fewer hallucinated words in
// the silence), and the times are mapped back afterwards.
QVector<silence::Range> Transcriber::gateFile(const QString &wav)
{
    QFile file(wav);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray bytes = file.readAll();
    file.close();
    // Walk the RIFF chunks to "data": a LIST/INFO chunk ffmpeg copies the
    // source's tags into can hold the word "data" itself.
    qsizetype dataAt = -1;
    for (qsizetype at = 12; at + 8 <= bytes.size();) {
        const quint32 size = qFromLittleEndian<quint32>(bytes.constData() + at + 4);
        if (bytes.mid(at, 4) == "data") {
            dataAt = at;
            break;
        }
        at += 8 + qsizetype(size) + (size & 1);
    }
    if (dataAt < 0 || bytes.size() < dataAt + 8)
        return {};
    const qsizetype start = dataAt + 8;
    const qsizetype count = (bytes.size() - start) / 2;
    QVector<float> samples(count);
    const auto *pcm = reinterpret_cast<const qint16 *>(bytes.constData() + start);
    for (qsizetype i = 0; i < count; ++i)
        samples[i] = pcm[i] / 32768.0f;
    const QVector<silence::Range> regions = silence::speechRegions(samples, 16000, -45, 16000, 4000);
    qint64 kept = 0;
    for (const silence::Range &r : regions)
        kept += r.end - r.start;
    // Not worth it for less than a tenth cut, or when it would cut it all.
    if (regions.isEmpty() || kept > count * 9 / 10)
        return {};
    QByteArray out = bytes.left(start);
    for (const silence::Range &r : regions)
        out.append(bytes.constData() + start + r.start * 2, (r.end - r.start) * 2);
    const quint32 dataBytes = quint32(kept * 2), riff = quint32(out.size() - 8);
    memcpy(out.data() + dataAt + 4, &dataBytes, 4);
    memcpy(out.data() + 4, &riff, 4);
    QSaveFile gated(wav);
    if (gated.open(QIODevice::WriteOnly) && gated.write(out) == out.size() && gated.commit())
        return regions;
    return {};
}

void Transcriber::startEngine()
{
    m_step = 2;
    m_progress = 0.1;
    emit changed();
    const QString wav = m_work->filePath("audio.wav");
    // Asking the engine for --vad (a process it waits on) and the energy
    // gate (the whole recording read, measured and rewritten) take seconds
    // on a long file: a worker does them, and the engine starts after.
    m_gate.clear();
    const bool wantVad = isCpp() && m_options.skipSilence && m_vadChecked != engine();
    const bool skip = m_options.skipSilence;
    const QString engineNow = engine(), modelNow = model();
    QString vadKnown = isCpp() && skip && !wantVad ? m_vadFound : QString();
    const quint64 job = m_jobSerial;
    QPointer<Transcriber> self(this);
    (void)QtConcurrent::run([=] {
        const QString vad = wantVad ? findVadModel(engineNow, modelNow) : vadKnown;
        const QVector<silence::Range> gate = skip && vad.isEmpty() ? gateFile(wav) : QVector<silence::Range>();
        QMetaObject::invokeMethod(qApp, [self, job, wantVad, engineNow, vad, gate] {
            if (!self || self->m_jobSerial != job || self->m_step != 2)
                return; // cancelled meanwhile
            if (wantVad) {
                self->m_vadChecked = engineNow;
                self->m_vadFound = vad;
            }
            self->m_gate = gate;
            self->launchEngine();
        }, Qt::QueuedConnection);
    });
}

void Transcriber::launchEngine()
{
    const QString wav = m_work->filePath("audio.wav");
    QStringList args;
    // This job's language and speaker choice, else Preferences'.
    const QString jobLanguage = m_job.value("language").toString();
    const bool autoLanguage = jobLanguage.isEmpty() ? m_options.autoLanguage : jobLanguage == QLatin1String("auto");
    const QString language = jobLanguage.isEmpty() || jobLanguage == QLatin1String("auto") ? m_options.language : jobLanguage;
    const bool speakers = m_job.contains("speakers") ? m_job.value("speakers").toBool() : m_options.speakers;
    if (isCpp()) {
        // Full JSON: each token's time, for word-level editing.
        args << "-m" << model() << "-f" << wav << "-ojf" << "-of" << m_work->filePath("out") << "-pp"
             << "-l" << (autoLanguage || language.trimmed().isEmpty() ? QStringLiteral("auto") : language)
             << "-t" << QString::number(qBound(1, QThread::idealThreadCount() - 1, 8));
        // Speaker turns need a tinydiarize model.
        if (speakers && model().contains("tdrz"))
            args << "-tdrz";
        if (const QString prompt = promptText(); !prompt.isEmpty())
            args << "--prompt" << prompt;
        // whisper.cpp's own voice activity detection skips silence before
        // decoding, when this build has it and a VAD model is installed.
        if (const QString vad = vadModel(); !vad.isEmpty())
            args << "--vad" << "-vm" << vad;
    } else {
        args << wav << "--model" << model() << "--output_format" << "json" << "--output_dir" << m_work->path()
             << "--verbose" << "True" << "--fp16" << "False" << "--word_timestamps" << "True";
        if (const QString prompt = promptText(); !prompt.isEmpty())
            args << "--initial_prompt" << prompt;
        if (!autoLanguage)
            args << "--language" << language;
    }
    m_process.start(engine(), args);
}

void Transcriber::finish(bool ok, const QString &error)
{
    const QString path = m_current;
    if (ok && m_work) {
        // Whisper's JSON (every token, often megabytes) is parsed and the
        // store written on a worker; the result lands back here.
        const QString file = m_work->filePath(isCpp() ? "out.json" : "audio.json");
        const bool cpp = isCpp();
        const QVector<silence::Range> gate = m_gate;
        const bool single = m_job.contains("speakers") && !m_job.value("speakers").toBool();
        const QString store = storePath(path);
        const QString engineName = QFileInfo(engine()).fileName();
        const quint64 job = m_jobSerial;
        m_step = 3; // reading the result
        QPointer<Transcriber> self(this);
        (void)QtConcurrent::run([=] {
            QFile out(file);
            bool read = out.open(QIODevice::ReadOnly);
            QVariantList segments;
            if (read) {
                segments = cpp ? parseWhisperCpp(out.readAll()) : parseWhisper(out.readAll());
                if (!gate.isEmpty())
                    segments = transcript::ungate(segments, gate, 16000);
                // Speaker labeling off for this job: one speaker throughout.
                if (single)
                    segments = transcript::singleSpeaker(segments);
                writeStoreFile(store, path, engineName, segments);
            }
            QMetaObject::invokeMethod(qApp, [self, job, path, read, segments] {
                if (!self || self->m_jobSerial != job)
                    return;
                self->finished(path, read, segments, read ? QString() : tr("the speech engine stopped"));
            }, Qt::QueuedConnection);
        });
        return;
    }
    finished(path, false, {}, error);
}

void Transcriber::finished(const QString &path, bool ok, const QVariantList &segments, const QString &error)
{
    if (ok) {
        m_absent.remove(path);
        m_memory.insert(path, segments);
        emit message(tr("Transcribed %1").arg(QFileInfo(path).fileName()));
        emit transcribed(path);
    } else if (!path.isEmpty()) {
        m_failed.insert(path);
        m_lastError = error.isEmpty() ? tr("the speech engine stopped") : error;
        emit message(tr("Couldn't transcribe %1: %2").arg(QFileInfo(path).fileName(), m_lastError));
    }
    m_current.clear();
    m_step = 0;
    bump();
    next();
}

QVariantList Transcriber::parseWhisperCpp(const QByteArray &json)
{
    QVariantList segments;
    int speaker = 1;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).object().value("transcription").toArray()) {
        const QJsonObject s = value.toObject();
        const QJsonObject offsets = s.value("offsets").toObject();
        const double start = offsets.contains("from") ? offsets.value("from").toDouble() / 1000 : secondsOfStamp(s.value("timestamps").toObject().value("from").toString());
        const double end = offsets.contains("to") ? offsets.value("to").toDouble() / 1000 : secondsOfStamp(s.value("timestamps").toObject().value("to").toString());
        const QString text = s.value("text").toString().trimmed();
        if (text.isEmpty() || (text.startsWith("[") && text.endsWith("]")))
            continue; // [BLANK_AUDIO], [Music]
        QVariantMap segment{{"start", start}, {"end", qMax(end, start + 0.1)}, {"text", text}, {"speaker", speaker}};
        // -ojf: tokens with times; a token starting with a space starts a
        // word, the rest join the word before.
        QVariantList words;
        QString word;
        double wordStart = 0, wordEnd = 0;
        // A word is as sure as its least sure token.
        double wordP = 1;
        auto flush = [&] {
            if (!word.trimmed().isEmpty())
                words.append(QVariantMap{{"start", wordStart}, {"end", qMax(wordEnd, wordStart + 0.02)}, {"text", word.trimmed()},
                                         {"p", std::round(wordP * 1000) / 1000}});
            word.clear();
            wordP = 1;
        };
        for (const QJsonValue &t : s.value("tokens").toArray()) {
            const QJsonObject token = t.toObject();
            const QString piece = token.value("text").toString();
            if (piece.startsWith("[_") || piece.isEmpty())
                continue; // [_BEG_], [_TT_150], [_SOT_]...
            const QJsonObject at = token.value("offsets").toObject();
            const double from = at.value("from").toDouble() / 1000, to = at.value("to").toDouble() / 1000;
            if (piece.startsWith(' ') || word.isEmpty()) {
                flush();
                wordStart = from;
            }
            word += piece;
            wordEnd = to;
            if (token.contains("p"))
                wordP = qMin(wordP, token.value("p").toDouble());
        }
        flush();
        if (!words.isEmpty())
            segment.insert("words", words);
        segments.append(segment);
        if (s.value("speaker_turn_next").toBool())
            ++speaker;
    }
    return segments;
}

QVariantList Transcriber::parseWhisper(const QByteArray &json)
{
    QVariantList segments;
    for (const QJsonValue &value : QJsonDocument::fromJson(json).object().value("segments").toArray()) {
        const QJsonObject s = value.toObject();
        const QString text = s.value("text").toString().trimmed();
        if (text.isEmpty())
            continue;
        QVariantMap segment{{"start", s.value("start").toDouble()}, {"end", s.value("end").toDouble()}, {"text", text},
                            {"speaker", s.contains("speaker") ? s.value("speaker").toVariant() : QVariant(1)}};
        // --word_timestamps True.
        QVariantList words;
        for (const QJsonValue &w : s.value("words").toArray()) {
            const QJsonObject o = w.toObject();
            const QString word = o.value("word").toString().trimmed();
            if (!word.isEmpty())
                words.append(QVariantMap{{"start", o.value("start").toDouble()}, {"end", o.value("end").toDouble()}, {"text", word},
                                         {"p", o.value("probability").toDouble(1)}});
        }
        if (!words.isEmpty())
            segment.insert("words", words);
        segments.append(segment);
    }
    return segments;
}

// What the sequence transcript is made from: the audible clips' places,
// trims and files, and the transcripts' revision. Cheap next to building
// it, so an edit that touches none of that keeps the cached transcript.
QByteArray Transcriber::sequenceFingerprint() const
{
    QByteArray key = QByteArray::number(m_revision);
    if (!m_timeline)
        return key;
    const TimelineState &state = m_timeline->state();
    key += '|' + QByteArray::number(state.fps());
    for (const Clip &clip : state.clips) {
        if (clip.video)
            continue;
        const bool muted = state.validTrack(clip.track) && state.tracks[clip.track].muted;
        key += '|' + clip.path.toUtf8() + ':' + QByteArray::number(clip.id) + ':' + QByteArray::number(clip.start) + ':'
             + QByteArray::number(clip.in) + ':' + QByteArray::number(clip.duration) + ':' + QByteArray::number(clip.speed)
             + ':' + QByteArray::number(int(clip.enabled) | int(clip.ignoreTranscript) << 1 | int(clip.reverse) << 2 | int(muted) << 3);
    }
    return key;
}

int Transcriber::sequenceTranscriptRevision() const
{
    const QByteArray key = sequenceFingerprint();
    if (key != m_fingerprintSeen) {
        m_fingerprintSeen = key;
        ++m_fingerprintRevision;
    }
    return m_fingerprintRevision;
}

QVariantList Transcriber::sequenceTranscript() const
{
    if (m_sequenceTranscriptValid)
        return m_sequenceTranscript;
    // Invalidated by an edit, but maybe not one that changes it.
    const QByteArray fingerprint = sequenceFingerprint();
    if (!m_sequenceTranscriptFor.isEmpty() && fingerprint == m_sequenceTranscriptFor) {
        m_sequenceTranscriptValid = true;
        return m_sequenceTranscript;
    }
    m_sequenceTranscriptFor = fingerprint;
    struct Line {
        qint64 start, end;
        QString text;
        QVariant speaker;
        int clipId;
        QString path;
        QVariantList words;
        int segment;
    };
    QVector<Line> lines;
    const TimelineState &state = m_timeline->state();
    const double fps = qMax(1.0, state.fps());
    QSet<QString> seen; // a stereo pair broken out to mono clips says it once
    for (const Clip &clip : state.clips) {
        if (clip.video || !clip.enabled || clip.ignoreTranscript || clip.path.isEmpty() || clip.reverse || qAbs(clip.speed - 1) > 1e-6)
            continue;
        if (state.validTrack(clip.track) && state.tracks[clip.track].muted)
            continue;
        const QString key = clip.path + "@" + QString::number(clip.start) + "/" + QString::number(clip.in);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        const QVariantList segments = transcriptOf(clip.path);
        for (int segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
            const QVariantMap s = segments[segmentIndex].toMap();
            const qint64 from = qint64(std::floor(s.value("start").toDouble() * fps)), to = qint64(std::ceil(s.value("end").toDouble() * fps));
            const qint64 a = qMax(from, clip.in), b = qMin(to, clip.in + clip.duration);
            if (b <= a)
                continue;
            // Its words, in sequence frames; those trimmed off the clip go.
            QVariantList words;
            const QVariantList sourceWords = wordsOf(s);
            for (int wordIndex = 0; wordIndex < sourceWords.size(); ++wordIndex) {
                const QVariantMap word = sourceWords[wordIndex].toMap();
                const qint64 wa = qMax(qint64(std::floor(word.value("start").toDouble() * fps)), clip.in);
                const qint64 wb = qMin(qint64(std::ceil(word.value("end").toDouble() * fps)), clip.in + clip.duration);
                if (wb <= wa)
                    continue;
                const QString text = word.value("text").toString();
                // Where the word lives in the file's transcript (to fix it)
                // and how sure whisper was of it.
                words.append(QVariantMap{{"start", wa - clip.in + clip.start}, {"end", wb - clip.in + clip.start},
                                         {"text", text}, {"filler", isFiller(text)}, {"word", wordIndex},
                                         {"p", word.value("p", 1.0)}});
            }
            lines.append({a - clip.in + clip.start, b - clip.in + clip.start, s.value("text").toString(), s.value("speaker"), clip.id, clip.path, words,
                          segmentIndex});
        }
    }
    std::sort(lines.begin(), lines.end(), [](const Line &x, const Line &y) { return x.start < y.start; });
    QVariantList result;
    for (const Line &line : lines)
        result.append(QVariantMap{{"start", line.start}, {"end", line.end}, {"text", line.text}, {"speaker", line.speaker},
                                  {"clipId", line.clipId}, {"path", line.path}, {"words", line.words}, {"segment", line.segment}});
    m_sequenceTranscript = result;
    m_sequenceTranscriptValid = true;
    return result;
}

bool Transcriber::isFiller(const QString &word)
{
    // Hesitations, with their spellings drawn out ("ummm", "uhh").
    static const QRegularExpression filler("^(u+h*m+|u+h+|e+r+m*|a+h+|h+m+|m+h*m+|uh-?huh|mm-?hmm)$",
                                           QRegularExpression::CaseInsensitiveOption);
    QString bare = word.trimmed();
    static const QRegularExpression edges("^[^\\w]+|[^\\w]+$");
    bare.remove(edges);
    return !bare.isEmpty() && filler.match(bare).hasMatch();
}

QVariantList Transcriber::wordsOf(const QVariantMap &segment)
{
    const QVariantList own = segment.value("words").toList();
    if (!own.isEmpty())
        return own;
    // An older transcript, or an engine without word times: each word gets
    // the segment's time by its share of the letters.
    const QStringList words = segment.value("text").toString().split(' ', Qt::SkipEmptyParts);
    const double start = segment.value("start").toDouble(), end = segment.value("end").toDouble();
    qsizetype letters = 0;
    for (const QString &w : words)
        letters += w.size() + 1;
    QVariantList list;
    double at = start;
    for (const QString &w : words) {
        const double length = letters > 0 ? (end - start) * (w.size() + 1) / double(letters) : 0;
        list.append(QVariantMap{{"start", at}, {"end", at + length}, {"text", w}, {"estimated", true}});
        at += length;
    }
    return list;
}

QVariantList Transcriber::fillerWords() const
{
    QVariantList found;
    for (const QVariant &l : sequenceTranscript()) {
        const QVariantMap line = l.toMap();
        for (const QVariant &w : line.value("words").toList()) {
            QVariantMap word = w.toMap();
            if (word.value("filler").toBool()) {
                word.insert("clipId", line.value("clipId"));
                found.append(word);
            }
        }
    }
    return found;
}

QVariantList Transcriber::pauses(double minSeconds) const
{
    const double fps = qMax(1.0, m_timeline->state().fps());
    const qint64 least = qMax<qint64>(1, std::llround(minSeconds * fps));
    // Every word on the sequence, in order; a pause is a stretch no word
    // (on any clip) covers.
    QVector<QPair<qint64, qint64>> spans;
    for (const QVariant &l : sequenceTranscript())
        for (const QVariant &w : l.toMap().value("words").toList()) {
            const QVariantMap word = w.toMap();
            spans.append({word.value("start").toLongLong(), word.value("end").toLongLong()});
        }
    std::sort(spans.begin(), spans.end());
    QVariantList found;
    qint64 reach = -1;
    for (const auto &span : spans) {
        if (reach >= 0 && span.first - reach >= least)
            found.append(QVariantMap{{"start", reach}, {"end", span.first}});
        reach = qMax(reach, span.second);
    }
    return found;
}

int Transcriber::deleteRanges(const QVariantList &ranges, const QString &label)
{
    // Merged, then taken out last first so earlier ones keep their place.
    QVector<QPair<qint64, qint64>> spans;
    for (const QVariant &r : ranges) {
        const QVariantMap range = r.toMap();
        const qint64 a = range.value("start").toLongLong(), b = range.value("end").toLongLong();
        if (b > a && a >= 0)
            spans.append({a, b});
    }
    std::sort(spans.begin(), spans.end());
    QVector<QPair<qint64, qint64>> merged;
    for (const auto &span : spans) {
        if (!merged.isEmpty() && span.first <= merged.last().second)
            merged.last().second = qMax(merged.last().second, span.second);
        else
            merged.append(span);
    }
    if (merged.isEmpty())
        return 0;
    int count = 0;
    m_timeline->editWith(label, [&](TimelineState &state) {
        for (auto it = merged.crbegin(); it != merged.crend(); ++it)
            if (state.lift(it->first, it->second, true))
                ++count;
    });
    return count;
}

int Transcriber::deleteFillerWords()
{
    return deleteRanges(fillerWords(), tr("Delete Filler Words"));
}

int Transcriber::deletePauses(double minSeconds, int handleFrames)
{
    QVariantList trimmed;
    for (const QVariant &p : pauses(minSeconds)) {
        const QVariantMap pause = p.toMap();
        const qint64 a = pause.value("start").toLongLong() + handleFrames, b = pause.value("end").toLongLong() - handleFrames;
        if (b > a)
            trimmed.append(QVariantMap{{"start", a}, {"end", b}});
    }
    return deleteRanges(trimmed, tr("Delete Pauses"));
}

int Transcriber::createCaptions(int maxChars, bool replaceExisting)
{
    return createCaptionsWith(QVariantMap{{"maxChars", maxChars}, {"replace", replaceExisting}});
}

int Transcriber::createCaptionsWith(const QVariantMap &options)
{
    const QVariantList lines = sequenceTranscript();
    if (lines.isEmpty())
        return 0;
    // Create Captions: Maximum length in characters, Lines (single or
    // double), Minimum duration, Gap between captions, and Single word
    // (one word per caption, as social video uses).
    const bool singleWord = options.value("singleWord").toBool();
    // Format (and Stream): a new caption track of that standard, whose
    // character and line limits the captions keep to.
    const QString format = options.value("format").toString();
    const CaptionFormat limits = captionFormat(format.isEmpty() ? QStringLiteral("subtitle") : format);
    int maxChars = qMax(singleWord ? 1 : 16, options.value("maxChars", 42).toInt());
    if (!format.isEmpty() && limits.maxChars > 0)
        maxChars = qMin(maxChars, limits.maxChars);
    const int linesPer = options.value("lines", 2).toInt() == 1 || (!format.isEmpty() && limits.maxLines == 1) ? 1 : 2;
    const int style = options.value("style", 0).toInt();
    // From a picked stretch of the transcript only: its words, by frame.
    const qint64 rangeFrom = options.value("from", -1).toLongLong(), rangeTo = options.value("to", -1).toLongLong();
    QVariantList picked;
    if (rangeTo > rangeFrom && rangeFrom >= 0) {
        for (const QVariant &v : lines) {
            QVariantMap line = v.toMap();
            if (line.value("end").toLongLong() <= rangeFrom || line.value("start").toLongLong() >= rangeTo)
                continue;
            const QVariantList words = line.value("words").toList();
            if (!words.isEmpty()) {
                QStringList kept;
                qint64 first = -1, last = -1;
                for (const QVariant &w : words) {
                    const QVariantMap word = w.toMap();
                    const qint64 a = word.value("start").toLongLong(), b = word.value("end").toLongLong();
                    if (a < rangeFrom || b > rangeTo)
                        continue;
                    kept.append(word.value("text").toString().trimmed());
                    first = first < 0 ? a : first;
                    last = b;
                }
                if (kept.isEmpty())
                    continue;
                line.insert("text", kept.join(' '));
                line.insert("start", first);
                line.insert("end", last);
            } else {
                line.insert("start", qMax(rangeFrom, line.value("start").toLongLong()));
                line.insert("end", qMin(rangeTo, line.value("end").toLongLong()));
            }
            picked.append(line);
        }
        if (picked.isEmpty())
            return 0;
    }
    const QVariantList &source = picked.isEmpty() ? lines : picked;
    const bool replaceExisting = options.value("replace").toBool();
    const TimelineState &now = m_timeline->state();
    const qint64 minFrames = std::llround(qMax(0.0, options.value("minSeconds", 0).toDouble()) * now.fps());
    const qint64 gap = qMax<qint64>(0, options.value("gapFrames", 0).toLongLong());
    int count = 0;
    m_timeline->editWith(tr("Create Captions"), [&](TimelineState &state) {
        if (!format.isEmpty()) {
            CaptionTrack track;
            const QString fallback = state.captionTracks.isEmpty() ? QStringLiteral("Subtitle") : QStringLiteral("Subtitle %1").arg(state.captionTracks.size() + 1);
            track.name = options.value("trackName").toString().trimmed().left(80);
            track.format = isCaptionStandard(format) ? format : QStringLiteral("subtitle");
            if (track.name.isEmpty())
                track.name = track.format == QLatin1String("subtitle") ? fallback : track.format.toUpper() + (options.value("stream").toString().isEmpty() ? QString() : " " + options.value("stream").toString());
            const QStringList streams = captionFormat(track.format).streams;
            track.stream = streams.contains(options.value("stream").toString()) ? options.value("stream").toString() : streams.value(0);
            state.captionTracks.append(track);
            state.activeCaptionTrack = int(state.captionTracks.size()) - 1;
        }
        if (style > 0 && state.findCaptionStyle(style) && state.activeCaptionTrack >= 0 && state.activeCaptionTrack < state.captionTracks.size())
            state.captionTracks[state.activeCaptionTrack].style = style;
        if (replaceExisting && format.isEmpty()) {
            QList<int> ids;
            for (const Caption &c : state.captions)
                if (c.track == state.activeCaptionTrack)
                    ids.append(c.id);
            for (const int id : ids)
                state.removeCaption(id);
        }
        qint64 lastEnd = 0;
        for (const QVariant &v : source) {
            const QVariantMap line = v.toMap();
            const qint64 start = qMax(line.value("start").toLongLong(), lastEnd);
            const qint64 end = line.value("end").toLongLong();
            if (end <= start)
                continue;
            // Words into pieces of up to maxChars a line, each given time by
            // its share of the characters.
            const QStringList words = line.value("text").toString().split(' ', Qt::SkipEmptyParts);
            QStringList pieces;
            if (singleWord) {
                pieces = words;
            } else {
                QString piece;
                for (const QString &word : words) {
                    if (!piece.isEmpty() && piece.size() + 1 + word.size() > maxChars * linesPer) {
                        pieces.append(piece);
                        piece.clear();
                    }
                    piece += (piece.isEmpty() ? "" : " ") + word;
                }
                if (!piece.isEmpty())
                    pieces.append(piece);
            }
            qint64 total = 0;
            for (const QString &p : pieces)
                total += p.size();
            qint64 at = start;
            for (int i = 0; i < pieces.size() && at < end; ++i) {
                QString text = pieces[i];
                // Double lines: break near the middle.
                if (linesPer == 2 && !singleWord && text.size() > maxChars) {
                    // Near the middle, the first line never longer than a row.
                    int cut = text.lastIndexOf(' ', std::min<qsizetype>(text.size() / 2 + 4, maxChars));
                    if (cut <= 0)
                        cut = text.indexOf(' ', text.size() / 2);
                    if (cut > 0)
                        text[cut] = '\n';
                }
                qint64 length = i == pieces.size() - 1 ? end - at : qMax<qint64>(1, (end - start) * pieces[i].size() / qMax<qint64>(1, total));
                length = qMin(qMax(length, minFrames), end - at);
                // The gap comes out of this caption's tail, never below a frame.
                const qint64 shown = i < pieces.size() - 1 ? qMax<qint64>(1, length - gap) : length;
                if (shown <= 0)
                    break;
                state.addCaption(at, shown, text);
                at += length;
                ++count;
            }
            lastEnd = end;
        }
    });
    return count;
}
