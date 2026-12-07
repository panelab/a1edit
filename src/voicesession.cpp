#include "voicesession.h"

#include "audiodecoder.h"
#include "mediapool.h"
#include "timeline.h"
#include "voiceover.h"

#include <QAudioFormat>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <memory>

VoiceSession::VoiceSession(Timeline *timeline, MediaPool *pool, QObject *parent)
    : QObject(parent), m_timeline(timeline), m_pool(pool)
{
}

int VoiceSession::bin()
{
    const QString name = tr("Voice");
    for (const QVariant &b : m_pool->bins()) {
        const QVariantMap m = b.toMap();
        if (m.value("parent").toInt() == 0 && m.value("name").toString() == name)
            return m.value("id").toInt();
    }
    return qMax(0, m_pool->newBin(name, 0));
}

bool VoiceSession::collect(const QVariantList &ids, QVector<Part> &parts, qint64 &length, qint64 &first, int &track,
                           int &channels) const
{
    const TimelineState &state = m_timeline->state();
    const double samplesPerFrame = double(Rate) * state.fpsDen / state.fpsNum;
    QVector<const Clip *> clips;
    for (const QVariant &id : ids)
        if (const Clip *c = state.find(id.toInt()); c && !c->video && !c->path.isEmpty())
            clips.append(c);
    if (clips.isEmpty())
        return false;
    first = clips.front()->start;
    track = clips.front()->track;
    qint64 end = 0;
    for (const Clip *c : clips) {
        if (c->start < first) {
            first = c->start;
            track = c->track; // the earliest clip's track
        }
        end = std::max(end, c->start + c->duration);
    }
    channels = 1;
    for (const Clip *c : clips) {
        Part part;
        part.path = c->path;
        part.start = qRound64((c->start - first) * samplesPerFrame);
        part.length = qRound64(c->duration * samplesPerFrame);
        part.in = qRound64(c->in * samplesPerFrame);
        part.gain = std::pow(10.0, c->param("volume", "level", c->in, 0) / 20.0); // the Volume effect's level, dB
        const MediaInfo *info = m_pool ? m_pool->info(c->path) : nullptr;
        part.sourceChannels = info && info->channels > 0 ? info->channels : 2;
        if (part.sourceChannels > 1)
            channels = 2;
        parts.append(part);
    }
    length = qRound64((end - first) * samplesPerFrame);
    return length > 0;
}

bool VoiceSession::render(const QVector<Part> &parts, qint64 length, int channels, const QString &path, QString *error)
{
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (error)
            *error = out.errorString();
        return false;
    }
    QAudioFormat format;
    format.setSampleRate(Rate);
    format.setChannelCount(channels);
    format.setSampleFormat(QAudioFormat::Float);
    const qint64 bytes = length * channels * qint64(sizeof(float));
    out.write(VoiceOver::wavHeader(format, bytes));
    // Parts in start order: the open decoders are only those under the block.
    QVector<int> order(parts.size());
    for (int i = 0; i < order.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return parts[a].start < parts[b].start; });
    std::vector<std::unique_ptr<AudioDecoder>> open(parts.size());
    constexpr int Block = 8192;
    std::vector<float> mix, read(size_t(Block) * 2);
    qsizetype next = 0; // the first part in `order` not yet opened
    QVector<int> live;
    for (qint64 at = 0; at < length; at += Block) {
        const int n = int(std::min<qint64>(Block, length - at));
        mix.assign(size_t(n) * channels, 0.0f);
        while (next < order.size() && parts[order[next]].start < at + n)
            live.append(order[next++]);
        for (int k = 0; k < live.size();) {
            const int i = live[k];
            const Part &p = parts[i];
            const qint64 from = std::max(at, p.start), to = std::min(at + n, p.start + p.length);
            if (from >= p.start + p.length) {
                open[size_t(i)].reset(); // done: its file closes
                live.removeAt(k);
                continue;
            }
            if (to > from) {
                // Mono read as its one channel (the stereo fold would put it
                // 3 dB down each side); stereo as its two; more folded to two.
                const bool mono = p.sourceChannels == 1;
                if (!open[size_t(i)])
                    open[size_t(i)] = std::make_unique<AudioDecoder>(p.path, Rate, mono ? 1 : 2, p.sourceChannels <= 2);
                AudioDecoder &d = *open[size_t(i)];
                const int count = int(to - from);
                d.read(p.in + (from - p.start), count, read.data());
                float *dst = mix.data() + (from - at) * channels;
                const float g = float(p.gain);
                if (mono)
                    for (int s = 0; s < count; ++s)
                        for (int c = 0; c < channels; ++c)
                            dst[s * channels + c] += read[size_t(s)] * g;
                else if (channels == 1)
                    for (int s = 0; s < count; ++s)
                        dst[s] += 0.5f * (read[size_t(s) * 2] + read[size_t(s) * 2 + 1]) * g;
                else
                    for (int s = 0; s < count * 2; ++s)
                        dst[s] += read[size_t(s)] * g;
            }
            ++k;
        }
        out.write(reinterpret_cast<const char *>(mix.data()), qint64(mix.size() * sizeof(float)));
    }
    if (out.error() != QFileDevice::NoError) {
        if (error)
            *error = out.errorString();
        out.close();
        QFile::remove(path);
        return false;
    }
    return true;
}

bool VoiceSession::renderLater(const QVariantList &ids, const QString &folder, const QString &name,
                               std::function<void(const QString &, qint64, int)> done)
{
    if (m_busy || !m_timeline)
        return false;
    QVector<Part> parts;
    qint64 length = 0, first = 0;
    int track = 0, channels = 1;
    if (!collect(ids, parts, length, first, track, channels))
        return false;
    if (!QDir().mkpath(folder)) {
        emit message(tr("Couldn't create %1.").arg(folder));
        return false;
    }
    const QString path = VoiceOver::takePath(folder, name);
    // Reserved now, so a second render or a take doesn't pick the same name.
    QFile(path).open(QIODevice::WriteOnly);
    m_busy = true;
    emit busyChanged();
    QPointer<VoiceSession> self(this);
    QThreadPool::globalInstance()->start([=] {
        QString error;
        const bool ok = render(parts, length, channels, path, &error);
        QMetaObject::invokeMethod(qApp, [=] {
            if (!self)
                return;
            self->m_busy = false;
            emit self->busyChanged();
            if (!ok) {
                QFile::remove(path);
                emit self->message(tr("Couldn't write %1 (%2).").arg(path, error));
                return;
            }
            done(path, first, track);
        });
    });
    return true;
}

bool VoiceSession::mergeClips(const QVariantList &ids, const QString &folder)
{
    if (ids.size() < 2)
        return false;
    return renderLater(ids, folder, tr("Merged"), [this, ids](const QString &path, qint64 first, int track) {
        m_pool->addLater(path, bin(), [this, ids, path, first, track](bool ok) {
            if (!ok || !m_timeline)
                return;
            // Still there (an edit during the render can have removed some).
            QVariantList present;
            for (const QVariant &id : ids)
                if (m_timeline->state().find(id.toInt()))
                    present.append(id);
            m_timeline->beginGesture();
            m_timeline->clearSelection();
            for (const QVariant &id : present)
                m_timeline->select(id.toInt(), true);
            m_timeline->deleteSelection(false);
            m_timeline->placeMedia(path, first, track, false);
            m_timeline->endGesture();
        });
    });
}
