#include "player.h"
#include "audiosinkthread.h"
#include <QPointer>
#include <QThreadPool>
#include <set>
#include <climits>

#include <limits>
#include "audiofeed.h"
#include "effects.h"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QDir>

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QMediaDevices>
#include <cmath>
#include <cstring>
#include <future>
#include <vector>

namespace {
// The system's audio outputs, listed once on a worker as the first player
// is made: the first list is a ~65 ms Core Audio query (measured on a
// MacBook), which the first Play or scrub paid on the GUI thread. Later
// lists come from Qt's cache.
std::shared_future<void> &audioDevicesListed()
{
    static std::shared_future<void> listed = [] {
        std::shared_future<void> f = std::async(std::launch::async, [] { QMediaDevices::audioOutputs(); }).share();
        // Finished before the application goes: a process quitting within
        // the query (a test that fails at once, a quit right at launch)
        // tore Qt Multimedia down under it and crashed in audioDevices().
        qAddPostRoutine([] { audioDevicesListed().wait(); });
        return f;
    }();
    return listed;
}
}

Player::Player(QObject *parent)
    : QObject(parent), m_state(TimelineState::makeDefault())
{
    m_scene.sequences.insert(0, m_state);
    m_renderScene = m_scene;
    m_renderOptions.paused = true; // opens paused
    audioDevicesListed();
    // The clock wakes for the next frame (and for the meters, at about 60
    // Hz), not every 4 ms: 250 wakeups a second kept the GUI thread busy
    // even when nothing new was due (tick()).
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setSingleShot(true);
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, &Player::tick);
    // A moment after the last scrub the sound stops. A Qt Multimedia sink is
    // suspended rather than stopped: opening a stream (a PipeWire context and
    // stream, on the GUI thread) at every drag start and tearing it down
    // (malloc_trim, about 19 ms) half a second after each one cost the drags
    // their first frames. It is let go after half a minute without a scrub.
    m_scrubIdle.setSingleShot(true);
    m_scrubIdle.setInterval(500);
    connect(&m_scrubIdle, &QTimer::timeout, this, [this] {
        if (m_playing)
            return;
        if (m_sink && !m_native && m_sink->state() == QAudio::ActiveState) {
            if (m_feed)
                m_feed->stop();
            m_sink->suspend();
            m_audioLive = false;
            m_scrubRelease.start();
        } else {
            stopAudio();
        }
    });
    m_scrubRelease.setSingleShot(true);
    m_scrubRelease.setInterval(30000);
    connect(&m_scrubRelease, &QTimer::timeout, this, [this] {
        if (!m_playing)
            stopAudio();
    });
    m_draftIdle.setSingleShot(true);
    m_draftIdle.setInterval(250);
    connect(&m_draftIdle, &QTimer::timeout, this, [this] {
        {
            std::lock_guard lock(m_mutex);
            m_draft = false;
            ++m_generation;
            m_ahead.clear();
            m_behind.clear();
        }
        requestRender();
    });
    connect(this, &Player::frameReady, this, &Player::countShown);
    m_prerollPool.setMaxThreadCount(2);
    m_thread = std::thread([this] { renderLoop(); });
}

void Player::resetStats()
{
    m_measuredFps = 0;
    m_droppedFrames = 0;
    m_lastShown = -1;
    m_shownInWindow = 0;
    m_statsWindow.start();
    emit statsChanged();
}

void Player::countShown()
{
    if (!m_playing)
        return;
    qint64 shown;
    {
        std::lock_guard lock(m_mutex);
        shown = m_frame.frame;
    }
    // At normal speed every frame should arrive; a jump means the ones in
    // between were skipped.
    if (m_lastShown >= 0 && std::abs(m_rate) <= 1.0) {
        const qint64 step = std::abs(shown - m_lastShown);
        if (step > 1)
            m_droppedFrames += int(qMin<qint64>(step - 1, 1000));
    }
    m_lastShown = shown;
    ++m_shownInWindow;
    if (!m_statsWindow.isValid())
        m_statsWindow.start();
    const qint64 ms = m_statsWindow.elapsed();
    if (ms >= 500) {
        m_measuredFps = m_shownInWindow * 1000.0 / ms;
        m_shownInWindow = 0;
        m_statsWindow.restart();
        emit statsChanged();
    }
}

QVariantMap Player::perfStats() const
{
    std::lock_guard lock(m_mutex);
    QVariantMap map;
    map["renderAvgMs"] = m_renderCount ? m_renderMsSum / m_renderCount : 0.0;
    map["renderMaxMs"] = m_renderMsMax;
    map["renderCount"] = m_renderCount;
    map["seekAvgMs"] = m_seekCount ? m_seekMsSum / m_seekCount : 0.0;
    map["seekMaxMs"] = m_seekMsMax;
    map["seekCount"] = m_seekCount;
    map["divisor"] = m_resolution > 0 ? m_resolution : m_autoDivisor;
    map["auto"] = m_resolution == 0;
    return map;
}

void Player::resetPerf()
{
    std::lock_guard lock(m_mutex);
    m_renderMsSum = m_renderMsMax = 0;
    m_renderCount = 0;
    m_seekMsSum = m_seekMsMax = 0;
    m_seekCount = 0;
}

Player::~Player()
{
    m_timer.stop();
    if (m_sink)
        m_sink->stop();
    m_native.reset();
    {
        std::lock_guard lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    m_thread.join();
    m_prerollPool.clear();
    m_preroll->setGeneration(0); // jobs still running drop what they make
    m_prerollPool.clear();
    m_prerollPool.waitForDone(300);
    delete m_sink;
    delete m_feed;
}

void Player::setState(const TimelineState &state)
{
    SequenceSet scene;
    scene.root = 0;
    scene.sequences.insert(0, state);
    setScene(scene);
}

namespace {
// Everything about a sequence that shapes its picture apart from its clips.
bool samePictureSetup(const TimelineState &a, const TimelineState &b)
{
    return a.width == b.width && a.height == b.height && a.fpsNum == b.fpsNum && a.fpsDen == b.fpsDen && a.settings == b.settings
           && a.tracks == b.tracks && a.style == b.style && a.colorGroups == b.colorGroups && a.masterEffects == b.masterEffects
           && a.showCaptions == b.showCaptions && (a.captions.isSharedWith(b.captions) || a.captions == b.captions)
           && a.captionStyles == b.captionStyles && a.captionTracks == b.captionTracks
           && a.activeCaptionTrack == b.activeCaptionTrack && a.startTimecode == b.startTimecode
           && a.dropFrame == b.dropFrame && a.multicam == b.multicam;
}

// Non-picture fields on a sequence (markers, in/out, work area, audio mix):
// when clips are shared and one of these changed, the edit didn't touch the
// picture. When nothing in the state changed at all (an explicit touch() or
// syncSequence() refresh after flushFrames / fileChanged / edit mode), we
// treat the picture as potentially changed so the monitor redraws.
bool nonPictureChanged(const TimelineState &a, const TimelineState &b)
{
    return !(a.markers.isSharedWith(b.markers) || a.markers == b.markers)
           || a.inPoint != b.inPoint || a.outPoint != b.outPoint
           || a.workIn != b.workIn || a.workOut != b.workOut
           || a.masterVolume != b.masterVolume || a.masterAuto != b.masterAuto
           || a.masterAutomation != b.masterAutomation || a.masterSafe != b.masterSafe
           || !(a.submixes.isSharedWith(b.submixes) || a.submixes == b.submixes)
           || !(a.textStyles.isSharedWith(b.textStyles) || a.textStyles == b.textStyles)
           || a.nextId != b.nextId || a.nextLink != b.nextLink || a.formatSet != b.formatSet;
}

// The frames of the root sequence whose picture an edit can have changed,
// [*from, *to); false when it may be anywhere (another sequence, a track,
// the format, captions...). An audio-only edit changes none: *from == *to.
bool changedPicture(const SequenceSet &before, const SequenceSet &after, qint64 *from, qint64 *to)
{
    if (before.root != after.root || before.sequences.size() != after.sequences.size())
        return false;
    for (auto it = after.sequences.cbegin(); it != after.sequences.cend(); ++it) {
        const auto was = before.sequences.constFind(it.key());
        if (was == before.sequences.cend())
            return false;
        if (it.key() == after.root)
            continue;
        // Other sequences (nests): their picture anywhere they're used.
        if (!(was->clips.isSharedWith(it->clips) || was->clips == it->clips) || !samePictureSetup(*was, *it))
            return false;
    }
    const TimelineState &a = before.sequences.value(before.root), &b = after.sequences.value(after.root);
    if (!samePictureSetup(a, b))
        return false;
    *from = std::numeric_limits<qint64>::max();
    *to = std::numeric_limits<qint64>::min();
    if (a.clips.isSharedWith(b.clips)) {
        if (!nonPictureChanged(a, b))
            return false;
        *from = *to = 0;
        return true;
    }
    auto span = [&](const Clip &c) {
        *from = std::min(*from, c.start - c.transIn);
        *to = std::max(*to, c.end() + c.transOut);
    };
    QHash<int, const Clip *> old;
    for (const Clip &c : a.clips)
        if (c.video)
            old.insert(c.id, &c);
    for (const Clip &c : b.clips) {
        if (!c.video)
            continue;
        const Clip *was = old.take(c.id);
        if (!was || !(*was == c)) {
            span(c);
            if (was)
                span(*was);
        }
    }
    for (const Clip *gone : std::as_const(old))
        span(*gone);
    if (*from > *to) {
        *from = *to = 0;
        return true;
    }
    // Effects that look at other times (echo, time warps on an adjustment
    // layer above) reach a little beyond the clips that changed.
    const qint64 margin = qint64(std::ceil(b.fps() * 5));
    *from -= margin;
    *to += margin;
    return true;
}
}

void Player::setScene(const SequenceSet &scene)
{
    const TimelineState *root = scene.find(scene.root);
    if (!root)
        return;
    const qint64 oldDuration = m_duration;
    const bool meterWidth = Compositor::mixChannels(root->settings) != Compositor::mixChannels(m_state.settings);
    const bool format = root->fpsNum != m_state.fpsNum || root->fpsDen != m_state.fpsDen
                        || root->width != m_state.width || root->height != m_state.height;
    // The sound restarts only when its clock changes; any other edit while
    // playing goes to the running mix (AudioFeed::update).
    const bool audioClock = root->sampleRate() != m_state.sampleRate() || root->fpsNum != m_state.fpsNum
                            || root->fpsDen != m_state.fpsDen;
    m_scene = scene;
    // Compute the bound once, outside the render lock. Marker and track
    // edits that share the clip array keep the same duration.
    if (!m_state.clips.isSharedWith(root->clips))
        m_duration = root->duration();
    m_state = *root;
    {
        std::lock_guard lock(m_mutex);
        const SequenceSet previous = m_renderScene;
        const bool wasCompare = m_renderCompare;
        m_renderWidth = root->width;
        m_renderHeight = root->height;
        m_renderScene = scene;
        if (m_fxMute) {
            // Only sequences the edit touched are muted again: the others
            // reuse their muted copy from last time (every clip's every
            // effect was rewritten, a deep copy of the project, per edit).
            for (auto it = m_renderScene.sequences.begin(); it != m_renderScene.sequences.end(); ++it) {
                const auto input = m_muteInput.constFind(it.key());
                const auto output = m_muteOutput.constFind(it.key());
                if (input != m_muteInput.constEnd() && output != m_muteOutput.constEnd() && input->clips.isSharedWith(it->clips)
                    && input->colorGroups.isSharedWith(it->colorGroups) && input->style == it->style) {
                    TimelineState muted = *it;
                    muted.clips = output->clips;
                    muted.colorGroups.clear();
                    muted.style.effects.clear();
                    *it = muted;
                    continue;
                }
                m_muteInput.insert(it.key(), *it);
                TimelineState &state = *it;
                for (Clip &clip : state.clips)
                    for (Effect &effect : clip.effects)
                        if (const EffectDef *def = effects::find(effect.type); def && def->video && !def->intrinsic)
                            effect.enabled = false;
                // Color Mode's Custom Groups and Sequence Style are effects too.
                state.colorGroups.clear();
                state.style.effects.clear();
                m_muteOutput.insert(it.key(), state);
            }
        } else {
            m_muteInput.clear();
            m_muteOutput.clear();
        }
        if (m_soloClip > 0)
            soloScene(m_renderScene, m_soloClip);
        m_renderCompare = m_compare;
        m_beforeScene = m_compare ? beforeScene(m_renderScene, m_compareEffect) : SequenceSet();
        m_renderCompareFrame = m_compare ? m_compareEffect.value("frame", -1).toLongLong() : -1;
        // Read-ahead frames the edit can't have changed stay (an audio edit
        // while playing dropped every prefetched picture and stalled it):
        // renders under way are dropped (new generation), kept frames are
        // stamped with it.
        const quint64 previousGeneration = m_generation;
        ++m_generation;
        qint64 from = 0, to = 0;
        if (!m_compare && !wasCompare && changedPicture(previous, m_renderScene, &from, &to)) {
            for (auto it = m_ahead.begin(); it != m_ahead.end();) {
                if ((it->first >= from && it->first < to) || it->second.generation != previousGeneration) {
                    it = m_ahead.erase(it);
                } else {
                    it->second.generation = m_generation;
                    ++it;
                }
            }
            for (auto it = m_behind.begin(); it != m_behind.end();) {
                if ((it->first >= from && it->first < to) || it->second.generation != previousGeneration) {
                    it = m_behind.erase(it);
                } else {
                    it->second.generation = m_generation;
                    ++it;
                }
            }
            if (m_frame.generation == previousGeneration && !(m_frame.frame >= from && m_frame.frame < to))
                m_frame.generation = m_generation;
        } else {
            m_ahead.clear();
            m_behind.clear();
            m_split = {};
            m_splitFor.clear();
            m_splitBefore.reset();
        }
        bool hasClips = false;
        for (auto it = scene.sequences.cbegin(); it != scene.sequences.cend(); ++it) {
            if (!it->clips.isEmpty()) {
                hasClips = true;
                break;
            }
        }
        if (!hasClips)
            m_releaseDecoders = true;
    }
    if (format || oldDuration != m_duration)
        emit durationChanged();
    if (meterWidth) {
        m_trackLevelsStale = true;
        emit levelsChanged(); // the Audio Meters show six bars or two
    }
    // Running on (or Program Monitor allowPastEnd, #67), the playhead stays where
    // it is instead of being pulled back to the end of the last clip.
    if (!m_runOn && !m_allowPastEnd && m_position > m_duration)
        seek(m_duration);
    if (m_playing && m_feed && m_audioLive) {
        armLoop();
        if (audioClock)
            m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
        else
            m_feed->update(audioScene());
    }
    requestRender();
}

void Player::setRenderOptions(const RenderOptions &options)
{
    // Unchanged options keep the read-ahead and the picture: preferences
    // apply on every change of theirs, most of which aren't these.
    if (options == m_options)
        return;
    m_options = options;
    {
        std::lock_guard lock(m_mutex);
        m_renderOptions = options;
        m_renderOptions.paused = !m_playing;
        m_optionsDirty = true;
        ++m_generation;
        m_ahead.clear();
        m_behind.clear();
    }
    emit optionsChanged();
    requestRender();
}

void Player::releaseMedia()
{
    pause();
    stopAudio();
    if (m_feed)
        m_feed->releaseMedia();
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
        m_behind.clear();
        m_frame = {};
        m_split = {};
        m_splitFor.clear();
        m_splitBefore.reset();
        m_muteInput.clear();
        m_muteOutput.clear();
        m_beforeScene = {};
        m_jumpTo = -1;
        m_releaseDecoders = true;
        m_preroll->setGeneration(m_generation);
    }
    m_wake.notify_all();
}

int Player::behindCacheSize() const
{
    std::lock_guard lock(m_mutex);
    return int(m_behind.size());
}

void Player::setUseProxies(bool on)
{
    if (on == m_options.useProxies)
        return;
    RenderOptions options = m_options;
    options.useProxies = on;
    setRenderOptions(options);
}

// Built once per meter tick, not once per header that reads it (each
// track's meter read the whole list on every tick).
QVariantList Player::trackLevels() const
{
    if (m_trackLevelsStale) {
        m_trackLevelList.clear();
        m_trackLevelList.reserve(m_trackLevels.size());
        for (const float level : m_trackLevels)
            m_trackLevelList.append(level);
        m_trackLevelsStale = false;
    }
    return m_trackLevelList;
}

double Player::trackLevel(int index) const
{
    return index >= 0 && index < m_trackLevels.size() ? m_trackLevels[index] : 0.0;
}

bool Player::saveFrameLater(const QString &path)
{
    // Render, flatten and PNG-encode on a worker; frameSaved(ok, path).
    QPointer<Player> self(this);
    QThreadPool::globalInstance()->start([self, path, options = m_options, scene = m_scene,
                                          frame = qMin(m_position, qMax<qint64>(0, m_duration - 1)),
                                          size = QSize(m_state.width, m_state.height)] {
        QDir().mkpath(QFileInfo(path).absolutePath());
        Compositor compositor(options);
        const bool ok = Compositor::flatten(compositor.layers(scene, frame, 1.0), size).save(path);
        QMetaObject::invokeMethod(qApp, [self, ok, path] {
            if (self)
                emit self->frameSaved(ok, path);
        }, Qt::QueuedConnection);
    });
    return true;
}

bool Player::saveFrame(const QString &path)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    Compositor compositor(m_options);
    const FrameLayers layers = compositor.layers(m_scene, qMin(m_position, qMax<qint64>(0, m_duration - 1)), 1.0);
    return Compositor::flatten(layers, QSize(m_state.width, m_state.height)).save(path);
}

bool Player::copyFrameToClipboard()
{
    QClipboard *clip = QGuiApplication::clipboard();
    if (!clip)
        return false;
    Compositor compositor(m_options);
    const FrameLayers layers = compositor.layers(m_scene, qMin(m_position, qMax<qint64>(0, m_duration - 1)), 1.0);
    const QImage img = Compositor::flatten(layers, QSize(m_state.width, m_state.height));
    if (img.isNull())
        return false;
    clip->setImage(img);
    return true;
}

void Player::setPrefetch(int frames, double budgetGb)
{
    std::lock_guard lock(m_mutex);
    m_prefetchFrames = qBound(0, frames, 60);
    if (budgetGb > 0)
        m_prefetchBudget = budgetGb * 1024.0 * 1024.0 * 1024.0;
    // Frames already read ahead past a smaller limit go now.
    while (m_ahead.size() > size_t(prefetchLimitLocked()))
        m_ahead.erase(std::prev(m_ahead.end()));
}

int Player::prefetchLimitLocked() const
{
    // About two RGBA layers a frame, at the size being drawn.
    const double scale = qBound(0.05, m_wantScale, 1.0);
    // Comparing keeps a before picture with each: twice that.
    const double frameBytes = qMax(1.0, double(m_renderWidth) * m_renderHeight * scale * scale * (m_renderCompare ? 16.0 : 8.0));
    return qMin(m_prefetchFrames, qMax(m_prefetchFrames > 0 ? 2 : 0, int(m_prefetchBudget / frameBytes)));
}

void Player::setAudioOutput(const AudioOutputOptions &input)
{
    AudioOutputOptions options = input;
    options.bufferMs = qBound(20, options.bufferMs, 500);
    options.channels = qBound(1, options.channels, 32);
    if (options == m_audioOptions)
        return;
    m_audioOptions = options;
    const bool was = m_playing;
    pause();
    delete m_sink;
    m_sink = nullptr;
    m_native.reset();
    delete m_feed;
    m_feed = nullptr;
    if (was)
        play();
}

void Player::setViewSize(QSizeF pixels, bool zoomed)
{
    if (pixels.width() < 2 || pixels.height() < 2 || (pixels == m_viewSize && zoomed == m_zoomed))
        return;
    m_viewSize = pixels;
    m_zoomed = zoomed;
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
        m_behind.clear();
    }
    requestRender();
}

namespace {
// Premiere's steps: Full, 1/2, 1/4, 1/8 and 1/16.
int resolutionStep(int divisor)
{
    return divisor >= 16 ? 16 : divisor >= 8 ? 8 : divisor >= 4 ? 4 : divisor >= 2 ? 2 : 1;
}
// Auto goes no lower than this: past a quarter the picture is too soft to
// judge, and what's still slow then is decoding, which size doesn't change.
constexpr int kAutoLowest = 4;
}

void Player::refreshScale()
{
    {
        std::lock_guard lock(m_mutex);
        ++m_generation;
        m_ahead.clear();
        m_behind.clear();
    }
    emit resolutionChanged();
    requestRender();
}

void Player::setResolution(int divisor)
{
    divisor = divisor <= 0 ? 0 : resolutionStep(divisor);
    if (divisor == m_resolution)
        return;
    m_resolution = divisor;
    refreshScale();
}

void Player::setPausedResolution(int divisor)
{
    divisor = resolutionStep(divisor);
    if (divisor == m_pausedResolution)
        return;
    m_pausedResolution = divisor;
    refreshScale();
}

void Player::setHighQuality(bool on)
{
    if (on == m_highQuality)
        return;
    m_highQuality = on;
    refreshScale();
}

void Player::setLoop(bool loop)
{
    if (loop == m_loop)
        return;
    m_loop = loop;
    if (m_playing && m_feed && m_audioLive) {
        // Turned on or off mid-play: the sound picks the change up afresh.
        armLoop();
        m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
    }
    emit loopChanged();
}

FrameLayers Player::frame() const
{
    std::lock_guard lock(m_mutex);
    if (m_compare && m_frame.before) {
        // Built once per frame and split setting (every read built it again
        // while holding the lock the render thread needs).
        if (!(m_splitFor.isSharedWith(m_frame.layers) && m_splitBefore == m_frame.before && m_splitAt == m_compareSplit
              && m_splitVertical == m_compareVertical && m_splitSwap == m_compareSwap && m_split.frame == m_frame.frame)) {
            m_split = splitFrame(*m_frame.before, m_frame, m_compareSplit, m_compareVertical, m_compareSwap);
            m_splitFor = m_frame.layers;
            m_splitBefore = m_frame.before;
            m_splitAt = m_compareSplit;
            m_splitVertical = m_compareVertical;
            m_splitSwap = m_compareSwap;
        }
        FrameLayers out = m_split;
        out.generation = m_frame.generation;
        return out;
    }
    return m_frame;
}

FrameLayers Player::splitFrame(const FrameLayers &before, const FrameLayers &after, double at, bool vertical, bool swap)
{
    at = std::clamp(at, 0.0, 1.0);
    FrameLayers out;
    out.frame = after.frame;
    out.width = after.width;
    out.height = after.height;
    out.generation = after.generation;
    out.transparent = after.transparent && before.transparent;
    const auto half = [&](const FrameLayers &picture, const QMarginsF &crop) {
        Layer layer;
        layer.kind = Layer::Nested;
        auto nested = std::make_shared<FrameLayers>(picture);
        nested->before.reset();
        layer.nested = nested;
        layer.size = QSizeF(after.width, after.height);
        layer.center = QPointF(after.width / 2.0, after.height / 2.0);
        layer.crop = crop;
        return layer;
    };
    // The first side (left, or top) shows the before picture unless swapped.
    const FrameLayers &first = swap ? after : before;
    const FrameLayers &second = swap ? before : after;
    if (at > 0)
        out.layers.append(half(first, vertical ? QMarginsF(0, 0, 0, 1 - at) : QMarginsF(0, 0, 1 - at, 0)));
    if (at < 1)
        out.layers.append(half(second, vertical ? QMarginsF(0, at, 0, 0) : QMarginsF(at, 0, 0, 0)));
    return out;
}

SequenceSet Player::beforeScene(const SequenceSet &scene, const QVariantMap &effect)
{
    SequenceSet before = scene;
    if (effect.value("grade").toBool()) {
        for (TimelineState &state : before.sequences) {
            for (Clip &clip : state.clips)
                for (Effect &e : clip.effects)
                    if (effects::gradesColor(e.type) || e.type == QLatin1String("colorMask"))
                        e.enabled = false;
            state.colorGroups.clear();
            state.style.effects.clear();
        }
        return before;
    }
    if (const int only = effect.value("only").toInt(); only > 0) {
        if (auto it = before.sequences.find(before.root); it != before.sequences.end()) {
            TimelineState &state = *it;
            state.clips.removeIf([only](const Clip &c) { return c.id != only && c.video; });
            for (Clip &clip : state.clips)
                if (clip.id == only) {
                    clip.enabled = true;
                    if (state.validTrack(clip.track))
                        state.tracks[clip.track].hidden = false;
                }
        }
        return before;
    }
    const int clipId = effect.value("clip").toInt();
    if (clipId > 0) {
        if (auto it = before.sequences.find(before.root); it != before.sequences.end())
            if (Clip *clip = it->find(clipId)) {
                const int index = effect.value("index").toInt();
                if (index >= 0 && index < clip->effects.size())
                    clip->effects[index].enabled = false;
            }
        return before;
    }
    for (TimelineState &state : before.sequences)
        for (Clip &clip : state.clips)
            for (Effect &e : clip.effects)
                if (const EffectDef *def = effects::find(e.type); def && def->video && !def->intrinsic)
                    e.enabled = false;
    return before;
}

void Player::setCompare(bool on)
{
    if (on == m_compare)
        return;
    m_compare = on;
    setScene(SequenceSet(m_scene)); // renders the before picture too, or stops
    emit compareChanged();
}

void Player::setCompareSplit(double at)
{
    at = std::clamp(at, 0.0, 1.0);
    if (std::abs(at - m_compareSplit) < 1e-6)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_compareSplit = at;
    }
    // Both pictures are at hand: moving the line draws again, it doesn't
    // render.
    emit compareChanged();
}

void Player::setCompareEffect(const QVariantMap &effect)
{
    if (effect == m_compareEffect)
        return;
    m_compareEffect = effect;
    if (m_compare)
        setScene(SequenceSet(m_scene));
    emit compareChanged();
}

void Player::soloScene(SequenceSet &scene, int clipId)
{
    auto it = scene.sequences.find(scene.root);
    if (it == scene.sequences.end() || !it->find(clipId))
        return;
    TimelineState &state = *it;
    state.clips.removeIf([clipId](const Clip &c) { return c.video && c.id != clipId; });
}

void Player::setSoloClip(int id)
{
    id = std::max(0, id);
    if (id == m_soloClip)
        return;
    m_soloClip = id;
    setScene(SequenceSet(m_scene));
    emit soloClipChanged();
}

void Player::setCompareVertical(bool on)
{
    if (on == m_compareVertical)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_compareVertical = on;
    }
    emit compareChanged(); // both pictures are at hand: it only draws again
}

void Player::setCompareSwap(bool on)
{
    if (on == m_compareSwap)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_compareSwap = on;
    }
    emit compareChanged();
}

static std::atomic<int> g_previewLimit{0};

void Player::setPreviewLimit(int longestSide)
{
    g_previewLimit.store(qMax(0, longestSide), std::memory_order_relaxed);
}

int Player::previewLimit()
{
    return g_previewLimit.load(std::memory_order_relaxed);
}

double Player::previewScale() const
{
    const double fit = m_highQuality ? 1.0 : qMin(m_viewSize.width() / m_state.width, m_viewSize.height() / m_state.height);
    // Zoomed in, the frame renders as large as it shows (to 4x, 8192 px),
    // so a big photo or a title keeps its detail instead of the sequence-size
    // frame blown up. At fit it never goes past the sequence's own size.
    const double most = m_zoomed && !m_highQuality ? qBound(1.0, 8192.0 / qMax(1, qMax(m_state.width, m_state.height)), 4.0) : 1.0;
    double scale = qBound(0.05, fit, most);
    if (const int limit = previewLimit(); limit > 0 && !m_highQuality)
        scale = qMin(scale, double(limit) / qMax(1, qMax(m_state.width, m_state.height)));
    return scale / currentDivisor();
}

qint64 Player::lastFrame() const
{
    return qMax<qint64>(0, m_duration - 1);
}

void Player::requestRender(qint64 frame)
{
    {
        std::lock_guard lock(m_mutex);
        m_wantFrame = frame >= 0 ? frame : m_previewFrame >= 0 ? m_previewFrame : m_position;
        m_wantAt = std::chrono::steady_clock::now();
        m_wantScale = previewScale();
        m_wantPending = true;
        m_prefetch = m_playing && m_rate == 1;
        m_prefetchLimit = m_stopAt >= 0 ? m_stopAt : m_duration;
    }
    m_wake.notify_all();
}

void Player::renderLoop()
{
    Compositor compositor(m_renderOptions);
    compositor.setPreroll(m_preroll);
    // Where each root video clip first shows (its span's start, transitions
    // included), sorted, for the pre-roll; built once per generation.
    std::vector<std::pair<qint64, int>> starts;
    std::set<int> prerolled;
    quint64 startsGeneration = 0;
    // Compare view's pinned "before" frame: made once per (frame, scene
    // generation, scale) instead of a second full render per frame.
    struct Pinned {
        std::shared_ptr<FrameLayers> layers;
        qint64 frame = -1;
        quint64 generation = 0;
        double scale = 0;
    } pinned;
    // The last pass was a frame for playback at normal speed: the next
    // request is the clock moving on, not a seek.
    bool wasPlaying = false;
    std::unique_lock lock(m_mutex);
    auto nextPrefetch = [this] {
        qint64 next = m_frame.frame + 1;
        if (!m_ahead.empty())
            next = qMax(next, m_ahead.rbegin()->first + 1);
        return qMax(next, m_jumpTo);
    };
    auto wantsPrefetch = [&] {
        return m_prefetch && m_ahead.size() < size_t(prefetchLimitLocked()) && nextPrefetch() < m_prefetchLimit;
    };

    while (!m_quit) {
        m_wake.wait(lock, [&] { return m_quit || m_releaseDecoders || m_wantPending || wantsPrefetch(); });
        if (m_quit)
            break;
        if (m_releaseDecoders) {
            m_releaseDecoders = false;
            m_preroll->setGeneration(m_generation);
            startsGeneration = 0;
            starts.clear();
            prerolled.clear();
            pinned = {};
            lock.unlock();
            compositor.clearDecoders();
            m_openVideoDecoders.store(compositor.openVideoDecoders(), std::memory_order_relaxed);
            lock.lock();
            if (!m_wantPending && !wantsPrefetch())
                continue;
        }

        const bool requested = m_wantPending;
        const qint64 frame = requested ? m_wantFrame : nextPrefetch();
        const auto askedAt = m_wantAt;
        // A seek while paused: how long until its frame is handed over.
        const bool timedSeek = requested && !m_prefetch;
        const auto seekDone = [&] {
            if (!timedSeek)
                return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - askedAt).count();
            m_seekMsSum += ms;
            m_seekMsMax = std::max(m_seekMsMax, ms);
            ++m_seekCount;
        };
        const quint64 generation = m_generation;
        m_wantPending = false;

        if (requested) {
            // A backward seek or loop starts a new read-ahead window. Otherwise
            // the old window can stay full for seconds, blocking new frames
            // while the playhead catches up. Do this before cache hits too.
            if (frame < m_frame.frame) {
                m_ahead.clear();
                m_jumpTo = -1;
                wasPlaying = false;
                prerolled.clear();
            }
            // Frames behind the playhead leave the read-ahead, but the last
            // few are kept: scrubbing back over them shows them again rather
            // than rendering what was just made.
            while (!m_ahead.empty() && m_ahead.begin()->first < frame) {
                if (m_ahead.begin()->second.generation == generation)
                    m_behind.insert_or_assign(m_ahead.begin()->first, std::move(m_ahead.begin()->second));
                m_ahead.erase(m_ahead.begin());
            }
            if (m_frame.generation == generation && m_frame.frame != frame)
                m_behind.insert_or_assign(m_frame.frame, m_frame);
            while (m_behind.size() > 12) {
                // The one farthest from where the playhead is now.
                auto farthest = std::abs(m_behind.begin()->first - frame) > std::abs(std::prev(m_behind.end())->first - frame)
                                    ? m_behind.begin()
                                    : std::prev(m_behind.end());
                m_behind.erase(farthest);
            }
            auto ready = m_ahead.find(frame);
            if (ready != m_ahead.end() && ready->second.generation == generation) {
                m_frame = ready->second;
                m_ahead.erase(ready);
                seekDone();
                QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                continue;
            }
            if (auto kept = m_behind.find(frame); kept != m_behind.end() && kept->second.generation == generation
                && kept->second.scale == m_wantScale) {
                m_frame = kept->second;
                m_behind.erase(kept);
                seekDone();
                QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                continue;
            }
            // setScene() already preserved m_frame (and stamped its generation)
            // when an edit couldn't affect this frame (audio-only, markers,
            // off-playhead). Reuse it instead of re-rendering from scratch,
            // provided scale, options, draft state and compare mode all match.
            if (m_frame.frame == frame && m_frame.frame >= 0 && m_frame.generation == generation
                && m_frame.scale > 0 && m_frame.scale == m_wantScale && m_frame.width > 0 && m_frame.height > 0
                && !m_optionsDirty && m_draft == m_drawnDraft && !m_renderCompare && !m_frame.before) {
                seekDone();
                QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                continue;
            }
            // Playing, and the frame the clock reached isn't made. Making it
            // now, when frames cost more than they last, hands it over late,
            // by which time the clock wants one further on, which costs
            // more decoding to reach: each frame later than the one before
            // (4K HEVC on a Ryzen 3700U went from 3.7 to 0.6 fps in ten
            // seconds). Instead the newest frame made shows, and the
            // read-ahead jumps to where the clock will be once the next one
            // is done.
            const TimelineState *root = m_renderScene.find(m_renderScene.root);
            const double period = root && root->fps() > 0 ? 1000.0 / root->fps() : 0;
            const bool continuing = m_prefetch && wasPlaying && !m_optionsDirty && period > 0 && m_frame.generation == generation
                                    && m_frame.frame >= 0 && frame > m_frame.frame && frame - m_frame.frame <= qint64(4000 / period);
            if (!continuing) {
                m_jumpTo = -1;
            } else if (frame < m_jumpTo && !m_ahead.empty() && m_ahead.begin()->second.generation == generation) {
                // Wait only for an intentional jump, never a cache hole left
                // by a timeline edit. With prefetch off we must render here.
                continue;
            } else if (m_renderCost > period && prefetchLimitLocked() > 0) {
                auto newest = m_behind.lower_bound(frame + 1);
                while (newest != m_behind.begin()) {
                    --newest;
                    if (newest->first <= m_frame.frame)
                        break;
                    if (newest->second.generation == generation && newest->second.scale == m_wantScale) {
                        m_frame = newest->second;
                        m_behind.erase(newest);
                        QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
                        break;
                    }
                }
                // A second at most: past that the cost is decoding itself,
                // which no lead outruns.
                const qint64 lead = qBound<qint64>(1, qint64(std::ceil(m_renderCost * 1.25 / period)), qint64(std::ceil(1000 / period)));
                m_jumpTo = qMin(frame + lead, m_prefetchLimit - 1);
                wasPlaying = true;
                continue;
            }
        }

        const SequenceSet scene = m_renderScene;
        const bool playing = m_prefetch;
        wasPlaying = playing;
        const qint64 playLimit = m_prefetchLimit;
        const RenderOptions playOptions = m_renderOptions;
        const bool compare = m_renderCompare;
        const SequenceSet before = compare ? m_beforeScene : SequenceSet();
        const qint64 beforeFrame = compare ? m_renderCompareFrame : -1;
        const double scale = m_wantScale;
        if (m_optionsDirty || m_draft != m_drawnDraft) {
            RenderOptions options = m_renderOptions;
            if (m_draft) {
                options.motionBlurCap = 4;
                options.draft = true;
            }
            compositor.setOptions(options);
            m_optionsDirty = false;
            m_drawnDraft = m_draft;
        }
        lock.unlock();
        // Playing forward: ready the decoders of clips that start within the
        // next 1.5 s, on the pre-roll pool.
        if (playing) {
            if (startsGeneration != generation) {
                startsGeneration = generation;
                starts.clear();
                prerolled.clear();
                m_preroll->setGeneration(generation);
                if (const TimelineState *root = scene.find(scene.root)) {
                    for (const Clip &clip : root->clips)
                        if (clip.enabled && (clip.kind == "media" || clip.kind == "sequence") && root->validTrack(clip.track)
                            && root->tracks[clip.track].video && !root->tracks[clip.track].hidden)
                            starts.push_back({clipSpan(*root, clip).from, clip.id});
                    std::sort(starts.begin(), starts.end());
                }
            }
            if (const TimelineState *root = scene.find(scene.root); root && !starts.empty()) {
                const qint64 window = qint64(std::ceil(root->fps() * 1.5));
                const qint64 last = std::min(frame + window, playLimit - 1);
                for (auto it = std::upper_bound(starts.begin(), starts.end(), std::pair<qint64, int>(frame, INT_MAX));
                     it != starts.end() && it->first <= last; ++it) {
                    if (!prerolled.insert(it->second).second)
                        continue;
                    m_prerollPool.start([scene, clipId = it->second, from = it->first, scale,
                                         options = playOptions, inbox = m_preroll, generation] {
                        Compositor::preroll(scene, clipId, from, scale, options, *inbox, generation);
                    });
                }
            }
        } else if (startsGeneration != generation) {
            m_preroll->setGeneration(generation);
            startsGeneration = 0;
        }
        FrameLayers result;
        bool ok = true;
        const auto started = std::chrono::steady_clock::now();
        try {
            result = compositor.layers(scene, frame, scale);
            if (compare && beforeFrame >= 0) {
                if (!pinned.layers || pinned.frame != beforeFrame || pinned.generation != generation || pinned.scale != scale)
                    pinned = {std::make_shared<FrameLayers>(compositor.layers(before, beforeFrame, scale)), beforeFrame, generation, scale};
                result.before = pinned.layers;
            } else if (compare) {
                result.before = std::make_shared<FrameLayers>(compositor.layers(before, frame, scale));
            }
        } catch (...) {
            ok = false;
        }
        m_openVideoDecoders.store(compositor.openVideoDecoders(), std::memory_order_relaxed);
        const double renderMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        lock.lock();
        // Frames made while playing are what Auto resolution watches.
        if (m_prefetch)
            m_renderCost = m_renderCost > 0 ? m_renderCost * 0.8 + renderMs * 0.2 : renderMs;
        m_renderMsSum += renderMs;
        m_renderMsMax = std::max(m_renderMsMax, renderMs);
        ++m_renderCount;
        if (!ok || generation != m_generation)
            continue;
        result.generation = generation;
        result.scale = scale;
        if (requested) {
            m_frame = result;
            seekDone();
            QMetaObject::invokeMethod(this, &Player::frameReady, Qt::QueuedConnection);
        } else {
            m_ahead.emplace(frame, result);
        }
    }
}

qint64 Player::boundedPosition(qint64 frame) const
{
    // The Program Monitor and run-on recording allow an hour of empty tail.
    const qint64 tail = (m_runOn || m_allowPastEnd) ? qMax<qint64>(300, qRound64(m_state.fps() * 3600.0)) : 0;
    return qBound<qint64>(0, frame, m_duration + tail);
}

void Player::seek(qint64 frame)
{
    m_previewFrame = -1;
    frame = boundedPosition(frame);
    if (m_playing) {
        m_position = frame;
        startPlayback();
    } else if (frame != m_position) {
        m_position = frame;
    }
    emit positionChanged();
    requestRender();
}

void Player::step(int frames)
{
    pause();
    seek(m_position + frames);
}

void Player::setFxMute(bool on)
{
    if (on == m_fxMute)
        return;
    m_fxMute = on;
    setScene(SequenceSet(m_scene)); // the render copy again, muted or not
    requestRender();
    emit fxMuteChanged();
}

void Player::setMuted(bool on)
{
    if (on == m_muted)
        return;
    m_muted = on;
    if (m_feed)
        m_feed->setMuted(on);
    emit mutedChanged();
}

void Player::setMonitorVolume(double level)
{
    level = qBound(0.0, level, 1.0);
    // About 40 dB of travel: a slider at half is roughly -12 dB.
    AudioFeed::monitorGain.store(level <= 0 ? 0.0f : float(std::pow(level, 2.0)), std::memory_order_relaxed);
}

void Player::play()
{
    // Running on (a take recording) plays an empty sequence too: the Voice
    // tab's first line starts on nothing.
    if (m_duration <= 0 && !m_runOn)
        return;
    if (m_playing && m_rate == 1)
        return;
    m_stopAt = -1;
    if (m_position >= lastFrame() && !m_runOn) {
        if (!m_returnToStart)
            return;
        m_position = 0;
    }
    m_rate = 1;
    startPlayback();
}

void Player::playRange(qint64 from, qint64 to)
{
    if (to <= from || m_duration <= 0)
        return;
    m_position = qBound<qint64>(0, from, lastFrame());
    m_loopFrom = m_position;
    m_stopAt = qMin(to, m_duration);
    m_rate = 1;
    startPlayback();
}

void Player::auditionClip(int clipId, qint64 from, qint64 to, bool loop)
{
    if (m_playing)
        pause();
    m_auditionClip = clipId;
    m_auditionLoop = loop;
    playRange(from, to);
    if (!m_playing)
        m_auditionClip = 0;
}

SequenceSet Player::audioScene() const
{
    if (!m_auditionClip)
        return m_scene;
    // Every other audio clip of the sequence is left out of the mix.
    SequenceSet scene = m_scene;
    if (TimelineState *root = scene.sequences.contains(scene.root) ? &scene.sequences[scene.root] : nullptr)
        for (Clip &clip : root->clips)
            if (clip.id != m_auditionClip && root->validTrack(clip.track) && !root->tracks[clip.track].video)
                clip.enabled = false;
    return scene;
}

void Player::pause()
{
    m_auditionClip = 0;
    if (!m_playing)
        return;
    m_playing = false;
    m_prerolling = false;
    m_timer.stop();
    if (m_autoGaveUp && VideoDecoder::fastDecode()) {
        // The paused picture is the full one again, not a kept soft frame.
        VideoDecoder::setFastDecode(false);
        Compositor::flushFrames();
    }
    // The device stream is suspended, as after a scrub, and let go after
    // half a minute without playing or scrubbing: a stop tears the stream
    // down on the GUI thread a moment later (CoreAudio, 47 ms after every
    // pause), and the next play opened it again.
    if (m_sink && !m_native && (m_sink->state() == QAudio::ActiveState || m_sink->state() == QAudio::IdleState)) {
        if (m_feed)
            m_feed->stop();
        m_sink->suspend();
        m_audioLive = false;
        m_scrubRelease.start();
    } else {
        stopAudio();
    }
    {
        std::lock_guard lock(m_mutex);
        m_prefetch = false;
        // Paused: the decoders seek in software (VideoDecoder::setPreferSoftware).
        m_renderOptions.paused = true;
        m_optionsDirty = true;
    }
    m_levels[0] = m_levels[1] = 0;
    m_rmsPower[0] = m_rmsPower[1] = 0;
    std::fill(std::begin(m_channelLevels), std::end(m_channelLevels), 0.0f);
    for (auto &meter : m_ballistics)
        meter.reset();
    m_trackLevels.fill(0.0f);
    m_trackLevelsStale = true;
    emit levelsChanged();
    emit playingChanged();
    // The still frame comes back at the paused resolution.
    if (m_pausedResolution != playingDivisor()) {
        {
            std::lock_guard lock(m_mutex);
            ++m_generation;
            m_ahead.clear();
            m_behind.clear();
        }
        requestRender();
    }
}

void Player::togglePlay()
{
    if (m_playing)
        pause();
    else
        play();
}

void Player::shuttle(int direction)
{
    if (direction == 0) {
        pause();
        return;
    }
    if (m_duration <= 0)
        return;
    if (!m_playing || (direction > 0) != (m_rate > 0))
        m_rate = direction > 0 ? 1 : -1;
    else
        m_rate = qBound(-8.0, m_rate * 2, 8.0);
    m_stopAt = -1;
    if (m_rate > 0 && m_position >= lastFrame())
        m_position = 0;
    startPlayback();
}

void Player::playAtSpeed(double speed)
{
    if (m_duration <= 0 || !std::isfinite(speed))
        return;
    speed = qBound(0.1, speed, 4.0);
    m_stopAt = -1;
    if (m_position >= lastFrame())
        m_position = 0;
    m_rate = speed;
    startPlayback();
}

void Player::shuttleSlow(int direction)
{
    if (direction == 0) {
        pause();
        return;
    }
    if (m_duration <= 0)
        return;
    const double sign = direction > 0 ? 1 : -1;
    const double speed = std::abs(m_rate);
    // A quarter, then a half; another press keeps half speed.
    if (!m_playing || (m_rate > 0) != (sign > 0) || speed >= 1)
        m_rate = 0.25 * sign;
    else
        m_rate = qMin(0.5, speed * 2) * sign;
    m_stopAt = -1;
    if (m_rate > 0 && m_position >= lastFrame())
        m_position = 0;
    startPlayback();
}

void Player::startPlayback()
{
    const bool was = m_playing;
    m_playing = true;
    m_playFrom = m_position;
    // A seek or restart isn't a run of dropped frames. Don't let it
    // trigger a spurious Auto resolution step.
    m_lastShown = -1;
    // A trim preview overrides the requested frame until explicitly cleared.
    // Play can arrive before the trim's release event.
    m_previewFrame = -1;
    // A scrub just before Play: the frames played are exact ones.
    m_draftIdle.stop();
    const bool scaleChanged = !was && m_pausedResolution != playingDivisor();
    {
        std::lock_guard lock(m_mutex);
        if (scaleChanged || m_draft || m_drawnDraft) {
            ++m_generation;
            m_ahead.clear();
            m_behind.clear();
        }
        m_draft = false;
        m_jumpTo = -1;
        m_renderOptions.paused = false; // playing: the hardware decoders take over
        m_optionsDirty = true;
    }
    if (was && m_audioLive && m_sink && !m_native) {
        // A seek, shuttle step or loop while playing: the device stream
        // stays open (closing and reopening it stalled the GUI thread on
        // every step); the feed plays silence until tick() restarts it.
        m_feed->stop();
        m_audioLive = false;
    } else if (m_sink && !m_native && m_sink->state() == QAudio::SuspendedState) {
        // The stream a pause or a scrub suspended: startAudio() resumes it
        // (stopping it here tore it down on the GUI thread, 47 ms).
        if (m_feed)
            m_feed->stop();
        m_audioLive = false;
    } else {
        stopAudio();
    }
    // The clock and the sound start once the first frame is there (see
    // tick()): started at once, a slow first frame (a seek far from a
    // keyframe) would cost a burst of dropped frames instead of a pause.
    m_prerolling = true;
    m_prerollClock.start();
    m_clock.start();
    m_timer.start();
    if (!was) {
        resetStats();
        m_dropsSeen = 0;
        m_quickFor = 0;
        m_stepCost = 0;
        m_autoGaveUp = false;
        m_adaptClock.invalidate();
    }
    requestRender();
    if (!was)
        emit playingChanged();
    else
        emit playingChanged(); // rate may have changed
}

void Player::tick()
{
    advance();
    if (!m_playing || m_timer.isActive())
        return;
    // Prerolling: the first frame is checked for every few ms. Then the
    // next wakeup is just after the frame the clock reaches next, and at
    // most 16 ms away so the meters keep moving.
    int ms = 4;
    const double perSecond = m_state.fps() * m_rate;
    if (!m_prerolling && std::abs(perSecond) > 0) {
        const double x = m_tickElapsed * perSecond;
        const double toNext = perSecond > 0 ? (std::floor(x) + 1 - x) / perSecond : (x - std::floor(x)) / -perSecond;
        ms = qBound(1, int(std::ceil(toNext * 1000.0 + 0.5)), 16);
    }
    m_timer.start(ms);
}

void Player::advance()
{
    if (m_prerolling) {
        bool ready;
        {
            std::lock_guard lock(m_mutex);
            ready = m_frame.frame == m_position && m_frame.generation == m_generation;
        }
        // Not forever: a frame that never comes (an offline file still
        // trying) mustn't keep the sound from playing.
        if (!ready && m_prerollClock.elapsed() < 1000)
            return;
        m_prerolling = false;
        // Shuttling plays sound too, at its speed, as Premiere does.
        startAudio();
        m_clock.start();
        emit clockStarted();
    }
    double elapsed = m_clock.nsecsElapsed() / 1e9;
    if (m_native && m_audioLive) {
        if (m_audioOptions.deviceClock && m_native->processedUSecs() > 0)
            elapsed = m_native->processedUSecs() / 1e6 - m_native->queuedSeconds();
        else
            elapsed -= m_latency;
        elapsed -= m_audioOffset;
    } else if (m_sink && m_audioLive) {
        // The sound card's clock: what it has played, less what still
        // waits in its buffer. Otherwise the system timer, less the latency.
        qint64 processed = 0;
        qsizetype queuedBytes = 0;
        if (m_audioOptions.deviceClock)
            m_sink->clock(&processed, &queuedBytes);
        if (m_audioOptions.deviceClock && processed > m_sinkUsBase) {
            const QAudioFormat format = m_sink->format();
            const double queued = double(queuedBytes) / qMax(1, format.bytesForDuration(1'000'000));
            elapsed = (processed - m_sinkUsBase) / 1e6 - queued;
        } else {
            elapsed -= m_latency;
        }
        // Playback > Audio Offset moves the picture against the sound.
        elapsed -= m_audioOffset;
    }
    elapsed = qMax(0.0, elapsed);
    m_tickElapsed = elapsed;
    qint64 frame = m_playFrom + qint64(std::floor(elapsed * m_state.fps() * m_rate));

    // Running on (a recording) never reaches an end by itself.
    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_runOn && m_rate > 0 ? std::numeric_limits<qint64>::max() : m_duration;
    bool finished = false;
    const qint64 loopFrom = m_stopAt >= 0 ? qMin(m_loopFrom, m_stopAt) : 0;
    if (frame >= end && looping() && m_audioLive && m_rate == 1 && end > loopFrom) {
        // The sound wraps by itself (AudioFeed::setLoop); the picture
        // follows it round instead of restarting, so there's no gap.
        frame = loopFrom + (frame - end) % (end - loopFrom);
        if (frame < m_position)
            m_lastShown = -1;
    } else if (frame >= end) {
        if (looping() && m_rate > 0 && end > 0) {
            m_position = loopFrom;
            startPlayback();
            emit positionChanged();
            return;
        }
        frame = qMax<qint64>(0, end - 1);
        finished = true;
    } else if (frame < 0) {
        frame = 0;
        finished = true;
    }
    if (frame != m_position) {
        m_position = frame;
        emit positionChanged();
        if (m_backgroundVideo || QGuiApplication::applicationState() == Qt::ApplicationActive)
            requestRender();
    }

    // Meters move at about 60 Hz; the clock may wake more often so frames
    // land on time, but redrawing every meter that often costs the GUI.
    if (m_feed && (!m_levelsClock.isValid() || m_levelsClock.elapsed() >= 16)) {
        const double seconds = m_levelsClock.isValid() ? std::min<qint64>(m_levelsClock.elapsed(), 250) / 1000.0 : 0.016;
        m_levelsClock.restart();
        AudioFeed::Meters &meters = m_meters;
        m_feed->takeMeters(&meters);
        const double *meanSquares = meters.meanSquares;
        const double rmsK = std::exp(-seconds / 0.3);
        for (int channel = 0; channel < 2; ++channel) {
            m_levels[channel] = m_ballistics[channel].feed(meters.peak[channel], meanSquares[channel], seconds);
            m_rmsPower[channel] = m_rmsPower[channel] * rmsK + meanSquares[channel] * (1 - rmsK);
        }
        const double *sums = meters.correlationSums;
        if (sums[1] + sums[2] > 1e-9) {
            const double k = std::exp(-seconds / 0.3);
            m_correlation = m_correlation * k + AudioFeed::correlation(sums) * (1 - k);
        } else {
            m_correlation *= 0.9; // silence drifts back to the middle
        }
        m_loudnessReadings[0] = m_feed->momentaryLufs();
        m_loudnessReadings[1] = m_feed->shortTermLufs();
        m_loudnessReadings[2] = m_feed->truePeakDb();
        m_blockClock += seconds;
        if (m_playing && m_blockClock >= 0.1) {
            m_blockClock = 0;
            const double m = m_loudnessReadings[0];
            if (m > -70) {
                const int bin = std::min<int>(int(m_gatedBlocks.size()) - 1, int((m + 70) * 10));
                ++m_gatedBlocks[bin];
                m_gatedPower[bin] += std::pow(10.0, (m + 0.691) / 10);
            }
        }
        // A 5.1 Mix's six channels fall back as the track meters do.
        const float *mixPeaks = meters.mixPeaks;
        for (int c = 0; c < 8; ++c)
            m_channelLevels[c] = std::max(mixPeaks[c], m_channelLevels[c] * 0.92f);
        const QVector<float> &peaks = meters.trackPeaks;
        if (m_trackLevels.size() != peaks.size())
            m_trackLevels = QVector<float>(peaks.size(), 0.0f);
        for (int i = 0; i < peaks.size(); ++i)
            m_trackLevels[i] = qMax(peaks[i], m_trackLevels[i] * 0.92f);
        m_trackLevelsStale = true;
        emit levelsChanged();
    }
    adaptResolution();
    if (finished)
        pause();
}

void Player::reportDisplayCost(double ms)
{
    if (m_playing)
        m_displayCost = m_displayCost > 0 ? m_displayCost * 0.8 + ms * 0.2 : ms;
}

void Player::adaptResolution()
{
    if (m_resolution != 0 || std::abs(m_rate) != 1.0 || m_state.fps() <= 0)
        return;
    // A look every half second; after a change, a whole second, so the
    // costs have been measured at the new size.
    if (!m_adaptClock.isValid()) {
        m_adaptClock.start();
        m_dropsSeen = m_droppedFrames;
        return;
    }
    if (m_adaptClock.elapsed() < (m_stepCost > 0 ? 1000 : 500))
        return;
    m_adaptClock.restart();
    double render;
    {
        std::lock_guard lock(m_mutex);
        render = m_renderCost;
    }
    // Making and drawing a frame overlap (the player reads ahead on its
    // thread while the monitor draws the last one), so the slower of the
    // two sets the pace.
    const double cost = qMax(render, m_displayCost);
    const double period = 1000.0 / m_state.fps();
    const int drops = m_droppedFrames - m_dropsSeen;
    m_dropsSeen = m_droppedFrames;
    if (cost <= 0)
        return;
    int next = m_autoDivisor;
    if (m_stepCost > 0) {
        // The first look after stepping down for being slow: a smaller
        // picture that costs about as much means size isn't what's slow
        // (decoding is), so the step is undone and Auto stays put until
        // the next play.
        if (cost > m_stepCost * 0.75) {
            next = m_autoDivisor / 2;
            m_autoGaveUp = true;
            // What is left to give: the software decoders skip the
            // deblocking filter (a softer picture, a quarter less work)
            // until this play stops.
            VideoDecoder::setFastDecode(true);
            emit decodingTooSlow();
        }
        m_stepCost = 0;
    } else if ((cost > period * 0.85 || drops >= 3) && m_autoDivisor < kAutoLowest && !m_autoGaveUp) {
        next = m_autoDivisor * 2;
        // Only a step for slowness is checked afterwards; dropped frames
        // can come from the GPU's drawing, which this cost doesn't include.
        m_stepCost = cost > period * 0.85 ? cost : 0;
        m_quickFor = 0;
    } else if (drops == 0 && cost * 4 < period * 0.6 && m_autoDivisor > 1) {
        // Twice the size is up to four times the pixels: step back up only
        // when that would still leave room, two seconds running.
        if (++m_quickFor >= 4) {
            next = m_autoDivisor / 2;
            m_quickFor = 0;
        }
    } else {
        m_quickFor = 0;
    }
    if (next == m_autoDivisor)
        return;
    m_autoDivisor = qMax(1, next);
    // Measured afresh at the new size; frames already read ahead at the
    // old one are still worth showing.
    {
        std::lock_guard lock(m_mutex);
        m_renderCost = 0;
    }
    m_displayCost = 0;
    emit resolutionChanged();
}

void Player::setAudioError(const QString &error)
{
    if (error == m_audioError)
        return;
    m_audioError = error;
    emit audioErrorChanged();
}

void Player::scrub(qint64 frame)
{
    // Pointer motion within one frame (or against a bound) needs neither
    // a fresh draft nor another idle timer. A trim preview still has to
    // return to the playhead, even at the same position.
    if (!m_playing && m_previewFrame < 0 && boundedPosition(frame) == m_position)
        return;
    const qint64 before = m_position;
    if (!m_playing) {
        std::lock_guard lock(m_mutex);
        m_draft = true;
    }
    m_draftIdle.start();
    seek(frame);
    if (!m_scrubAudio || m_playing || m_position == before || !ensureAudio())
        return;
    // About two frames of sound, at least 40 ms, so a slow drag still talks.
    const qint64 samples = qMax<qint64>(m_state.sampleRate() / 25, m_state.framesToSamples(2));
    // A burst at most every 30 ms: each one makes the feed drop the chunk
    // it's mixing and start again, so a 120 Hz drag never finished one.
    if (m_burstClock.isValid() && m_burstClock.elapsed() < 30) {
        m_scrubIdle.start();
        return;
    }
    m_burstClock.start();
    m_feed->burst(m_scene, m_state.framesToSamples(m_position), samples);
    if (m_native) {
        if (!m_native->active())
            m_native->start(m_feed);
    } else if (m_sink->state() == QAudio::SuspendedState) {
        m_scrubRelease.stop();
        m_sink->resume(); // the stream kept from the last scrub
    } else if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState) {
        m_sink->start();
    }
    m_scrubIdle.start();
}

void Player::preview(qint64 frame)
{
    if (m_playing)
        pause();
    frame = qBound<qint64>(0, frame, m_duration);
    if (frame == m_previewFrame)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_draft = true;
    }
    m_draftIdle.start();
    m_previewFrame = frame;
    requestRender();
}

qint64 Player::shownFrame() const
{
    std::lock_guard lock(m_mutex);
    return m_frame.frame;
}

void Player::endPreview()
{
    if (m_previewFrame < 0)
        return;
    m_previewFrame = -1;
    requestRender();
}

void Player::scrubSample(qint64 sample)
{
    if (m_playing || sample < 0)
        return;
    {
        std::lock_guard lock(m_mutex);
        m_draft = true;
    }
    m_draftIdle.start();
    seek(qint64(std::floor(m_state.samplesToFrames(double(sample)))));
    if (!m_scrubAudio || !ensureAudio())
        return;
    // 25 ms: long enough to hear, short enough that a slow drag moves it.
    m_feed->burst(m_scene, sample, m_state.sampleRate() / 40);
    if (m_native) {
        if (!m_native->active())
            m_native->start(m_feed);
    } else if (m_sink->state() == QAudio::SuspendedState) {
        m_scrubRelease.stop();
        m_sink->resume();
    } else if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState) {
        m_sink->start();
    }
    m_scrubIdle.start();
}

bool Player::ensureNativeAudio()
{
    if (m_native)
        return true;
    AudioOutputOptions options = m_audioOptions;
    QString error;
    m_native = AudioOut::open(options.deviceClass, QString::fromUtf8(options.deviceId),
                              options.sampleRate > 0 ? options.sampleRate : TimelineState::defaultSampleRate, options.channels,
                              options.bufferMs * (options.extendBuffer ? 2 : 1), &error);
    if (!m_native) {
        setAudioError(tr("%1 Playing without sound.").arg(error));
        return false;
    }
    if (m_native->channels() != options.channels) {
        options.channels = m_native->channels();
        options.mapLeft = 0;
        options.mapRight = qMin(1, options.channels - 1);
    }
    options.sampleRate = m_native->sampleRate();
    options.usePreviews = m_options.usePreviews;
    m_feed = new AudioFeed(true, options);
    m_feed->setMuted(m_muted);
    m_feed->open(QIODevice::ReadOnly);
    setAudioError({});
    return true;
}

void Player::shutdownAudio()
{
    pause();
    stopAudio();
}

bool Player::shouldRebuildOutput(const QByteArray &configuredId, const QByteArray &activeId,
                                 const QByteArray &defaultId, const QList<QByteArray> &availableIds)
{
    if (activeId.isEmpty())
        return false;
    // System default chosen: rebuild whenever the system default switched.
    if (configuredId.isEmpty())
        return !defaultId.isEmpty() && defaultId != activeId;
    // Specific device chosen: rebuild if active device disappeared or configured device returned.
    const bool activePresent = availableIds.contains(activeId);
    const bool configuredPresent = availableIds.contains(configuredId);
    if (!activePresent)
        return true;
    if (configuredPresent && activeId != configuredId)
        return true;
    return false;
}

void Player::handleAudioOutputsChanged()
{
    if (!m_sink && !m_native)
        return;
    if (m_audioOptions.deviceClass == QLatin1String("alsa") || m_audioOptions.deviceClass == QLatin1String("jack")) {
        // Reopen native output on device change while keeping playback position.
        const bool wasPlaying = m_playing;
        stopAudio();
        if (wasPlaying)
            startAudio();
        return;
    }
    const QList<QAudioDevice> outputs = QMediaDevices::audioOutputs();
    QList<QByteArray> ids;
    ids.reserve(outputs.size());
    for (const QAudioDevice &d : outputs)
        ids.append(d.id());
    const QByteArray defId = QMediaDevices::defaultAudioOutput().id();
    if (!shouldRebuildOutput(m_audioOptions.deviceId, m_activeDeviceId, defId, ids))
        return;
    const bool wasPlaying = m_playing;
    // Tear down off the audio callback, then rebuild on the new output at the same position (#90).
    stopAudio();
    if (wasPlaying)
        startAudio();
}

bool Player::ensureAudio()
{
    if (!m_mediaDevices) {
        m_mediaDevices = new QMediaDevices(this);
        connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this, &Player::handleAudioOutputsChanged);
    }
    if (m_audioOptions.deviceClass == QLatin1String("alsa") || m_audioOptions.deviceClass == QLatin1String("jack"))
        return ensureNativeAudio();
    if (!m_sink) {
        audioDevicesListed().wait(); // usually long done
        QAudioDevice device = QMediaDevices::defaultAudioOutput();
        for (const QAudioDevice &candidate : QMediaDevices::audioOutputs())
            if (!m_audioOptions.deviceId.isEmpty() && candidate.id() == m_audioOptions.deviceId)
                device = candidate;
        if (device.isNull()) {
            setAudioError(tr("No audio output device; playing without sound."));
            return false;
        }
        // The rate and channel count asked for in Audio Hardware when the
        // device takes them, else 48 kHz stereo.
        AudioOutputOptions options = m_audioOptions;
        QAudioFormat format;
        auto supported = [&] {
            for (const auto sampleFormat : {QAudioFormat::Float, QAudioFormat::Int16}) {
                format.setSampleFormat(sampleFormat);
                if (device.isFormatSupported(format))
                    return true;
            }
            return false;
        };
        format.setSampleRate(options.sampleRate > 0 ? options.sampleRate : TimelineState::defaultSampleRate);
        format.setChannelCount(options.channels);
        if (!supported()) {
            format.setSampleRate(TimelineState::defaultSampleRate);
            format.setChannelCount(2);
            if (!supported()) {
                setAudioError(tr("The audio device can't play 48 kHz stereo; playing without sound."));
                return false;
            }
        }
        if (format.channelCount() != options.channels) {
            options.channels = 2;
            options.mapLeft = 0;
            options.mapRight = 1;
        }
        options.sampleRate = format.sampleRate();
        options.usePreviews = m_options.usePreviews;
        m_feed = new AudioFeed(format.sampleFormat() == QAudioFormat::Float, options);
        m_feed->setMuted(m_muted);
        m_feed->open(QIODevice::ReadOnly);
        // Extend buffer doubles the device's buffer as well as the mix ahead.
        const int bufferMs = options.bufferMs * (options.extendBuffer ? 2 : 1);
        m_sink = new AudioSinkThread(device, format, format.bytesForDuration(qint64(bufferMs) * 1000), m_feed);
        m_activeDeviceId = device.id();
        setAudioError({});
    }
    return m_sink != nullptr;
}

bool Player::looping() const
{
    return m_loop || (m_auditionClip && m_auditionLoop);
}

// The feed's loop seam, for plain-speed loops (shuttling restarts instead).
void Player::armLoop()
{
    if (!m_feed)
        return;
    const qint64 end = m_stopAt >= 0 ? m_stopAt : m_duration;
    const qint64 from = m_stopAt >= 0 ? qMin(m_loopFrom, m_stopAt) : 0;
    if (looping() && m_rate == 1 && end > from)
        m_feed->setLoop(m_state.framesToSamples(from), m_state.framesToSamples(end));
    else
        m_feed->setLoop(0, -1);
}

void Player::startAudio()
{
    if (!ensureAudio())
        return;
    m_scrubIdle.stop();
    m_scrubRelease.stop();
    armLoop();
    m_feed->start(audioScene(), m_state.framesToSamples(m_position), m_rate);
    if (m_native) {
        if (!m_native->start(m_feed)) {
            setAudioError(tr("%1 Playing without sound.").arg(m_native->error()));
            return;
        }
        m_audioLive = true;
        m_latency = m_native->latencySeconds();
        return;
    }
    if (m_sink->state() == QAudio::SuspendedState)
        m_sink->resume(); // the scrub's stream, already open
    else if (m_sink->state() != QAudio::ActiveState && m_sink->state() != QAudio::IdleState)
        m_sink->start(); // (still open from before a seek: the feed restarted above)
    if (m_sink->error() != QAudio::NoError) {
        setAudioError(tr("The audio device refused to start; playing without sound."));
        m_sink->stop();
        return;
    }
    m_audioLive = true;
    // A resumed stream (suspended by a pause or a scrub) counts on from
    // what it played before: the device clock starts from here.
    m_sinkUsBase = m_sink->processedUSecs();
    const QAudioFormat format = m_sink->format();
    m_latency = double(m_sink->bufferSize()) / qMax(1, format.bytesForDuration(1'000'000));
}

void Player::stopAudio()
{
    if (m_sink)
        m_sink->stop();
    if (m_native)
        m_native->stop();
    if (m_feed)
        m_feed->stop();
    m_audioLive = false;
}

int Player::soloChannel() const
{
    return AudioFeed::solo.load();
}

void Player::setSoloChannel(int which)
{
    which = which == 1 || which == 2 ? which : 0;
    if (AudioFeed::solo.exchange(which) != which)
        emit soloChannelChanged();
}
