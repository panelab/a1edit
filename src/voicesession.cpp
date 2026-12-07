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
#include <QJsonDocument>
#include <QSaveFile>
#include <QThreadPool>
#include <algorithm>
#include <cmath>
#include <memory>

VoiceSession::VoiceSession(Timeline *voice, Timeline *sequence, MediaPool *pool, QObject *parent)
    : QObject(parent), m_voice(voice), m_sequence(sequence), m_pool(pool)
{
    // Saved a moment after the last edit, not on every step of a drag.
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(400);
    connect(&m_saveSoon, &QTimer::timeout, this, &VoiceSession::save);
    connect(voice, &Timeline::stateChanged, this, [this] {
        if (!m_loading && !m_file.isEmpty())
            m_saveSoon.start();
    });
}

VoiceSession::~VoiceSession()
{
    if (m_saveSoon.isActive())
        save();
}

void VoiceSession::open(const QString &file)
{
    if (file == m_file)
        return;
    if (m_saveSoon.isActive()) {
        m_saveSoon.stop();
        save();
    }
    TimelineState state;
    bool loaded = false;
    QFile in(file);
    if (in.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(in.readAll());
        QString error;
        if (doc.isObject()) {
            state = TimelineState::fromJson(doc.object(), &error);
            loaded = error.isEmpty();
        }
    }
    if (!loaded) {
        state = TimelineState::makeDefault(0, 3);
    }
    state.fpsNum = Fps;
    state.fpsDen = 1;
    state.settings.audioRate = Rate;
    m_loading = true;
    m_voice->reset(state);
    m_loading = false;
    m_file = file;
    emit fileChanged();
}

void VoiceSession::save()
{
    if (m_file.isEmpty() || !m_voice)
        return;
    const QByteArray json = QJsonDocument(m_voice->state().toJson()).toJson(QJsonDocument::Compact);
    const QString path = m_file;
    // A few kilobytes; written off the GUI thread all the same.
    QThreadPool::globalInstance()->start([json, path] {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(json);
            out.commit();
        }
    });
}

bool VoiceSession::collect(const QVariantList &ids, QVector<Part> &parts, qint64 &length, qint64 &first, int &track,
                           int &channels) const
{
    const TimelineState &state = m_voice->state();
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
        first = std::min(first, c->start);
        track = std::min(track, c->track);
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
    if (m_busy || !m_voice)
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
        m_pool->addLater(path, 0, [this, ids, path, first, track](bool ok) {
            if (!ok || !m_voice)
                return;
            // Still there (an edit during the render can have removed some).
            QVariantList present;
            for (const QVariant &id : ids)
                if (m_voice->state().find(id.toInt()))
                    present.append(id);
            m_voice->beginGesture();
            m_voice->clearSelection();
            for (const QVariant &id : present)
                m_voice->select(id.toInt(), true);
            m_voice->deleteSelection(false);
            m_voice->placeMedia(path, first, track, false);
            m_voice->endGesture();
        });
    });
}

bool VoiceSession::sendToSequence(const QVariantList &ids, const QString &folder, int track, qint64 frame)
{
    return renderLater(ids, folder, tr("Voice"), [this, track, frame](const QString &path, qint64, int) {
        m_pool->addLater(path, 0, [this, path, track, frame](bool ok) {
            if (ok && m_sequence)
                m_sequence->placeMedia(path, frame, track, false);
        });
    });
}
