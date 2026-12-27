#include "audiopreview.h"

#include "compositor.h"
#include "previewcache.h"

#include <QByteArrayView>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QHash>
#include <QSet>
#include <cstring>
#include <limits>
#include <vector>

AudioPreviews *AudioPreviews::instance()
{
    static AudioPreviews previews;
    return &previews;
}

namespace {

void collectNested(const SequenceSet &scene, int id, QSet<int> *into)
{
    if (into->contains(id))
        return;
    into->insert(id);
    if (const TimelineState *state = scene.find(id))
        for (const Clip &clip : state->clips)
            if (clip.kind == "sequence")
                collectNested(scene, clip.sequenceId, into);
}

}

struct AudioPreviews::SignatureBase {
    struct AudioClip {
        const Clip *clip = nullptr;
        qint64 from = 0, to = 0;
        bool hasJson = false;
        QJsonObject json;
    };
    bool ready = false;
    QJsonValue masterAuto, submixes;
    QJsonArray tracks;
    QVector<AudioClip> audioClips;      // non-video clips with precomputed spans, in clip order
    QHash<int, QByteArray> nested;      // sequence id -> its compact JSON
    QHash<QString, qint64> modified;    // media path -> mtime
};

QByteArray AudioPreviews::signature(const SequenceSet &scene, qint64 from, qint64 to)
{
    SignatureBase base;
    return signature(base, scene, from, to);
}

QByteArray AudioPreviews::signature(SignatureBase &base, const SequenceSet &scene, qint64 from, qint64 to)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state)
        return {};
    if (!base.ready) {
        base.ready = true;
        // Serialize only the audio mix state (masterAuto, non-video tracks
        // without UI-only fields, and submixes) instead of state->toJson().
        const QJsonObject mix = state->audioMixJson();
        base.masterAuto = mix.value("masterAuto");
        base.tracks = mix.value("tracks").toArray();
        base.submixes = mix.value("submixes");
        base.audioClips.reserve(state->clips.size());
        for (const Clip &clip : state->clips) {
            if (clip.video)
                continue;
            const ClipSpan span = clipSpan(*state, clip);
            base.audioClips.append({&clip, span.from, span.to, false, {}});
        }
    }
    QJsonArray parts;
    parts.append(QJsonArray{state->fpsNum, state->fpsDen, state->sampleRate(), double(from), double(to), state->masterVolume,
                            base.masterAuto, state->masterAutomation});
    parts.append(base.tracks);
    parts.append(base.submixes);
    // The audio clips heard in the stretch, transitions included.
    QSet<int> nested;
    for (SignatureBase::AudioClip &entry : base.audioClips) {
        if (entry.to <= from || entry.from >= to)
            continue;
        const Clip &clip = *entry.clip;
        if (!entry.hasJson) {
            QJsonArray effects;
            for (const Effect &effect : clip.effects) {
                QJsonObject params;
                for (auto it = effect.params.begin(); it != effect.params.end(); ++it) {
                    QJsonArray keys;
                    for (const Keyframe &key : it.value().keys)
                        keys.append(QJsonArray{key.time, key.value, key.interpolation});
                    params.insert(it.key(), QJsonArray{it.value().value, keys});
                }
                effects.append(QJsonObject{{"type", effect.type}, {"enabled", effect.enabled}, {"params", params}});
            }
            auto mtime = base.modified.find(clip.path);
            if (mtime == base.modified.end())
                mtime = base.modified.insert(clip.path, QFileInfo(clip.path).lastModified().toMSecsSinceEpoch());
            entry.json = QJsonObject{{"kind", clip.kind}, {"path", clip.path}, {"sequence", clip.sequenceId},
                                     {"track", clip.track}, {"start", double(clip.start)}, {"duration", double(clip.duration)},
                                     {"in", double(clip.in)}, {"speed", clip.speed}, {"reverse", clip.reverse},
                                     {"maintainPitch", clip.maintainPitch}, {"stretchQuality", clip.stretchQuality}, {"stretchMode", clip.stretchMode}, {"channels", clip.channels}, {"enabled", clip.enabled},
                                     {"effects", effects}, {"transIn", double(clip.transIn)}, {"transOut", double(clip.transOut)},
                                     {"transInType", clip.transInType}, {"transOutType", clip.transOutType},
                                     {"modified", mtime.value()}};
            entry.hasJson = true;
        }
        parts.append(entry.json);
        if (clip.kind == "sequence")
            collectNested(scene, clip.sequenceId, &nested);
    }
    QList<int> ids(nested.begin(), nested.end());
    std::sort(ids.begin(), ids.end());
    const QByteArray baseJson = QJsonDocument(parts).toJson(QJsonDocument::Compact);
    if (ids.isEmpty())
        return QCryptographicHash::hash(baseJson, QCryptographicHash::Sha1).toHex();
    QCryptographicHash hash(QCryptographicHash::Sha1);
    // Strip trailing ']' from compact JSON array to splice cached nested JSON byte-for-byte.
    hash.addData(QByteArrayView(baseJson).first(baseJson.size() - 1));
    for (const int id : ids)
        if (const TimelineState *inner = scene.find(id)) {
            auto json = base.nested.constFind(id);
            if (json == base.nested.constEnd())
                json = base.nested.insert(id, PreviewCache::nestedSequenceJson(id, *inner));
            hash.addData(",");
            hash.addData(*json);
        }
    hash.addData("]");
    return hash.result().toHex();
}

AudioPreviews::Mapped::~Mapped()
{
    delete file; // unmaps
}

void AudioPreviews::loadIndex(const QString &folder)
{
    if (folder == m_folder)
        return;
    m_folder = folder;
    m_all.clear();
    QFile file(folder + "/audio.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = value.toObject();
        Segment s;
        s.from = qint64(o.value("from").toDouble());
        s.to = qint64(o.value("to").toDouble());
        s.first = qint64(o.value("first").toDouble());
        s.count = qint64(o.value("count").toDouble());
        s.tracks = o.value("tracks").toInt();
        s.signature = o.value("signature").toString().toLatin1();
        s.path = folder + "/" + QFileInfo(o.value("file").toString()).fileName();
        if (QFileInfo::exists(s.path))
            m_all.append(s);
    }
}

void AudioPreviews::saveIndex() const
{
    if (m_folder.isEmpty())
        return;
    QJsonArray list;
    for (const Segment &s : m_all)
        list.append(QJsonObject{{"from", double(s.from)}, {"to", double(s.to)}, {"first", double(s.first)},
                                {"count", double(s.count)}, {"tracks", s.tracks},
                                {"signature", QString::fromLatin1(s.signature)}, {"file", QFileInfo(s.path).fileName()}});
    QDir().mkpath(m_folder);
    QSaveFile file(m_folder + "/audio.json");
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void AudioPreviews::setFolder(const QString &folder)
{
    QMutexLocker lock(&m_mutex);
    m_base = folder;
}

void AudioPreviews::setScene(const SequenceSet &scene)
{
    {
        QMutexLocker lock(&m_mutex);
        loadIndex(m_base.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_base);
        m_scene = scene;
        ++m_sceneToken;
        ++m_generation;
    }
    revalidate();
}

void AudioPreviews::setSceneForToken(const SequenceSet &scene, quint64 expectedToken)
{
    {
        QMutexLocker lock(&m_mutex);
        if (m_sceneToken != expectedToken)
            return;
        loadIndex(m_base.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_base);
        m_scene = scene;
        ++m_generation;
    }
    revalidate();
}

quint64 AudioPreviews::invalidate()
{
    QMutexLocker lock(&m_mutex);
    m_validRoot = -1; // read() finds nothing until revalidate() sets it again
    ++m_generation;
    return ++m_sceneToken;
}

quint64 AudioPreviews::generation() const
{
    QMutexLocker lock(&m_mutex);
    return m_generation;
}

// Not under m_mutex: signing every stretch takes a while, and read() on
// the audio thread waits on the lock.
void AudioPreviews::revalidate()
{
    QVector<Segment> all;
    SequenceSet scene;
    quint64 generation;
    {
        QMutexLocker lock(&m_mutex);
        all = m_all;
        scene = m_scene;
        generation = m_generation;
    }
    SignatureBase base;
    QVector<Segment> valid;
    for (const Segment &segment : std::as_const(all))
        if (signature(base, scene, segment.from, segment.to) == segment.signature)
            valid.append(segment);
    QMutexLocker lock(&m_mutex);
    if (generation != m_generation)
        return; // a newer change re-signs after us
    // Keep the mappings of stretches that stay valid.
    for (Segment &segment : valid)
        for (const Segment &old : std::as_const(m_valid))
            if (old.path == segment.path && old.signature == segment.signature) {
                segment.mapped = old.mapped;
                break;
            }
    m_valid = valid;
    m_validRoot = scene.root;
}

int AudioPreviews::validCount() const
{
    QMutexLocker lock(&m_mutex);
    return int(m_valid.size());
}

bool AudioPreviews::render(const SequenceSet &scene, qint64 from, qint64 to, const QString &folder,
                           const std::function<bool(double)> &progress)
{
    const TimelineState *state = scene.find(scene.root);
    if (!state || to <= from)
        return false;
    const QByteArray key = signature(scene, from, to);
    const QString path = folder + "/" + QString::fromLatin1(key.left(24)) + ".f32";
    const qint64 first = state->framesToSamples(from), count = state->framesToSamples(to) - first;
    {
        QMutexLocker lock(&m_mutex);
        loadIndex(folder);
        for (const Segment &s : std::as_const(m_all))
            if (s.path == path && s.signature == key && QFileInfo::exists(path))
                return true; // already rendered
    }
    // The file: the sound, then one block of meter readings per kPeakBlock.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    Compositor compositor;
    std::vector<float> chunk(size_t(kPeakBlock) * 2);
    std::vector<QVector<float>> rows;
    int tracks = 0;
    for (qint64 done = 0; done < count; done += kPeakBlock) {
        const int frames = int(std::min<qint64>(kPeakBlock, count - done));
        QVector<float> peaks;
        compositor.mixAudio(scene, first + done, frames, chunk.data(), &peaks);
        file.write(reinterpret_cast<const char *>(chunk.data()), qint64(frames) * 2 * qint64(sizeof(float)));
        tracks = std::max(tracks, int(peaks.size()));
        rows.push_back(peaks);
        if (rows.size() % 32 == 1 && !progress(double(done) / count)) {
            file.cancelWriting();
            return false;
        }
    }
    std::vector<float> table(rows.size() * size_t(tracks), 0.0f);
    for (size_t i = 0; i < rows.size(); ++i)
        for (int t = 0; t < rows[i].size(); ++t)
            table[i * size_t(tracks) + size_t(t)] = rows[i][t];
    file.write(reinterpret_cast<const char *>(table.data()), qint64(table.size() * sizeof(float)));
    if (!file.commit())
        return false;
    {
        QMutexLocker lock(&m_mutex);
        loadIndex(folder);
        m_all.removeIf([&](const Segment &s) { return s.path == path; });
        m_all.append({from, to, first, count, tracks, key, path, {}});
        saveIndex();
        ++m_generation;
    }
    revalidate();
    return true;
}

bool AudioPreviews::read(int root, qint64 sample, int frames, float *out, QVector<float> *trackPeaks) const
{
    QMutexLocker lock(&m_mutex);
    if (root != m_validRoot)
        return false;
    for (Segment &s : m_valid) {
        if (sample < s.first || sample + frames > s.first + s.count)
            continue;
        if (!s.mapped) {
            auto mapped = std::make_shared<Mapped>();
            mapped->file = new QFile(s.path);
            if (mapped->file->open(QIODevice::ReadOnly)) {
                mapped->size = mapped->file->size();
                mapped->data = mapped->file->map(0, mapped->size);
                mapped->file->close(); // the mapping outlives the handle
            }
            s.mapped = mapped;
        }
        const Mapped &m = *s.mapped;
        const qint64 offset = sample - s.first;
        const qint64 bytes = qint64(frames) * 2 * qint64(sizeof(float));
        const qint64 at = offset * 2 * qint64(sizeof(float));
        if (!m.data || at + bytes > m.size)
            return false;
        std::memcpy(out, m.data + at, size_t(bytes));
        if (trackPeaks) {
            // The loudest reading of the blocks this read spans.
            trackPeaks->fill(0.0f, s.tracks);
            const qint64 table = s.count * 2 * qint64(sizeof(float));
            for (qint64 block = offset / kPeakBlock; block <= (offset + frames - 1) / kPeakBlock; ++block) {
                const qint64 rowAt = table + block * s.tracks * qint64(sizeof(float));
                if (s.tracks == 0 || rowAt + s.tracks * qint64(sizeof(float)) > m.size)
                    break;
                const auto *row = reinterpret_cast<const float *>(m.data + rowAt);
                for (int t = 0; t < s.tracks; ++t)
                    (*trackPeaks)[t] = std::max((*trackPeaks)[t], row[t]);
            }
        }
        return true;
    }
    return false;
}

void AudioPreviews::remove(qint64 from, qint64 to)
{
    QStringList doomed;
    {
        QMutexLocker lock(&m_mutex);
        loadIndex(m_base.isEmpty() ? Compositor::cacheDirectoryPath() + "/previews" : m_base);
        m_all.removeIf([&](const Segment &s) {
            const bool overlaps = s.from < to && s.to > from;
            if (overlaps)
                doomed.append(s.path);
            return overlaps;
        });
        // Their mappings go before the files (Windows can't delete a mapped file).
        m_valid.removeIf([&](const Segment &s) { return doomed.contains(s.path); });
        saveIndex();
        ++m_generation;
    }
    // Deleted outside the lock, so the audio thread doesn't wait on the disk.
    for (const QString &path : std::as_const(doomed))
        QFile::remove(path);
    revalidate();
}

void AudioPreviews::removeAll()
{
    remove(std::numeric_limits<qint64>::min(), std::numeric_limits<qint64>::max());
}
