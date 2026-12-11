#include "ingest.h"
#include "exporter.h"
#include "parallel.h"
#include <QElapsedTimer>

#include "ffmpeg.h"
#include "mediainfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThread>
#include <atomic>

namespace {
}

Ingest::Ingest(QObject *parent)
    : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    ff::lowerPriority(&m_process);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (m_job.mode != "transcode")
            return;
        if (code != 0 && status == QProcess::NormalExit && m_hardware) {
            // The GPU refused this file: once more, all in software.
            qInfo().noquote() << "Ingest of" << QFileInfo(m_job.path).fileName() << "failed on the GPU; transcoding in software:"
                              << QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed().right(200);
            m_hardware = false;
            QFile::remove(m_partial);
            m_process.start("ffmpeg", ffmpegArguments(m_job.path, m_partial, m_job.preset, false));
            return;
        }
        finish(code == 0 && status == QProcess::NormalExit, QString::fromLocal8Bit(m_process.readAllStandardError()).trimmed());
    });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && m_job.mode == "transcode")
            finish(false, tr("ffmpeg isn't installed"));
    });
    // ffmpeg -progress: out_time_us=... lines.
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        while (m_process.canReadLine()) {
            const QByteArray line = m_process.readLine().trimmed();
            if (line.startsWith("out_time_us=") && m_durationUs > 0) {
                m_progress = qBound(0.0, line.mid(12).toDouble() / double(m_durationUs), 1.0);
                emit changed();
            }
        }
    });
}

Ingest::~Ingest()
{
    // At quit: nothing to report to, so a short wait for the kill only.
    m_process.disconnect(this);
    m_queue.clear();
    if (m_copyCancel)
        m_copyCancel->store(true);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.kill();
        m_process.waitForFinished(300);
    }
}

QString Ingest::targetFor(const QString &path, const QString &folder, const QString &mode, const QString &preset)
{
    const QFileInfo info(path);
    if (mode != "transcode")
        return QDir(folder).filePath(info.fileName());
    const QString suffix = preset == "h264" ? "mp4" : preset == "dnxhr" ? "mxf" : "mov";
    return QDir(folder).filePath(info.completeBaseName() + "." + suffix);
}

QStringList Ingest::ffmpegArguments(const QString &input, const QString &output, const QString &preset, bool hardware)
{
    // With `hardware` the GPU decodes, and encodes H.264 when it has an
    // encoder; x264 otherwise, at a preset a 2-4 core laptop gets through.
    QStringList args{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"};
    if (hardware)
        args += ff::hwaccelArguments();
    args += QStringList{"-i", input, "-map", "0:v:0?", "-map", "0:a?", "-map_metadata", "0"};
    const QStringList gpuEncoder = hardware && preset == "h264" ? Exporter::gpuH264Arguments(18) : QStringList();
    if (preset == "h264")
        args += (gpuEncoder.isEmpty() ? QStringList{"-c:v", "libx264", "-preset", "veryfast", "-crf", "16", "-pix_fmt", "yuv420p"} : gpuEncoder)
              + ff::backgroundThreads()
              + QStringList{"-c:a", "aac", "-b:a", "320k", "-movflags", "+faststart", "-f", "mp4"};
    else if (preset == "dnxhr")
        args += {"-c:v", "dnxhd", "-profile:v", "dnxhr_hq", "-pix_fmt", "yuv422p", "-c:a", "pcm_s24le", "-f", "mxf"};
    else if (preset == "proresLt")
        args += ff::proresArguments("lt", "yuv422p10le") + QStringList{"-c:a", "pcm_s24le", "-f", "mov"};
    else
        args += ff::proresArguments("standard", "yuv422p10le") + QStringList{"-c:a", "pcm_s24le", "-f", "mov"};
    args += output;
    return args;
}

void Ingest::add(const QStringList &paths, const QString &mode, const QString &folder, const QString &preset)
{
    for (const QString &path : paths) {
        const QFileInfo info(path);
        if (!info.isFile())
            continue;
        // Already where it should be: nothing to copy.
        if (mode == "copy" && QDir(folder).absolutePath() == info.absolutePath())
            continue;
        m_queue.append({path, mode, folder, preset});
    }
    emit changed();
    if (m_current.isEmpty())
        next();
}

void Ingest::cancelAll()
{
    m_queue.clear();
    if (m_copyCancel)
        m_copyCancel->store(true);
    // Killed without waiting (a process stuck on a network volume held the
    // GUI thread up to 3 s here): its finished signal cleans up and, with
    // the queue empty, ends the run.
    if (m_process.state() != QProcess::NotRunning)
        m_process.kill();
}

void Ingest::next()
{
    if (m_queue.isEmpty()) {
        m_current.clear();
        emit changed();
        return;
    }
    m_job = m_queue.takeFirst();
    m_current = m_job.path;
    m_progress = 0;
    const QString target = targetFor(m_job.path, m_job.folder, m_job.mode, m_job.preset);
    if (!QDir().mkpath(m_job.folder)) {
        finish(false, tr("couldn't create %1").arg(m_job.folder));
        return;
    }
    // A file of that name already there: the same size is taken as the
    // same file (ingested before); otherwise a number is added.
    QString destination = target;
    // Same size alone isn't the same file (cameras reuse names, spanned
    // clips are fixed-size chunks): their first and last megabytes match too.
    if (m_job.mode == "copy" && QFileInfo(destination).size() == QFileInfo(m_job.path).size()
        && sameEnds(destination, m_job.path)) {
        emit changed();
        m_partial.clear();
        emit ingested(m_job.path, destination);
        // The next file from the event loop, not by recursing: 300 files
        // already there were 300 nested calls (and relinks) in one go.
        QMetaObject::invokeMethod(this, &Ingest::next, Qt::QueuedConnection);
        return;
    }
    for (int i = 2; QFileInfo::exists(destination); ++i)
        destination = QDir(m_job.folder).filePath(QString("%1 %2.%3").arg(QFileInfo(target).completeBaseName()).arg(i).arg(QFileInfo(target).suffix()));
    m_partial = destination + ".partial";
    emit changed();

    if (m_job.mode == "transcode") {
        m_durationUs = MediaInfo::probe(m_job.path).durationUs;
        m_hardware = !ff::hwaccelArguments().isEmpty() || (m_job.preset == "h264" && !Exporter::gpuH264Arguments(18).isEmpty());
        m_process.start("ffmpeg", ffmpegArguments(m_job.path, m_partial, m_job.preset, m_hardware));
        return;
    }
    // Copy in chunks on a thread, reporting progress back here. Each copy
    // has its own cancel flag (one shared flag, reset by the next copy, let
    // a cancelled copy run on and finish into the next job's file).
    m_copyCancel = std::make_shared<std::atomic<bool>>(false);
    QPointer<Ingest> self(this);
    const QString from = m_job.path, partial = m_partial;
    // On the I/O pool (a new thread per file before).
    ioPool()->start([self, from, partial, cancel = m_copyCancel] {
        QFile in(from), out(partial);
        bool ok = in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly);
        const qint64 total = qMax<qint64>(1, in.size());
        qint64 done = 0;
        QByteArray buffer(8 << 20, Qt::Uninitialized);
        // Progress about ten times a second, not per 8 MB chunk (over a
        // hundred a second on a fast disk, each re-running the bindings).
        QElapsedTimer reported;
        reported.start();
        while (ok && !in.atEnd()) {
            if (cancel->load()) {
                ok = false;
                break;
            }
            const qint64 n = in.read(buffer.data(), buffer.size());
            ok = n >= 0 && out.write(buffer.constData(), n) == n;
            done += qMax<qint64>(0, n);
            if (reported.elapsed() < 100 && !in.atEnd())
                continue;
            reported.restart();
            const double progress = double(done) / double(total);
            QMetaObject::invokeMethod(self, [self, progress] {
                if (self) {
                    self->m_progress = progress;
                    emit self->changed();
                }
            }, Qt::QueuedConnection);
        }
        // The last buffered bytes reach the disk, and the copy is whole,
        // before it counts (a full disk lost the tail silently before).
        ok = ok && out.flush();
        out.close();
        ok = ok && out.error() == QFileDevice::NoError && QFileInfo(partial).size() == in.size();
        if (!ok)
            QFile::remove(partial); // cancelled or failed: no multi-GB leftover
        QMetaObject::invokeMethod(self, [self, ok, partial] {
            // Only for the job it was copying.
            if (self && self->m_partial == partial)
                self->finish(ok, ok ? QString() : tr("the copy failed"));
        }, Qt::QueuedConnection);
    });
}

bool Ingest::sameEnds(const QString &a, const QString &b)
{
    QFile fa(a), fb(b);
    if (!fa.open(QIODevice::ReadOnly) || !fb.open(QIODevice::ReadOnly) || fa.size() != fb.size())
        return false;
    constexpr qint64 chunk = 1 << 20;
    if (fa.read(chunk) != fb.read(chunk))
        return false;
    const qint64 tail = qMax<qint64>(0, fa.size() - chunk);
    return fa.seek(tail) && fb.seek(tail) && fa.read(chunk) == fb.read(chunk);
}

void Ingest::finish(bool ok, const QString &error)
{
    const QString partial = m_partial;
    m_partial.clear();
    if (partial.isEmpty()) {
        next();
        return;
    }
    const QString destination = partial.chopped(QStringLiteral(".partial").size());
    if (ok && QFile::rename(partial, destination)) {
        emit message(tr("Ingested %1").arg(QFileInfo(destination).fileName()));
        emit ingested(m_job.path, destination);
    } else {
        QFile::remove(partial);
        emit message(tr("Couldn't ingest %1: %2").arg(QFileInfo(m_job.path).fileName(), error.isEmpty() ? tr("stopped") : error.section('\n', 0, 0)));
    }
    next();
}
