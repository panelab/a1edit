#pragma once
#include <array>
#include <cmath>
#include "audiodsp.h"
#include "audiofeed.h"
#include "audioout.h"
#include "compositor.h"
#include "timelinestate.h"
#include <QElapsedTimer>
#include <QObject>
#include <QSizeF>
#include <QThreadPool>
#include <QTimer>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>
class AudioSinkThread;
class Player : public QObject {
    Q_OBJECT
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double rate READ rate NOTIFY playingChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(double fps READ fps NOTIFY durationChanged)
    Q_PROPERTY(int frameWidth READ frameWidth NOTIFY durationChanged)
    Q_PROPERTY(int frameHeight READ frameHeight NOTIFY durationChanged)
    Q_PROPERTY(int resolution READ resolution WRITE setResolution NOTIFY resolutionChanged)
    Q_PROPERTY(int currentDivisor READ currentDivisor NOTIFY resolutionChanged)
    Q_PROPERTY(int pausedResolution READ pausedResolution WRITE setPausedResolution NOTIFY resolutionChanged)
    Q_PROPERTY(bool highQuality READ highQuality WRITE setHighQuality NOTIFY resolutionChanged)
    Q_PROPERTY(double levelLeft READ levelLeft NOTIFY levelsChanged)
    Q_PROPERTY(double levelRight READ levelRight NOTIFY levelsChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioErrorChanged)
    Q_PROPERTY(bool loop READ loop WRITE setLoop NOTIFY loopChanged)
    Q_PROPERTY(bool runOn READ runOn WRITE setRunOn NOTIFY runOnChanged)
    Q_PROPERTY(bool fxMute READ fxMute WRITE setFxMute NOTIFY fxMuteChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(bool compare READ compare WRITE setCompare NOTIFY compareChanged)
    Q_PROPERTY(double compareSplit READ compareSplit WRITE setCompareSplit NOTIFY compareChanged)
    Q_PROPERTY(QVariantMap compareEffect READ compareEffect WRITE setCompareEffect NOTIFY compareChanged)
    Q_PROPERTY(bool compareVertical READ compareVertical WRITE setCompareVertical NOTIFY compareChanged)
    Q_PROPERTY(bool compareSwap READ compareSwap WRITE setCompareSwap NOTIFY compareChanged)
    Q_PROPERTY(int soloClip READ soloClip WRITE setSoloClip NOTIFY soloClipChanged)
    Q_PROPERTY(int soloChannel READ soloChannel WRITE setSoloChannel NOTIFY soloChannelChanged)
    Q_PROPERTY(QVariantList trackLevels READ trackLevels NOTIFY levelsChanged)
    Q_PROPERTY(QString meterBallistics READ meterBallistics WRITE setMeterBallistics NOTIFY optionsChanged)
    Q_PROPERTY(double momentaryLufs READ momentaryLufs NOTIFY levelsChanged)
    Q_PROPERTY(double shortTermLufs READ shortTermLufs NOTIFY levelsChanged)
    Q_PROPERTY(double truePeakDb READ truePeakDb NOTIFY levelsChanged)
    Q_PROPERTY(double integratedLufs READ integratedLufs NOTIFY levelsChanged)
    Q_PROPERTY(double correlation READ correlation NOTIFY levelsChanged)
    Q_PROPERTY(double rmsLeft READ rmsLeft NOTIFY levelsChanged)
    Q_PROPERTY(double rmsRight READ rmsRight NOTIFY levelsChanged)
    Q_PROPERTY(int meterChannels READ meterChannels NOTIFY levelsChanged)
    Q_PROPERTY(QVariantList channelLevels READ channelLevels NOTIFY levelsChanged)
    Q_PROPERTY(double meterDecay READ meterDecay WRITE setMeterDecay NOTIFY optionsChanged)
    Q_PROPERTY(bool useProxies READ useProxies WRITE setUseProxies NOTIFY optionsChanged)
    Q_PROPERTY(double measuredFps READ measuredFps NOTIFY statsChanged)
    Q_PROPERTY(int droppedFrames READ droppedFrames NOTIFY statsChanged)
public:
    void setReturnToStart(bool on) { m_returnToStart = on; }
    void setAudioOffset(int ms) { m_audioOffset = qBound(-1000, ms, 1000) / 1000.0; }
    void setBackgroundVideo(bool on) { m_backgroundVideo = on; }
    explicit Player(QObject *parent = nullptr); ~Player() override;
    void setState(const TimelineState &state); void setScene(const SequenceSet &scene);
    const TimelineState &state() const { return m_state; }
    const SequenceSet &scene() const { return m_scene; }
    void setRenderOptions(const RenderOptions &options);
    RenderOptions renderOptions() const { return m_options; }
    bool useProxies() const { return m_options.useProxies; }
    void setUseProxies(bool on);
    QVariantList trackLevels() const;
    Q_INVOKABLE double trackLevel(int index) const;
    void setAudioOutput(const AudioOutputOptions &options);
    AudioOutputOptions audioOutput() const { return m_audioOptions; }
    static bool shouldRebuildOutput(const QByteArray &configuredId, const QByteArray &activeId, const QByteArray &defaultId, const QList<QByteArray> &availableIds);
    Q_INVOKABLE void handleAudioOutputsChanged();
    Q_INVOKABLE void shutdownAudio();
    void setPrefetch(int frames, double budgetGb = 0); void setViewSize(QSizeF pixels, bool zoomed = false); FrameLayers frame() const;
    qint64 position() const { return m_position; }
    bool playing() const { return m_playing; }
    double rate() const { return m_playing ? m_rate : 0; }
    qint64 duration() const { return m_state.duration(); }
    double fps() const { return m_state.fps(); }
    int frameWidth() const { return m_state.width; }
    int frameHeight() const { return m_state.height; }
    int resolution() const { return m_resolution; }
    void setResolution(int divisor);
    int pausedResolution() const { return m_pausedResolution; }
    void setPausedResolution(int divisor);
    int currentDivisor() const { return m_playing ? playingDivisor() : m_pausedResolution; }
    void reportDisplayCost(double ms);
    bool highQuality() const { return m_highQuality; }
    void setHighQuality(bool on);
    double momentaryLufs() const { return m_loudnessReadings[0]; }
    double shortTermLufs() const { return m_loudnessReadings[1]; }
    double truePeakDb() const { return m_loudnessReadings[2]; }
    double integratedLufs() const {
        auto mean = [this](int from) {
            double power = 0;
            int blocks = 0;
            for (int i = std::max(0, from); i < int(m_gatedBlocks.size()); ++i) { power += m_gatedPower[i]; blocks += m_gatedBlocks[i]; }
            return blocks ? -0.691 + 10 * std::log10(power / blocks) : -120.0;
        };
        const double ungated = mean(0);
        if (ungated <= -70) return -120;
        return mean(int(std::floor((ungated - 10 + 70) * 10)));
    }
    double correlation() const { return m_correlation; }
    double rmsLeft() const { return std::sqrt(m_rmsPower[0]); }
    double rmsRight() const { return std::sqrt(m_rmsPower[1]); }
    Q_INVOKABLE void resetLoudness() {
        if (m_feed) m_feed->resetLoudness();
        m_loudnessReadings[0] = m_loudnessReadings[1] = m_loudnessReadings[2] = -120; m_gatedBlocks.fill(0);
        m_gatedPower.fill(0); emit levelsChanged();
    }
    QString meterBallistics() const { return m_meterBallistics; }
    void setMeterBallistics(const QString &mode) {
        if (mode == m_meterBallistics) return;
        m_meterBallistics = mode; applyMeterMode(); emit optionsChanged();
    }
    double meterDecay() const { return m_meterDecay; }
    void setMeterDecay(double decay) {
        if (decay == m_meterDecay || decay <= 0) return;
        m_meterDecay = decay; applyMeterMode(); emit optionsChanged();
    }
    void applyMeterMode() {
        const dsp::MeterBallistics::Mode mode = m_meterBallistics == QLatin1String("ppm") ? dsp::MeterBallistics::Ppm
                                                : m_meterBallistics == QLatin1String("vu")  ? dsp::MeterBallistics::Vu
                                                : m_meterBallistics.startsWith(QLatin1Char('k')) ? dsp::MeterBallistics::K
                                                                                                 : dsp::MeterBallistics::Digital;
        for (auto &meter : m_ballistics) meter.setMode(mode, m_meterDecay);
    }
    int meterChannels() const { return Compositor::mixChannels(m_state.settings); }
    QVariantList channelLevels() const {
        QVariantList list;
        if (const int n = meterChannels(); n > 2)
            for (int c = 0; c < std::min(n, 8); ++c) list.append(double(m_channelLevels[c]));
        return list;
    }
    double levelLeft() const { return m_levels[0]; }
    double levelRight() const { return m_levels[1]; }
    QString audioError() const { return m_audioError; }
    bool loop() const { return m_loop; }
    int soloChannel() const;
    void setSoloChannel(int which); void setLoop(bool loop);
    bool runOn() const { return m_runOn; }
    bool fxMute() const { return m_fxMute; }
    bool muted() const { return m_muted; }
    void setMuted(bool on); void setFxMute(bool on);
    bool compare() const { return m_compare; }
    void setCompare(bool on);
    double compareSplit() const { return m_compareSplit; }
    void setCompareSplit(double at);
    QVariantMap compareEffect() const { return m_compareEffect; }
    void setCompareEffect(const QVariantMap &effect);
    bool compareVertical() const { return m_compareVertical; }
    void setCompareVertical(bool on);
    bool compareSwap() const { return m_compareSwap; }
    void setCompareSwap(bool on);
    int soloClip() const { return m_soloClip; }
    void setSoloClip(int id);
    static void soloScene(SequenceSet &scene, int clipId);
    static FrameLayers splitFrame(const FrameLayers &before, const FrameLayers &after, double at, bool vertical = false, bool swap = false);
    static SequenceSet beforeScene(const SequenceSet &scene, const QVariantMap &effect);
    void setRunOn(bool on) { if (on != m_runOn) { m_runOn = on; emit runOnChanged(); } }
    bool allowPastEnd() const { return m_allowPastEnd; }
    void setAllowPastEnd(bool on) { m_allowPastEnd = on; }
    Q_INVOKABLE static QVariantList audioDeviceClasses() { return AudioOut::classes(); }
    Q_INVOKABLE static QVariantList audioDevices(const QString &deviceClass) { return AudioOut::devices(deviceClass); }
    Q_INVOKABLE void seek(qint64 frame);
    Q_INVOKABLE void scrub(qint64 frame);
    Q_INVOKABLE void scrubSample(qint64 sample);
    Q_INVOKABLE void preview(qint64 frame);
    Q_INVOKABLE void endPreview();
    Q_INVOKABLE qint64 shownFrame() const;
    void setScrubAudio(bool on) { m_scrubAudio = on; }
    Q_INVOKABLE void step(int frames);
    Q_INVOKABLE static void setMonitorVolume(double level);
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void shuttle(int direction);
    Q_INVOKABLE void shuttleSlow(int direction);
    Q_INVOKABLE void playAtSpeed(double speed);
    Q_INVOKABLE void playRange(qint64 from, qint64 to);
    Q_INVOKABLE void auditionClip(int clipId, qint64 from, qint64 to, bool loop);
    Q_INVOKABLE int auditioning() const { return m_auditionClip; }
    Q_INVOKABLE QString timecode(qint64 frame) const { return m_state.displayTime(frame, m_timecodeStart); }
    void setTimecodeStart(qint64 frames) { m_timecodeStart = frames; }
    qint64 timecodeStart() const { return m_timecodeStart; }
    Q_INVOKABLE bool saveFrame(const QString &path);
    Q_INVOKABLE bool copyFrameToClipboard();
    Q_INVOKABLE bool saveFrameLater(const QString &path);
    double measuredFps() const { return m_measuredFps; }
    int droppedFrames() const { return m_droppedFrames; }
    Q_INVOKABLE void resetStats();
    QVariantMap perfStats() const;
    void resetPerf();
signals:
    void decodingTooSlow(); void frameSaved(bool ok, const QString &path); void positionChanged(); void playingChanged();
    void durationChanged(); void resolutionChanged(); void levelsChanged(); void soloChannelChanged();
    void audioErrorChanged(); void loopChanged(); void runOnChanged(); void fxMuteChanged();
    void mutedChanged(); void soloClipChanged(); void compareChanged(); void frameReady();
    void clockStarted(); void optionsChanged(); void statsChanged();
private:
    void startPlayback(); void tick(); void advance(); void requestRender(qint64 frame = -1);
    qint64 m_previewFrame = -1;
    void renderLoop(); void startAudio(); void stopAudio(); void setAudioError(const QString &error);
    double previewScale() const;
public:
    static void setPreviewLimit(int longestSide);
    static int previewLimit();
private:
    qint64 lastFrame() const;
    bool m_returnToStart = true;
    double m_audioOffset = 0;
    qint64 m_timecodeStart = 0;
    bool m_backgroundVideo = true;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::thread m_thread;
    bool m_quit = false;
    SequenceSet m_renderScene; SequenceSet m_beforeScene;
    bool m_renderCompare = false;
    qint64 m_renderCompareFrame = -1;
    RenderOptions m_renderOptions;
    bool m_optionsDirty = false;
    quint64 m_generation = 1;
    qint64 m_wantFrame = 0;
    double m_wantScale = 0.5;
    bool m_wantPending = false;
    bool m_prefetch = false;
    qint64 m_prefetchLimit = 0;
    FrameLayers m_frame; mutable FrameLayers m_split; mutable QVector<Layer> m_splitFor; mutable std::shared_ptr<FrameLayers> m_splitBefore;
    mutable double m_splitAt = -1; mutable bool m_splitVertical = false, m_splitSwap = false;
    std::map<qint64, FrameLayers> m_ahead;
    std::shared_ptr<PrerollInbox> m_preroll = std::make_shared<PrerollInbox>();
    QThreadPool m_prerollPool;
    std::map<qint64, FrameLayers> m_behind;
    qint64 m_jumpTo = -1;
    QHash<int, TimelineState> m_muteInput, m_muteOutput;
    int m_prefetchFrames = 6;
    double m_prefetchBudget = 1024.0 * 1024.0 * 1024.0;
    int m_renderWidth = 1920, m_renderHeight = 1080;
    int prefetchLimitLocked() const;
    std::chrono::steady_clock::time_point m_wantAt;
    double m_renderMsSum = 0, m_renderMsMax = 0;
    int m_renderCount = 0;
    double m_seekMsSum = 0, m_seekMsMax = 0;
    int m_seekCount = 0;
    TimelineState m_state; SequenceSet m_scene; RenderOptions m_options;
    QVector<float> m_trackLevels;
    mutable QVariantList m_trackLevelList; mutable bool m_trackLevelsStale = true; AudioOutputOptions m_audioOptions;
    bool m_audioLive = false;
    qint64 m_position = 0;
    bool m_playing = false;
    double m_rate = 1;
    qint64 m_playFrom = 0;
    qint64 m_loopFrom = 0;
    qint64 m_stopAt = -1;
    bool m_loop = false;
    bool m_runOn = false;
    bool m_muted = false;
    bool m_fxMute = false;
    bool m_compare = false;
    double m_compareSplit = 0.5;
    QVariantMap m_compareEffect;
    bool m_compareVertical = false;
    bool m_compareSwap = false;
    int m_soloClip = 0;
    bool looping() const;
    void armLoop();
    int m_auditionClip = 0;
    bool m_auditionLoop = false;
    SequenceSet audioScene() const;
    int m_resolution = 0;
    int m_pausedResolution = 1;
    bool m_highQuality = false;
    void refreshScale();
    int playingDivisor() const { return m_resolution > 0 ? m_resolution : m_autoDivisor; }
    void adaptResolution();
    int m_autoDivisor = 1;
    double m_renderCost = 0;
    double m_displayCost = 0;
    int m_dropsSeen = 0;
    int m_quickFor = 0;
    double m_stepCost = 0;
    bool m_autoGaveUp = false;
    QElapsedTimer m_adaptClock;
    QSizeF m_viewSize{960, 540};
    bool m_zoomed = false;
    bool m_allowPastEnd = false;
    QTimer m_timer;
    double m_tickElapsed = 0;
    QElapsedTimer m_burstClock;
    QTimer m_scrubIdle;
    QTimer m_scrubRelease;
    bool m_scrubAudio = true;
    QTimer m_draftIdle;
    bool m_draft = false;
    bool m_drawnDraft = false;
    bool ensureAudio();
    bool ensureNativeAudio();
    QElapsedTimer m_clock;
    bool m_prerolling = false;
    QElapsedTimer m_prerollClock;
    double m_latency = 0;
    double m_levels[2] = {0, 0};
    float m_channelLevels[8] = {};
    dsp::MeterBallistics m_ballistics[2];
    double m_loudnessReadings[3] = {-120, -120, -120};
    std::array<int, 800> m_gatedBlocks{};
    std::array<double, 800> m_gatedPower{};
    double m_blockClock = 0;
    double m_correlation = 0;
    double m_rmsPower[2] = {0, 0};
    QString m_meterBallistics = QStringLiteral("digital");
    double m_meterDecay = 45;
    QString m_audioError;
    AudioSinkThread *m_sink = nullptr;
    QByteArray m_activeDeviceId;
    class QMediaDevices *m_mediaDevices = nullptr;
    qint64 m_sinkUsBase = 0;
    std::unique_ptr<AudioOut> m_native;
    AudioFeed *m_feed = nullptr; AudioFeed::Meters m_meters; void countShown();
    double m_measuredFps = 0;
    int m_droppedFrames = 0;
    qint64 m_lastShown = -1;
    int m_shownInWindow = 0;
    QElapsedTimer m_statsWindow;
    QElapsedTimer m_levelsClock;
};
