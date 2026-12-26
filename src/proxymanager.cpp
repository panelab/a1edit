#include "proxymanager.h"
#include "exporter.h"
#include <memory>
#include <functional>
#include <QTimer>
#include <QPointer>
#include "ffmpeg.h"

#include "compositor.h"
#include "mediainfo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QRegularExpression>

ProxyManager::ProxyManager(QObject *parent)
    : QObject(parent)
{
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    ff::lowerPriority(&m_process);
    connect(&m_process, &QProcess::finished, this, &ProxyManager::finished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit message(tr("Couldn't start ffmpeg to build proxies."));
            for (const QString &path : std::as_const(m_queue))
                m_proxyFiles.remove(path);
            if (!m_current.isEmpty())
                m_proxyFiles.remove(m_current);
            m_queue.clear();
            m_current.clear();
            ++m_revision;
            emit changed();
        }
    });
    connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
        // ffmpeg -progress prints key=value lines; out_time_us is where it is.
        const QString output = QString::fromUtf8(m_process.readAllStandardOutput());
        static const QRegularExpression time("out_time_us=(\\d+)");
        auto it = time.globalMatch(output);
        qint64 us = -1;
        while (it.hasNext())
            us = it.next().captured(1).toLongLong();
        if (us >= 0 && m_durationUs > 0) {
            m_progress = qBound(0.0, double(us) / m_durationUs, 1.0);
            emit progressChanged();
        }
    });
}

ProxyManager::~ProxyManager()
{
    // At quit: nothing to report to, so a short wait for the kill only.
    m_process.disconnect(this);
    m_queue.clear();
    if (busy()) {
        m_process.kill();
        m_process.waitForFinished(300);
    }
    if (!m_partial.isEmpty())
        QFile::remove(m_partial);
}

QString ProxyManager::status(const QString &path) const
{
    if (path == m_current)
        return QStringLiteral("encoding");
    if (m_queue.contains(path))
        return QStringLiteral("queued");
    return cachedProxyFile(path).isEmpty() ? QStringLiteral("none") : QStringLiteral("ready");
}

QString ProxyManager::proxyFile(const QString &path) const
{
    return cachedProxyFile(path);
}

QString ProxyManager::cachedProxyFile(const QString &path) const
{
    // Clear the whole cache only when the media cache directory itself moves;
    // single-clip proxy state changes invalidate only their affected key.
    const QString cacheDir = Compositor::cacheDirectoryPath();
    if (m_cachedCacheDir != cacheDir) {
        m_proxyFiles.clear();
        m_cachedCacheDir = cacheDir;
    }
    if (const auto it = m_proxyFiles.constFind(path); it != m_proxyFiles.constEnd())
        return *it;
    const QString file = Compositor::proxyPathFor(path);
    const QString found = QFileInfo::exists(file) ? file : QString();
    m_proxyFiles.insert(path, found);
    return found;
}

void ProxyManager::create(const QStringList &paths)
{
    for (const QString &path : paths) {
        const MediaInfo info = MediaInfo::probe(path);
        if (!info.valid || !info.hasVideo || info.isStill || status(path) != "none")
            continue;
        m_queue.append(path);
        m_proxyFiles.remove(path);
    }
    ++m_revision;
    emit changed();
    if (!busy())
        next();
}

void ProxyManager::cancelAll()
{
    for (const QString &path : std::as_const(m_queue))
        m_proxyFiles.remove(path);
    m_queue.clear();
    // Killed without waiting (as Ingest::cancelAll): finished() sees the
    // crash exit, removes the partial file once ffmpeg has let go of it and,
    // with the queue empty, ends the run.
    if (busy()) {
        m_cancelling = true;
        m_process.kill();
        return;
    }
    if (!m_partial.isEmpty())
        QFile::remove(m_partial);
    if (!m_current.isEmpty())
        m_proxyFiles.remove(m_current);
    m_current.clear();
    m_partial.clear();
    ++m_revision;
    emit changed();
}

bool ProxyManager::remove(const QString &path)
{
    const bool removed = QFile::remove(Compositor::proxyPathFor(path));
    m_proxyFiles.remove(path);
    ++m_revision;
    emit changed();
    return removed;
}

void ProxyManager::next()
{
    if (m_queue.isEmpty()) {
        if (!m_current.isEmpty())
            m_proxyFiles.remove(m_current);
        m_current.clear();
        ++m_revision;
        emit changed();
        return;
    }
    if (!m_current.isEmpty())
        m_proxyFiles.remove(m_current);
    m_current = m_queue.takeFirst();
    m_proxyFiles.remove(m_current);
    m_progress = 0;
    m_durationUs = MediaInfo::probe(m_current).durationUs;
    const QString target = Compositor::proxyPathFor(m_current);
    QDir().mkpath(QFileInfo(target).absolutePath());
    m_partial = target + ".partial.mp4";
    // The GPU decodes and encodes where it can: 4K H.265 10-bit phone clips
    // through libx264 took hours on a 2-4 core laptop. A job that fails
    // that way is made again in software (finished()).
    const bool hardware = !m_softwareNext;
    m_softwareNext = false;
    const QStringList gpuEncoder = hardware && m_codec != "prores" ? Exporter::gpuH264Arguments(23, 12) : QStringList();
    const QStringList decode = hardware ? ff::hwaccelArguments() : QStringList();
    m_usedHardware = !gpuEncoder.isEmpty() || !decode.isEmpty();
    QStringList picture = decode + QStringList{"-i", m_current, "-map", "0:v:0", "-map", "0:a?", "-vf", QString("scale=-2:%1").arg(m_height)};
    if (m_watermark) {
        // The mark is a PNG made here (no font setup needed in ffmpeg),
        // laid in the bottom-right corner of every frame.
        const QString mark = QDir(Compositor::cacheDirectoryPath()).filePath(QString("proxy-watermark-%1.png").arg(m_height));
        QDir().mkpath(QFileInfo(mark).absolutePath());
        if (QFileInfo::exists(mark) || watermarkImage(m_height).save(mark))
            picture = decode + QStringList{"-i", m_current, "-i", mark, "-filter_complex",
                       QString("[0:v:0]scale=-2:%1[v];[v][1:v]overlay=W-w-%2:H-h-%2[p]").arg(m_height).arg(m_height / 30),
                       "-map", "[p]", "-map", "0:a?"};
    }
    const QStringList h264 = gpuEncoder.isEmpty()
                                 ? QStringList{"-c:v", "libx264", "-preset", "veryfast", "-crf", "23", "-g", "12", "-pix_fmt", "yuv420p"}
                                 : gpuEncoder;
    m_process.start("ffmpeg", QStringList{"-hide_banner", "-loglevel", "error", "-y", "-progress", "pipe:1", "-nostats"}
                              + picture
                              + (m_codec == "prores"
                                     ? ff::proresArguments("proxy", "yuv422p10le") + QStringList{"-c:a", "pcm_s16le", "-f", "mov", m_partial}
                                     : h264
                                           // Half the cores: with all of them at normal priority a
                                           // proxy job starved playback on a 2-4 core laptop.
                                           + ff::backgroundThreads()
                                           + QStringList{"-c:a", "aac", "-b:a", "128k",
                                                         "-movflags", "+faststart", m_partial}));
    ++m_revision;
    emit changed();
}

bool ProxyManager::attach(const QString &path, const QString &proxyFile)
{
    const MediaInfo proxy = MediaInfo::probe(proxyFile);
    if (!proxy.valid || !proxy.hasVideo) {
        emit message(tr("%1 isn't a video file that can stand in as a proxy.").arg(QFileInfo(proxyFile).fileName()));
        return false;
    }
    const MediaInfo original = MediaInfo::probe(path);
    if (original.valid && std::abs(original.durationUs - proxy.durationUs) > 1'000'000)
        emit message(tr("%1 and its proxy differ in length; edits may not line up.").arg(original.name));
    const QString target = Compositor::proxyPathFor(path);
    QDir().mkpath(QFileInfo(target).absolutePath());
    QFile::remove(target);
    // A link keeps the proxy where it is; a copy where links aren't possible.
    // On Windows QFile::link makes a .lnk shortcut, which ffmpeg can't open:
    // always a copy there.
#if defined(Q_OS_WIN)
    const bool linked = false;
#else
    const bool linked = QFile::link(proxyFile, target);
#endif
    if (!linked && !QFile::copy(proxyFile, target)) {
        m_proxyFiles.remove(path);
        emit message(tr("Couldn't attach %1.").arg(QFileInfo(proxyFile).fileName()));
        return false;
    }
    m_proxyFiles.remove(path);
    ++m_revision;
    emit changed();
    emit message(tr("Attached %1 as the proxy for %2.").arg(QFileInfo(proxyFile).fileName(), QFileInfo(path).fileName()));
    return true;
}

void ProxyManager::finished(int code, QProcess::ExitStatus status)
{
    const QString finishedPath = m_current;
    const QString target = Compositor::proxyPathFor(finishedPath);
    if (code == 0 && status == QProcess::NormalExit && !finishedPath.isEmpty()) {
        // A monitor may still have the old proxy open (Windows won't remove
        // an open file): decoders are told it changed, so they let go on
        // their next frame, and the swap is tried again for a while rather
        // than leaving the new proxy as .partial for good.
        Compositor::fileChanged(target);
        auto swap = [](const QString &partial, const QString &target) {
            QFile::remove(target);
            QFile file(partial);
            if (file.rename(target))
                return true;
            // Windows refuses to rename a file another process holds open
            // without delete sharing (a virus scanner reading the new
            // proxy); a copy only needs it readable.
            const QString why = file.errorString();
            if (QFile::copy(partial, target)) {
                QFile::remove(partial); // best effort: left over, it's only a stray .partial
                return true;
            }
            qInfo().noquote() << "Couldn't move" << partial << "into place:" << why;
            return false;
        };
        if (swap(m_partial, target)) {
            Compositor::fileChanged(target);
            m_proxyFiles.remove(finishedPath);
        } else {
            QPointer<ProxyManager> self(this);
            auto retry = std::make_shared<std::function<void(int)>>();
            // The timers hold it; the function itself only a weak reference.
            *retry = [self, weak = std::weak_ptr<std::function<void(int)>>(retry), swap, partial = m_partial, target, path = finishedPath, name = QFileInfo(finishedPath).fileName()](int left) {
                if (!self)
                    return;
                if (swap(partial, target)) {
                    Compositor::fileChanged(target);
                    self->m_proxyFiles.remove(path);
                    ++self->m_revision;
                    emit self->changed();
                } else if (left <= 0) {
                    emit self->message(tr("Couldn't move the proxy for %1 into the cache.").arg(name));
                } else {
                    Compositor::fileChanged(target);
                    if (auto again = weak.lock())
                        QTimer::singleShot(1000, self, [again, left] { (*again)(left - 1); });
                }
            };
            QTimer::singleShot(1000, this, [retry] { (*retry)(30); });
        }
    } else if (!finishedPath.isEmpty() && m_usedHardware && !m_cancelling) {
        // The GPU refused (a codec it doesn't decode, no encoder session
        // left, a driver fault) or ffmpeg crashed in its driver: the same
        // file again, all in software. A crash used to end the job
        // silently, without a proxy or a word.
        qInfo().noquote() << "Proxy for" << QFileInfo(finishedPath).fileName() << "failed on the GPU; making it in software:"
                          << QString::fromUtf8(m_process.readAllStandardError()).trimmed().right(200);
        QFile::remove(m_partial);
        m_queue.prepend(finishedPath);
        m_softwareNext = true;
    } else if (!finishedPath.isEmpty()) {
        QFile::remove(m_partial);
        if (!m_cancelling) {
            // A crash (status CrashExit, e.g. 0xC0000005 on Windows) used to
            // end the job without a word; its code says what went wrong.
            QString why = QString::fromUtf8(m_process.readAllStandardError()).trimmed().right(200);
            if (status == QProcess::CrashExit || why.isEmpty())
                why = (why + QStringLiteral(" (ffmpeg exit 0x%1%2)").arg(uint(code), 0, 16).arg(status == QProcess::CrashExit ? ", crashed" : "")).trimmed();
            emit message(tr("Proxy for %1 failed: %2").arg(QFileInfo(finishedPath).fileName(), why));
        }
    }
    if (!finishedPath.isEmpty())
        m_proxyFiles.remove(finishedPath);
    m_partial.clear();
    m_cancelling = false;
    next();
}

QImage ProxyManager::watermarkImage(int height)
{
    const int h = qMax(24, height / 9);
    QFont font;
    font.setBold(true);
    font.setPixelSize(h * 6 / 10);
    font.setLetterSpacing(QFont::PercentageSpacing, 110);
    const int w = QFontMetrics(font).horizontalAdvance(QStringLiteral("PROXY")) + h;
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 140));
    painter.drawRoundedRect(QRectF(image.rect()), h / 6.0, h / 6.0);
    painter.setFont(font);
    painter.setPen(QColor(255, 255, 255, 220));
    painter.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("PROXY"));
    return image;
}
