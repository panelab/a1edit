#include "settings.h"
#if __has_include(<QtCore/private/qzipwriter_p.h>)
#include <QtCore/private/qzipwriter_p.h>
#endif
#include <algorithm>
#include <QBuffer>
#include <cmath>
#include "apppaths.h"
#include "parallel.h"
#include "compositor.h"
#include "gpuinfo.h"
#include "gpuguard.h"
#include <QCoreApplication>
#include <QJSValue>
#include <QDateTime>
#include <QAudioDevice>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaDevices>
#include <QSaveFile>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QOperatingSystemVersion>
#include <QPointer>
#include <QProcess>
#include <QThread>
#include <QThreadPool>
#include <QCryptographicHash>
#include <QSet>
#include <QHash>
#include <atomic>
#include <QMutex>
#include "machinebench.h"
#ifdef Q_OS_UNIX
#include <unistd.h>
#include <sys/stat.h>
#if defined(Q_OS_LINUX)
#include <sys/sysmacros.h>
#endif
#if defined(Q_OS_MACOS)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOBSD.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#include <sys/mount.h>
#include <mach/mach.h>
#endif
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <psapi.h>
#include <winioctl.h>
#endif
Settings::Settings(const QString &file, QObject *parent)
    : QQmlPropertyMap(this, parent), m_file(file.isEmpty() ? apppaths::writable(QStandardPaths::GenericConfigLocation) + "/a1edit/preferences.json" : file) {
    m_saveTimer.setSingleShot(true); m_saveTimer.setInterval(400); connect(&m_saveTimer, &QTimer::timeout, this, &Settings::save); load();
    if (get("machineBenchVersion").toInt() == machinebench::kVersion)
        machinebench::setStored({get("machineBenchH264Fps").toDouble(), get("machineBenchHevcFps").toDouble()});
}

void Settings::benchMachineLater() {
    if (m_benchQueued || get("machineBenchVersion").toInt() == machinebench::kVersion) return;
    m_benchQueued = true;
    QTimer::singleShot(30000, this, [this] {
        QPointer<Settings> self(this);
        QThreadPool::globalInstance()->start([self] {
            QThread::currentThread()->setPriority(QThread::LowestPriority);
            const machinebench::Result result = machinebench::run();
            QThread::currentThread()->setPriority(QThread::InheritPriority);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, result] {
                if (!self || !result.valid()) return;
                qInfo("First-start benchmark: 1080p H.264 %.0f fps, HEVC %.0f fps (software)%s", result.h264Fps,
                      result.hevcFps, machinebench::slow(result) ? ": a low-end machine" : "");
                machinebench::setStored(result);
                self->setMany({{"machineBenchVersion", machinebench::kVersion},
                               {"machineBenchH264Fps", result.h264Fps}, {"machineBenchHevcFps", result.hevcFps}});
                if (machinebench::slow(result) && self->get("generalCompatibilityCheck").toBool()) self->checkCompatibility(false);
            });
        });
    });
}

Settings::~Settings() {
    if (m_saveTimer.isActive()) save();
}

static QVariantMap buildDefaults(const QString &cache);
QVariantMap Settings::defaults() {
    const QString cache = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    static QMutex mutex;
    static QString madeFor;
    static QVariantMap made;
    QMutexLocker lock(&mutex);
    if (made.isEmpty() || madeFor != cache) { made = buildDefaults(cache); madeFor = cache; }
    return made;
}

static QVariantMap buildDefaults(const QString &cache) {
    return {
        {"colorSetupPresets", QVariantList()}, {"generalStartup", "home"}, {"generalTooltips", true}, {"generalFocusPanelSearch", true},
        {"generalEventMessages", true}, {"generalBinDoubleClick", "source"}, {"appearanceBrightness", 0}, {"appearanceHighlight", "blue"},
        {"appearanceInteractiveLevel", 100}, {"appearanceFocusLevel", 100}, {"appearanceFontSize", 11},
#if defined(Q_OS_MACOS)
        {"appearancePanelRadius", 6},
#elif defined(Q_OS_WIN)
        {"appearancePanelRadius", 4},
#else
        {"appearancePanelRadius", 3},
#endif
        {"recorderStopKey", "Ctrl+Shift+F10"}, {"audioTransitionFrames", 30}, {"audioScrub", true}, {"audioMeterRange", 60},
        {"audioLargeVolumeStep", 6}, {"audioDevice", ""}, {"audioClass", "pulse"}, {"audioBufferMs", 80},
        {"audioAutomatchSeconds", 1.0}, {"audioMixdown", "all"}, {"audioSourceMono", false}, {"audioShuttlePitch", true},
        {"audioMuteInputRecording", true}, {"audioRenderWithVideo", false}, {"audioExtendBuffer", QThread::idealThreadCount() <= 4}, {"audioAutoTag", false},
        {"audioOverrideTags", false}, {"audioThinLinear", true}, {"audioThinInterval", false}, {"audioThinIntervalMs", 20},
        {"audioWaveformsOnImport", QThread::idealThreadCount() > 4}, {"audioDisabledEffects", QStringList()}, {"audioInputDevice", ""}, {"audioSampleRate", 48000},
        {"audioClock", "system"}, {"audioOutputChannels", 2}, {"audioMapLeft", 0}, {"audioMapRight", 1},
        {"audioMixerHidden", QStringList()}, {"audioMeterInputs", false}, {"mixerTouchAfterWrite", false}, {"autosaveEnabled", true},
        {"autosaveMinutes", 5}, {"autosaveMaxVersions", 20}, {"autosaveRecoverySeconds", 30}, {"graphicsHardwareDecode", true},
        {"graphicsExportGpu", true}, {"graphicsInterfaceRenderer", "auto"}, {"graphicsDefaultPreset", ""}, {"exportFrameFolder", ""},
        {"exportFrameFormat", "png"}, {"exportFrameImport", false}, {"labelVideo", 1}, {"labelAudio", 2},
        {"labelTitle", 7}, {"labelSequence", 5}, {"mediaScaling", "fit"}, {"mediaCreateProxies", false},
        {"mediaProxyHeight", 540}, {"mediaProxyCodec", "h264"}, {"mediaProxyWatermark", false}, {"mediaProxyPresets", QVariantList()},
        {"mediaImportFolders", true}, {"mediaImportImageSequence", false}, {"mediaCacheLocation", cache}, {"mediaCacheMaxGb", 20},
        {"collabAuthor", QString()}, {"projectLocking", false}, {"libraryFolder", QString()}, {"teamAutoSaveSeconds", 20},
        {"productionSavedCache", QString()}, {"memoryMaxDecoders", 10}, {"memoryPrefetchFrames", 6}, {"memoryThumbnailCache", 400},
        {"playbackPreroll", 2}, {"playbackPostroll", 2},
        {"playbackStepLarge", 5}, {"playbackResolution", QThread::idealThreadCount() <= 4 || Settings::installedRamGb() < 7 ? 4 : 0},
        {"playbackLoop", false}, {"timelineVideoTransitionFrames", 30}, {"timelineStillSeconds", 5}, {"timelineTrackHeight", 36},
        {"timelineHeaderWidth", 208}, {"timelineThumbnails", "head"}, {"timelineWaveforms", true}, {"timelineScroll", "page"},
        {"timelineSnapPlayhead", true}, {"timelinePasteToTargets", true}, {"timelineShowNames", true}, {"timelineBands", false},
        {"timelineAudioBands", true}, {"timelineWaveformLabelColor", true}, {"timelineDuplicateFrames", false}, {"timelineThroughEdits", false},
        {"timelineClipMarkers", true}, {"timelineSourceNames", false}, {"voiceOverName", "Voice-over"}, {"voiceOverInputChannel", -1},
        {"voiceOverGain", 0.0}, {"voiceOverLatencyMs", 0}, {"voiceOverCountdown", true}, {"voiceOverPrerollOn", false},
        {"voiceOverPreroll", 2}, {"voiceOverPostrollOn", false}, {"voiceOverPostroll", 2}, {"timelineVideoFades", true},
        {"timelineAudioFades", true}, {"timelineAudioClipHeader", false}, {"timelineAudioNames", true}, {"timelineSoundBadges", true},
        {"timelineChannelLabels", true}, {"timelineLabelsTrack", false}, {"timelineFxBadges", true}, {"timelineProxyBadges", false},
        {"timelineSequenceLabel", false}, {"timelineRectified", true}, {"browserFavorites", QVariantList{}}, {"audioChannelMapPresets", QVariantList{}},
        {"audioChannelMapAuto", QVariantMap{}}, {"timelineShowClipping", true}, {"timelineAudioView", "waveform"}, {"spectrogramScale", "log"},
        {"spectrogramScheme", "color"}, {"spectrogramGain", 20}, {"spectrogramRange", 80}, {"spectrogramMinHz", 50},
        {"spectrogramMaxHz", 16000}, {"spectrogramSize", 2048}, {"timelineLogWaveforms", true}, {"timelineDynamicWaveforms", true},
        {"timelineTrimComposite", true}, {"timelineLiveRipple", true}, {"timelineAnimateHeights", true}, {"timelineDisplayPresets", "[]"},
        {"soundPresets", "[]"}, {"audioPluginFolders", QStringList{}}, {"timelineVideoHeader", QStringList{"syncLock", "lock", "output", "keyframes", "name"}},
        {"timelineAudioHeader", QStringList{"syncLock", "lock", "mute", "solo", "voiceOver", "keyframes", "name", "volume", "meter"}}, {"timelineWorkArea", false},
        {"interfaceStatusBar", false}, {"timelineRulerNumbers", true},
#ifdef Q_OS_MACOS
        {"timelineMouseScroll", "vertical"},
#else
        {"timelineMouseScroll", "horizontal"},
#endif
        {"timelineFocusAfterEdit", true}, {"timelineReturnToStart", true}, {"timelineOutOfSync", true}, {"timelinePlayAfterRender", false},
        {"timelineMismatchWarning", true}, {"timelineMatchFrameIn", false}, {"timelineRestoreSequences", true}, {"timelineAutoTracks", true},
        {"timelineStereoMedia", "file"}, {"markersRipple", false}, {"ecLoopAudio", false}, {"ecSplit", 0.6},
        {"ecAudioPlayback", true}, {"captionsMaxChars", 42}, {"captionsMinSeconds", 0}, {"captionsGapFrames", 0},
        {"captionsLines", 2}, {"captionsSingleWord", false}, {"trimNoModifier", false}, {"trimShiftOverlapping", false},
        {"trimAddEdits", false}, {"trimLoopFromPlayhead", false}, {"labelNames", QStringList()}, {"toolsPinned", QVariantList()},
        {"generalOpenProject", "dialog"}, {"timelineFitClip", ""}, {"transitionVideoDefault", "dissolve"}, {"mediaTimecode", "source"},
        {"mediaGrowingRefresh", true}, {"mediaAutoRelink", true}, {"mediaGrowingSeconds", 60}, {"mediaGrowingResume", false},
        {"graphicsLigatures", true}, {"graphicsHindiDigits", false}, {"graphicsSmartQuotes", false}, {"graphicsDirection", "ltr"},
        {"graphicsTextJoin", "round"}, {"graphicsMiterLimit", 4}, {"graphicsTextCap", "round"}, {"graphicsBackgroundFill", "all"},
        {"graphicsShapeJoin", "miter"}, {"graphicsShapeCap", "butt"}, {"graphicsDefaultFont", "Noto Sans"}, {"graphicsMissingFont", "Noto Sans"},
        {"graphicsEmojiFont", "Noto Color Emoji"}, {"graphicsCaptionFont", "Noto Sans"}, {"transitionAudioDefault", "constantPower"}, {"generalLoadErrors", true},
        {"appearanceContrast", "normal"}, {"appearanceFollowDesktop", true}, {"appearanceReduceMotion", false}, {"autosaveSaveProject", false},
        {"mediaCacheManage", "size"}, {"mediaCacheMaxDays", 90},
        {"memoryOptimize", QThread::idealThreadCount() <= 4 || Settings::installedRamGb() < 7 ? "memory" : "performance"}, {"playbackAudioOffsetMs", 0},
        {"playbackBackgroundVideo", true}, {"playbackMonitorVolume", 1.0}, {"playbackMonitorMute", false}, {"playbackMuteScope", "all"},
        {"monitorScrollBars", true}, {"sequenceIndexColumns", QStringList()}, {"sequenceIndexCsvOff", QStringList()}, {"sequenceIndexFlashFrames", 3},
        {"monitorWaveStrip", false}, {"monitorEditOverlay", true}, {"propertiesSuggestions", true}, {"monitorShowMarkers_source", true},
        {"monitorShowMarkers_program", true}, {"monitorRulerNumbers_source", false}, {"monitorRulerNumbers_program", false}, {"monitorTransport_source", true},
        {"monitorTransport_program", true}, {"labelColors", QStringList()}, {"labelBin", 7}, {"labelMovie", 0},
        {"labelStill", 3}, {"labelAdjustment", 3}, {"workspaceName", "editing"}, {"workspaceLayouts", "{}"},
        {"workspaceCustom", "[]"}, {"workspaceSaved", "{}"}, {"clipGridOrientation", "auto"}, {"workspaceOrder", "[]"},
        {"workspaceHidden", "[]"}, {"workspaceFromProjects", false}, {"timecodePanel", ""}, {"trimLargeOffset", 5},
        {"generalLanguage", ""}, {"monitorSourceButtons", QStringList{"markIn", "markOut", "spacer", "goIn", "stepBack", "play", "stepForward", "goOut",
                                             "spacer", "insert", "overwrite", "loop", "proxy"}},
        {"monitorProgramButtons", QStringList{"addMarker", "markIn", "markOut", "spacer", "goIn", "stepBack", "play", "stepForward", "goOut",
                                              "spacer", "lift", "extract", "exportFrame", "comparison", "audioMute", "loop", "safe", "proxy"}},
        {"programRulers", false}, {"monitorAspectCorrection", true}, {"meterRange", 60}, {"timelineShowMix", true},
        {"timelineNestSequences", true}, {"monitorOverlays", false},
        {"overlaySettings", QVariantMap{{"topLeft", "name"}, {"topRight", "timecode"}, {"bottomLeft", "none"},
                                        {"bottomRight", "duration"}, {"opacity", 70}, {"size", 14}, {"playback", true}}},
        {"exportTemplates", QVariantMap{}}, {"meterPeaks", "dynamic"}, {"meterValleys", false}, {"meterRms", false},
        {"meterBallistics", "digital"}, {"meterDecay", 45}, {"meterLoudness", true}, {"meterFader", true},
        {"meterGradient", true}, {"meterSolo", true}, {"monitorDroppedFrames", false}, {"programGuides", true},
        {"guideTemplates", QVariantList()}, {"projectMulticamThumbs", "grid"}, {"projectSourceEffectThumbs", true}, {"effectsPanelThumbnails", false},
        {"effectsPanelByTask", false}, {"captions708Wide", false}, {"lumetriFaceDetection", true}, {"maskTrackMethod", 0},
        {"maskTrackPreview", false}, {"effectsFilterAccelerated", false}, {"effectsFilter32", false}, {"effectsFilterYuv", false},
        {"brawSdkPath", ""}, {"r3dSdkPath", ""}, {"programGuidesLocked", false}, {"programSnapGuides", true},
        {"programGrid", false}, {"programGridDivisions", 8}, {"generalBinOpen", "place"}, {"generalBinOpenCtrl", "tab"},
        {"generalBinOpenAlt", "window"}, {"generalProjectOpen", "here"}, {"generalProjectOpenAlt", "window"}, {"generalRichTooltips", true},
        {"generalWorkspaceResetWarning", true}, {"generalCompatibilityCheck", true}, {"updateAutoCheck", true}, {"updateSkipped", ""},
        {"updateLastCheck", 0}, {"generalCompatibilityDismissed", QStringList{}}, {"machineBenchVersion", 0}, {"machineBenchH264Fps", 0.0},
        {"machineBenchHevcFps", 0.0}, {"generalProjectTabLabels", true}, {"generalMaskTrackerPreview", true}, {"appearanceTheme", "dark"},
        {"audioMultithreadWaveforms", true}, {"audioEditorRenderTo", "original"}, {"compositorCommand", ""}, {"audioEditorCommand", ""},
        {"audioForceDocumentRate", false}, {"autosaveBackup", false}, {"autosaveBackupFolder", ""}, {"colorDisplayManagement", false},
        {"colorExtendedRange", false}, {"colorWheelSensitivity", 1.0}, {"colorDoubleClickReset", true}, {"colorWheelNumbers", false},
        {"colorHud", true}, {"colorHudPosition", "topLeft"}, {"colorHudOpacity", 0.85}, {"colorHudSeconds", 1.5},
        {"colorHudPixel", true}, {"colorGridView", false}, {"colorGridSize", 150}, {"colorGridThumb", "first"},
        {"colorGridHidden", false}, {"colorGridMeta", true}, {"colorGridFields", QStringList{"name", "sequenceStart"}}, {"colorGridFilter", "all"},
        {"colorGridLabel", -1}, {"colorGridSort", "sequence"}, {"colorShowLabels", true}, {"colorControlsLayout", "auto"},
        {"colorLinkSensitivity", true}, {"colorSensitivity", 100}, {"colorSensitivityH", 100}, {"colorLockAxis", false},
        {"colorStability", 4}, {"colorFineKey", "alt"}, {"colorFineMultiplier", 5}, {"colorNudge", 1},
        {"colorShiftNudge", 10}, {"colorDetailSliders", false}, {"compareAllMarkers", false}, {"colorSolo", false},
        {"scopesLayout", "auto"}, {"colorModeHud", true}, {"colorHudAnchor", "monitor"}, {"colorHudScopeCorner", "bottomRight"},
        {"colorHudSize", "medium"}, {"colorHudX", 0.75}, {"colorHudY", 0.7}, {"colorHudScopeOpacity", 0.9},
        {"colorHudOverlay", 0.6}, {"colorHudSaturation", 1.0}, {"colorHudNumbers", true}, {"colorHudMinMax", true},
        {"colorHudReferenceWhite", true}, {"colorHudHueAngles", true}, {"colorHudGraphs", QVariantMap{}}, {"scopesOpacity", 1.0},
        {"scopesOverlayOpacity", 1.0}, {"colorClipMode", false}, {"compareIgnoreSelection", false}, {"labelCaptions", 7},
        {"mediaIndeterminateFps", 29.97}, {"mediaFrameCount", "0"}, {"mediaWriteXmpId", false}, {"mediaContentCredentials", true},
        {"mediaWriteMarkersXmp", false}, {"mediaXmpLinking", false}, {"mediaShowIxml", false}, {"mediaProxyPrompt", true},
        {"graphicsAdapter", ""}, {"playbackBatterySaver", true}, {"mediaProxyPromptCost", 150}, {"mediaProxyPromptSeconds", 15},
        {"mediaIncludeCaptions", true}, {"mediaEnableProxies", false}, {"mediaAllowDuplicates", false}, {"mediaProjectFolder", false},
        {"mediaHideDependent", false}, {"mediaProresHardware", true}, {"analysisCache", "mediaCache"}, {"analysisOnImport", true},
        {"transcribeAuto", false}, {"transcribeScope", "sequence"}, {"transcribeSpeakers", "none"}, {"transcribeSkipSilence", true},
        {"transcribeAutoLanguage", false}, {"transcribeLanguage", "en"}, {"transcribeCommand", ""}, {"transcribeModel", ""},
        {"aiUseGpu", true}, {"transcriptPauseSeconds", 1.0}, {"transcriptSilenceDb", -45.0}, {"transcriptSilenceSeconds", 0.5},
        {"scopesState", QVariantMap()}, {"mediaCacheDatabase", ""},
        {"mediaCacheNextToMedia", false}, {"memoryReservedGb", Settings::defaultReservedGb(Settings::installedRamGb())},
        {"playbackPauseQueue", true}, {"playbackTransmit", false}, {"transmitVideo", true}, {"transmitOffsetMs", 0},
        {"transmitScreen", ""}, {"transmitFullScreen", true}, {"exportAfterQueue", "none"}, {"exportAfterQueueFolder", ""},
        {"exportFavoritePresets", QStringList()}, {"srtVideo", true}, {"srtAudio", true}, {"srtMode", "listener"},
        {"srtAddress", ""}, {"srtPort", 9000}, {"srtStreamId", ""}, {"srtPassphrase", ""},
        {"srtLatencyMs", 120}, {"srtQuality", "medium"}, {"srtSource", "program"}, {"transmitHdr", false},
        {"timelineVideoTransitionUnit", "frames"}, {"audioTransitionUnit", "frames"}, {"timelineStillUnit", "seconds"}, {"timelineMonoMedia", "file"},
        {"timeline51Media", "file"}, {"timelineMultiMonoMedia", "file"}, {"trimAudioLargeOffset", 100}, {"recentProjects", QStringList()},
        {"recentImports", QStringList()}, {"workspaceLayout", QVariantMap()}, {"audioUserPresets", QVariantMap()},
    };
}

void Settings::load() {
    const QVariantMap base = defaults();
    QVariantMap saved;
    QFile file(m_file);
    if (file.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = file.readAll();
        QJsonParseError parse;
        const QJsonDocument document = QJsonDocument::fromJson(bytes, &parse);
        saved = document.object().toVariantMap();
        if (parse.error != QJsonParseError::NoError && !bytes.trimmed().isEmpty()) {
            const QString kept = m_file + ".unreadable";
            QFile::remove(kept);
            QFile::copy(m_file, kept);
            qWarning("Preferences couldn't be read (%s); kept as %s", qPrintable(parse.errorString()), qPrintable(kept));
        }
    }
    for (auto it = base.begin(); it != base.end(); ++it) {
        QVariant value = saved.value(it.key(), it.value());
        if (it.value().typeId() == QMetaType::Bool && value.typeId() != QMetaType::Bool) value = it.value();
        insert(it.key(), value);
    }
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (!base.contains(it.key()) && it.value().isValid() && !it.value().isNull()) insert(it.key(), it.value());
}

void Settings::save() {
    const QVariantMap base = defaults();
    QJsonObject object;
    bool merged = false;
    if (QFile disk(m_file); disk.open(QIODevice::ReadOnly)) {
        QJsonParseError parse;
        const QJsonDocument document = QJsonDocument::fromJson(disk.readAll(), &parse);
        if (parse.error == QJsonParseError::NoError && document.isObject()) {
            object = document.object();
            for (const QString &key : std::as_const(m_changedKeys)) {
                if (value(key) != base.value(key))
                    object.insert(key, QJsonValue::fromVariant(value(key)));
                else object.remove(key);
            }
            merged = true;
        }
    }
    if (!merged) {
        object = {};
        for (const QString &key : keys())
            if (value(key) != base.value(key)) object.insert(key, QJsonValue::fromVariant(value(key)));
    }
    m_changedKeys.clear();
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(object).toJson()) < 0 || !file.commit())
        qWarning("Preferences couldn't be saved to %s: %s", qPrintable(m_file), qPrintable(file.errorString()));
}

QVariant Settings::updateValue(const QString &key, const QVariant &input) {
    m_changedKeys.insert(key); m_saveTimer.start();
    QMetaObject::invokeMethod(this, [this, key] {
        emit changed(key);
        if (key == "mediaCacheLocation") emit cacheDirectoryChanged();
    }, Qt::QueuedConnection);
    return input;
}

void Settings::set(const QString &key, const QVariant &input) {
    const QVariant v = input.metaType() == QMetaType::fromType<QJSValue>() ? input.value<QJSValue>().toVariant() : input;
    if (value(key) == v) return;
    insert(key, v); updateValue(key, v);
}

void Settings::setMany(const QVariantMap &input) {
    QVariantHash changes;
    for (auto it = input.begin(); it != input.end(); ++it) {
        const QVariant v = it.value().metaType() == QMetaType::fromType<QJSValue>() ? it.value().value<QJSValue>().toVariant() : it.value();
        if (value(it.key()) != v) changes.insert(it.key(), v);
    }
    if (changes.isEmpty()) return;
    insert(changes);
    const QStringList changed = changes.keys();
    for (const QString &key : changed) m_changedKeys.insert(key);
    m_saveTimer.start();
    QMetaObject::invokeMethod(this, [this, changed] {
        for (const QString &key : changed) {
            emit this->changed(key);
            if (key == "mediaCacheLocation") emit cacheDirectoryChanged();
        }
    }, Qt::QueuedConnection);
}

void Settings::resetAll() {
    const QVariantMap base = defaults();
    QVariantMap all = base;
    all.remove("recentProjects"); setMany(all);
}

void Settings::resetKeys(const QStringList &keyList) {
    const QVariantMap base = defaults();
    for (const QString &key : keyList)
        if (base.contains(key)) set(key, base.value(key));
}

void Settings::addRecent(const QString &path) {
    QStringList list = value("recentProjects").toStringList();
    list.removeAll(path); list.prepend(path); set("recentProjects", list.mid(0, 12));
}

void Settings::removeRecent(const QString &path) {
    QStringList list = value("recentProjects").toStringList();
    list.removeAll(path); set("recentProjects", list);
}

QString Settings::cacheDirectory() const { return get("mediaCacheLocation").toString(); }

qint64 Settings::folderSize(const QString &directory) {
    qint64 total = 0;
    QDirIterator it(directory, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) total += it.nextFileInfo().size();
    return total;
}

qint64 Settings::cacheSize() const { return folderSize(cacheDirectory()); }

void Settings::measureCacheSize() {
    if (m_measuring) return;
    m_measuring = true;
    QPointer<Settings> self(this);
    const QString directory = cacheDirectory();
    ioPool()->start([self, directory] {
        const qint64 bytes = folderSize(directory);
        QMetaObject::invokeMethod(qApp, [self, bytes] {
            if (!self) return;
            self->m_measuring = false;
            if (self->m_cacheBytes != bytes) { self->m_cacheBytes = bytes; emit self->cacheBytesChanged(); }
        }, Qt::QueuedConnection);
    });
}

void Settings::pruneCacheLater() {
    if (m_pruning) return;
    const QString mode = value("mediaCacheManage").toString();
    if (mode == "never") return;
    m_pruning = true;
    QPointer<Settings> self(this);
    const QString directory = cacheDirectory();
    const int days = value("mediaCacheMaxDays").toInt();
    const double gb = value("mediaCacheMaxGb").toDouble();
    ioPool()->start([self, directory, mode, days, gb] {
        const int removed = prune(directory, mode, days, gb);
        QMetaObject::invokeMethod(qApp, [self, removed] {
            if (!self) return;
            self->m_pruning = false; emit self->cachePruned(removed);
        }, Qt::QueuedConnection);
    });
}

bool Settings::clearCache(bool includeProxies) {
    bool ok = true;
    QStringList aside;
    for (const QString &sub : QStringList{"waveforms", "thumbnails", "conformed", "pixelblur"} + (includeProxies ? QStringList{"proxies"} : QStringList{})) {
        const QString folder = cacheDirectory() + "/" + sub;
        if (!QFileInfo(folder).isDir()) continue;
        const QString gone = folder + QStringLiteral(".deleting-%1").arg(QDateTime::currentMSecsSinceEpoch());
        if (QDir().rename(folder, gone))
            aside.append(gone);
        else ok &= QDir(folder).removeRecursively();
    }
    if (!aside.isEmpty())
        ioPool()->start([aside] {
            for (const QString &folder : aside) QDir(folder).removeRecursively();
        });
    Compositor::flushFrames();
    return ok;
}

int Settings::pruneCache() {
    return prune(cacheDirectory(), value("mediaCacheManage").toString(), value("mediaCacheMaxDays").toInt(), value("mediaCacheMaxGb").toDouble());
}

int Settings::prune(const QString &directory, const QString &mode, int maxDays, double maxGb) {
    if (mode == "never") return 0;
    QFileInfoList files;
    for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("thumbnails"), QStringLiteral("conformed"), QStringLiteral("pixelblur")}) {
        QDirIterator it(directory + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            if (const QFileInfo file = it.nextFileInfo(); !file.fileName().contains(QLatin1String(".partial"))) files.append(file);
    }
    for (QFileInfo &file : files) file.lastModified();
    std::sort(files.begin(), files.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() < b.lastModified(); });
    int removed = 0;
    if (mode == "age") {
        const QDateTime cutoff = QDateTime::currentDateTime().addDays(-qMax(1, maxDays));
        for (const QFileInfo &file : std::as_const(files))
            if (file.lastModified() < cutoff && QFile::remove(file.absoluteFilePath())) ++removed;
        return removed;
    }
    const qint64 limit = qint64(qMax(1.0, maxGb) * 1e9);
    qint64 total = folderSize(directory);
    for (const QFileInfo &file : std::as_const(files)) {
        if (total <= limit) break;
        if (QFile::remove(file.absoluteFilePath())) { total -= file.size(); ++removed; }
    }
    return removed;
}

void Settings::watchAudioDevices() const {
    if (m_devices) return;
    m_devices = new QMediaDevices(const_cast<Settings *>(this));
    connect(m_devices, &QMediaDevices::audioOutputsChanged, this, [this] { m_outputsList.clear(); ++const_cast<Settings *>(this)->m_audioDevicesRevision; emit const_cast<Settings *>(this)->audioDevicesChanged(); });
    connect(m_devices, &QMediaDevices::audioInputsChanged, this, [this] { m_inputsList.clear(); ++const_cast<Settings *>(this)->m_audioDevicesRevision; emit const_cast<Settings *>(this)->audioDevicesChanged(); });
}

QVariantList Settings::audioOutputs() const {
    watchAudioDevices();
    if (!m_outputsList.isEmpty()) return m_outputsList;
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("System Default")}}};
    for (const QAudioDevice &device : QMediaDevices::audioOutputs())
        list.append(QVariantMap{{"id", QString::fromUtf8(device.id())}, {"name", device.description()}});
    m_outputsList = list;
    return list;
}

QVariantList Settings::audioInputs() const {
    watchAudioDevices();
    if (!m_inputsList.isEmpty()) return m_inputsList;
    QVariantList list{QVariantMap{{"id", ""}, {"name", tr("System Default")}}};
    for (const QAudioDevice &device : QMediaDevices::audioInputs())
        list.append(QVariantMap{{"id", QString::fromUtf8(device.id())}, {"name", device.description()},
                                {"channels", qMax(1, device.maximumChannelCount())}});
    list[0] = QVariantMap{{"id", ""}, {"name", tr("System Default")},
                          {"channels", qMax(1, QMediaDevices::defaultAudioInput().maximumChannelCount())}};
    m_inputsList = list;
    return list;
}

QVariantMap Settings::audioOutputInfo(const QString &id) const {
    QAudioDevice device = QMediaDevices::defaultAudioOutput();
    for (const QAudioDevice &candidate : QMediaDevices::audioOutputs())
        if (!id.isEmpty() && candidate.id() == id.toUtf8()) device = candidate;
    if (device.isNull()) return {{"channels", 2}, {"minRate", 48000}, {"maxRate", 48000}, {"name", tr("No output")}};
    return {{"channels", qMax(2, device.maximumChannelCount())}, {"minRate", device.minimumSampleRate()},
            {"maxRate", device.maximumSampleRate()}, {"name", device.description()}};
}

QString Settings::audioDeviceClass() {
#if defined(Q_OS_LINUX)
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty() && QFileInfo::exists(runtime + "/pipewire-0")) return tr("PipeWire (through PulseAudio)");
    return tr("PulseAudio");
#elif defined(Q_OS_MACOS)
    return tr("CoreAudio");
#elif defined(Q_OS_WIN)
    return tr("Windows Audio (WASAPI)");
#else
    return tr("System Audio");
#endif
}

QVariantMap Settings::fileDetails(const QString &path) {
    static QHash<QString, QPair<qint64, QVariantMap>> recent;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto it = recent.constFind(path); it != recent.constEnd() && now - it->first < 2000) return it->second;
    const QVariantMap details = fileDetailsNow(path);
    if (recent.size() > 256) recent.clear();
    recent.insert(path, {now, details});
    return details;
}

QString Settings::bundledText(const QString &resource) {
    if (!resource.startsWith(QLatin1String(":/"))) return {};
    QFile file(resource);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

void Settings::refreshRecentDetails() {
    const QStringList paths = value("recentProjects").toStringList();
    const int run = ++m_recentRefresh;
    QPointer<Settings> self(this);
    ioPool()->start([self, paths, run] {
        QVariantMap details;
        for (const QString &path : paths) details.insert(path, fileDetailsNow(path));
        QMetaObject::invokeMethod(qApp, [self, details, run] {
            if (!self || run != self->m_recentRefresh) return;
            self->m_recentDetails = details; emit self->recentDetailsChanged();
        }, Qt::QueuedConnection);
    });
}

QVariantMap Settings::fileDetailsNow(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists()) return {};
    return {{"size", double(info.size())}, {"modified", info.lastModified().toString("yyyy-MM-dd HH:mm")},
            {"modifiedMs", double(info.lastModified().toMSecsSinceEpoch())},
            {"created", info.birthTime().isValid() ? info.birthTime().toString("yyyy-MM-dd HH:mm") : QString()},
            {"folder", info.absolutePath()}, {"name", info.fileName()}};
}

static const QStringList kLabelKeys{"labelNames", "labelColors", "labelBin", "labelSequence", "labelVideo", "labelAudio",
                                    "labelMovie", "labelStill", "labelTitle", "labelAdjustment", "labelCaptions"};
QString Settings::labelPresetFolder() const {
    const QString folder = QFileInfo(m_file).absolutePath() + "/label-presets";
    QDir().mkpath(folder);
    return folder;
}

namespace {
QString g_presetsFolder;
qint64 g_presetsStamp = -1;
QStringList g_presets;
}

QStringList Settings::labelPresets() const {
    QString &cachedFolder = g_presetsFolder;
    qint64 &cachedStamp = g_presetsStamp;
    QStringList &cached = g_presets;
    const QString folder = labelPresetFolder();
    const qint64 stamp = QFileInfo(folder).lastModified().toMSecsSinceEpoch();
    if (folder == cachedFolder && stamp == cachedStamp) return cached;
    QStringList names;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.json"}, QDir::Files, QDir::Name)) names.append(info.completeBaseName());
    cachedFolder = folder; cachedStamp = stamp; cached = names;
    return names;
}

bool Settings::saveLabelPreset(const QString &name) {
    QString clean = name.trimmed();
    clean.replace(QRegularExpression(R"([/\\:*?"<>|])"), "-");
    if (clean.isEmpty()) return false;
    QJsonObject object{{"a1editLabels", 1}};
    for (const QString &key : kLabelKeys) object.insert(key, QJsonValue::fromVariant(value(key)));
    QDir().mkpath(labelPresetFolder());
    QSaveFile file(labelPresetFolder() + "/" + clean + ".json");
    g_presetsStamp = -1;
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.write(QJsonDocument(object).toJson());
    return file.commit();
}

bool Settings::loadLabelPreset(const QString &pathOrName) {
    const bool isPath = pathOrName.contains(u'/') || pathOrName.contains(u'\\') || QFileInfo(pathOrName).isAbsolute();
    const QString path = isPath ? pathOrName : labelPresetFolder() + "/" + pathOrName + ".json";
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    if (!object.contains("a1editLabels")) return false;
    for (const QString &key : kLabelKeys)
        if (object.contains(key)) set(key, object.value(key).toVariant());
    return true;
}

bool Settings::fileExists(const QString &path) { return QFileInfo::exists(path); }

bool Settings::deleteLabelPreset(const QString &name) {
    g_presetsStamp = -1;
    return !name.isEmpty() && QFile::remove(labelPresetFolder() + "/" + name + ".json");
}

double Settings::installedRamGb() {
    static const double total = [] {
#if defined(Q_OS_LINUX)
    QFile meminfo("/proc/meminfo");
    if (meminfo.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(meminfo.readAll());
        const QRegularExpressionMatch m = QRegularExpression(R"(MemTotal:\s+(\d+)\s+kB)").match(text);
        if (m.hasMatch()) return m.captured(1).toDouble() / (1024.0 * 1024.0);
    }
#elif defined(Q_OS_UNIX)
    const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
    if (pages > 0 && size > 0) return double(pages) * double(size) / (1024.0 * 1024.0 * 1024.0);
#elif defined(Q_OS_WIN)
    MEMORYSTATUSEX status{}; status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) && status.ullTotalPhys > 0) return double(status.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
#endif
    return 8.0;
    }();
    return total;
}

double Settings::usedRamGb() {
#if defined(Q_OS_LINUX)
    QFile statm("/proc/self/statm");
    if (statm.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> fields = statm.readAll().split(' ');
        if (fields.size() > 1) return fields[1].toDouble() * double(sysconf(_SC_PAGE_SIZE)) / (1024.0 * 1024.0 * 1024.0);
    }
#elif defined(Q_OS_MACOS)
    task_vm_info_data_t info{}; mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&info), &count) == KERN_SUCCESS)
        return double(info.phys_footprint) / (1024.0 * 1024.0 * 1024.0);
#elif defined(Q_OS_WIN)
    PROCESS_MEMORY_COUNTERS_EX counters{}; counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters), sizeof(counters)))
        return double(counters.PrivateUsage) / (1024.0 * 1024.0 * 1024.0);
#endif
    return 0;
}

double Settings::freeSystemRamGb() {
#if defined(Q_OS_LINUX)
    QFile meminfo("/proc/meminfo");
    if (meminfo.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromLatin1(meminfo.readAll());
        static const QRegularExpression available(R"(MemAvailable:\s+(\d+)\s+kB)");
        const QRegularExpressionMatch m = available.match(text);
        if (m.hasMatch()) return m.captured(1).toDouble() / (1024.0 * 1024.0);
    }
#elif defined(Q_OS_MACOS)
    vm_statistics64_data_t vm{}; mach_msg_type_number_t count = HOST_VM_INFO64_COUNT; vm_size_t page = 0;
    if (host_page_size(mach_host_self(), &page) == KERN_SUCCESS && host_statistics64(mach_host_self(), HOST_VM_INFO64, host_info64_t(&vm), &count) == KERN_SUCCESS)
        return double(quint64(vm.free_count) + vm.inactive_count + vm.purgeable_count) * double(page) / (1024.0 * 1024.0 * 1024.0);
#elif defined(Q_OS_WIN)
    MEMORYSTATUSEX status{}; status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) return double(status.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
#endif
    return installedRamGb();
}

namespace {
bool rotationalNow(const QString &path) {
#if defined(Q_OS_LINUX)
    struct stat st;
    if (::stat(QFile::encodeName(path).constData(), &st) != 0) return false;
    const QString node = QStringLiteral("/sys/dev/block/%1:%2").arg(major(st.st_dev)).arg(minor(st.st_dev));
    for (const QString &candidate : {node + "/queue/rotational", node + "/../queue/rotational"}) {
        QFile file(candidate);
        if (file.open(QIODevice::ReadOnly)) return file.readAll().trimmed() == "1";
    }
    return false;
#elif defined(Q_OS_WIN)
    const QString root = QStorageInfo(path).rootPath();
    if (root.size() < 2 || root.at(1) != QLatin1Char(':')) return false;
    const QString volume = QStringLiteral("\\\\.\\%1:").arg(root.at(0));
    const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(volume.utf16()), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    STORAGE_PROPERTY_QUERY query{}; query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery; DEVICE_SEEK_PENALTY_DESCRIPTOR penalty{}; DWORD bytes = 0;
    const bool asked = DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &penalty, sizeof(penalty), &bytes, nullptr);
    CloseHandle(handle);
    return asked && penalty.IncursSeekPenalty;
#elif defined(Q_OS_MACOS)
    struct statfs fs;
    if (::statfs(QFile::encodeName(path).constData(), &fs) != 0) return false;
    QByteArray bsd(fs.f_mntfromname);
    if (!bsd.startsWith("/dev/")) return false;
    bsd.remove(0, 5);
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOBSDNameMatching(kIOMainPortDefault, 0, bsd.constData()));
    if (!service) return false;
    CFTypeRef found = IORegistryEntrySearchCFProperty(service, kIOServicePlane, CFSTR("Device Characteristics"), kCFAllocatorDefault,
                                                      kIORegistryIterateRecursively | kIORegistryIterateParents);
    IOObjectRelease(service);
    bool rotational = false;
    if (found) {
        if (CFGetTypeID(found) == CFDictionaryGetTypeID()) {
            const void *medium = CFDictionaryGetValue(static_cast<CFDictionaryRef>(found), CFSTR("Medium Type"));
            rotational = medium && CFGetTypeID(medium) == CFStringGetTypeID()
                         && CFStringCompare(static_cast<CFStringRef>(medium), CFSTR("Rotational"), 0) == kCFCompareEqualTo;
        }
        CFRelease(found);
    }
    return rotational;
#else
    Q_UNUSED(path)
    return false;
#endif
}
std::atomic<bool> g_rotationalMedia{false};
}

QString Settings::machineClassFor(int threads, double ramGb, qint64 gpuMb, bool gpuIntegrated) {
    const bool smallGpu = gpuMb > 0 && gpuMb < 2048 && !gpuIntegrated;
    if (threads <= 4 || ramGb < 7 || smallGpu || machinebench::slow(machinebench::stored())) return QStringLiteral("low");
    if (threads >= 12 && ramGb >= 15 && gpuMb >= 6000 && !gpuIntegrated) return QStringLiteral("high");
    return QStringLiteral("mid");
}

QString Settings::machineClass() {
    const bool known = gpuinfo::drawingKnown();
    const gpuinfo::Adapter gpu = known ? gpuinfo::drawing() : gpuinfo::Adapter();
    return machineClassFor(QThread::idealThreadCount(), installedRamGb(), known ? gpu.dedicatedMb : -1, known && gpu.integrated);
}

QStringList Settings::applyLowEndSettings() {
    struct Change {
        const char *key;
        QVariant value;
        QString says;
    };
    const QList<Change> changes{
        {"playbackResolution", 4, tr("Playback resolution: 1/4")}, {"audioWaveformsOnImport", false, tr("Waveforms: made when a clip first shows, not on import")},
        {"audioExtendBuffer", true, tr("Audio playback buffer: extended")}, {"memoryOptimize", QStringLiteral("memory"), tr("Rendering: optimized for memory")},
        {"memoryMaxDecoders", 4, tr("Media kept open: 4 files")}, {"memoryPrefetchFrames", 2, tr("Frames rendered ahead: 2")},
        {"memoryThumbnailCache", 150, tr("Thumbnails kept in memory: 150")}, {"mediaProxyPrompt", true, tr("Proxies: offered for heavy media on import")},
    };
    QStringList said;
    for (const Change &change : changes) {
        if (get(QLatin1String(change.key)) == change.value) continue;
        set(QLatin1String(change.key), change.value); said << change.says;
    }
    return said;
}

bool Settings::saveSystemReport(const QString &path) const {
    const auto fileBody = [](const QString &file, qint64 most = 2 * 1024 * 1024) {
        QFile in(file);
        if (!in.open(QIODevice::ReadOnly)) return QByteArray();
        if (in.size() > most) in.seek(in.size() - most);
        return in.readAll();
    };
    const QString cache = apppaths::writable(QStandardPaths::CacheLocation);
    const QString logs = apppaths::writable(QStandardPaths::GenericDataLocation) + "/a1edit";
    struct Part { QString title, name; QByteArray body; };
    const QList<Part> parts{
        {QStringLiteral("GPU crash guard"), QStringLiteral("gpuguard-state.json"), fileBody(gpuguard::stateFile())},
        {QStringLiteral("GPU encoder trials"), QStringLiteral("gpu-encoders.json"), fileBody(cache + "/gpu-encoders.json")},
        {QStringLiteral("ffmpeg encoders"), QStringLiteral("ffmpeg-encoders.json"), fileBody(cache + "/ffmpeg-encoders.json")},
        {QStringLiteral("a1edit.log (this run)"), QStringLiteral("a1edit.log"), fileBody(logs + "/a1edit.log")},
        {QStringLiteral("a1edit-previous.log (the run before)"), QStringLiteral("a1edit-previous.log"), fileBody(logs + "/a1edit-previous.log")},
    };
    const machinebench::Result bench = machinebench::stored();
    const QByteArray benchLine = bench.valid() ? QStringLiteral("First-start benchmark: 1080p H.264 %1 fps, HEVC %2 fps (software)\n")
                                                     .arg(qRound(bench.h264Fps)).arg(qRound(bench.hevcFps)).toUtf8()
                                               : QByteArray("First-start benchmark: not run yet\n");
    const QByteArray summary = systemReport().toUtf8() + "\nMachine class: " + machineClass().toUtf8() + "\n" + benchLine;
#if __has_include(<QtCore/private/qzipwriter_p.h>)
    if (path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        {
            QZipWriter zip(&buffer);
            zip.setCompressionPolicy(QZipWriter::AutoCompress); zip.addFile(QStringLiteral("system-report.txt"), summary);
            for (const Part &part : parts)
                if (!part.body.isEmpty()) zip.addFile(part.name, part.body);
            zip.close();
            if (zip.status() != QZipWriter::NoError) return false;
        }
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(buffer.data()) != buffer.data().size()) return false;
        return out.commit();
    }
#endif
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) return false;
    out.write(summary);
    for (const Part &part : parts) {
        out.write("\n==== " + part.title.toUtf8() + " ====\n"); out.write(part.body.isEmpty() ? QByteArray("(nothing)\n") : part.body);
        if (!part.body.endsWith('\n')) out.write("\n");
    }
    return out.commit();
}

QVariantList Settings::gpuChoices() const {
    QVariantList choices{QVariantMap{{"id", QString()}, {"label", tr("Automatic")}}};
    for (const gpuinfo::Adapter &adapter : gpuinfo::adapters()) {
        if (adapter.software) continue;
        const QString id = QStringLiteral("%1:%2").arg(adapter.vendorId, 4, 16, QLatin1Char('0')).arg(adapter.deviceId, 4, 16, QLatin1Char('0'));
        choices.append(QVariantMap{{"id", id}, {"label", adapter.name.isEmpty() ? adapter.vendorName() : adapter.name}});
    }
    return choices;
}

bool Settings::onBattery() {
#if defined(Q_OS_LINUX)
    const QDir supplies(QStringLiteral("/sys/class/power_supply"));
    for (const QString &name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile type(supplies.filePath(name + "/type"));
        if (!type.open(QIODevice::ReadOnly) || type.readAll().trimmed() != "Battery") continue;
        QFile scope(supplies.filePath(name + "/scope"));
        if (scope.open(QIODevice::ReadOnly) && scope.readAll().trimmed() == "Device") continue;
        QFile status(supplies.filePath(name + "/status"));
        if (status.open(QIODevice::ReadOnly) && status.readAll().trimmed() == "Discharging") return true;
    }
    return false;
#elif defined(Q_OS_WIN)
    SYSTEM_POWER_STATUS power{};
    return GetSystemPowerStatus(&power) && power.ACLineStatus == 0;
#elif defined(Q_OS_MACOS)
    bool battery = false;
    if (CFTypeRef info = IOPSCopyPowerSourcesInfo()) {
        if (CFStringRef type = IOPSGetProvidingPowerSourceType(info)) battery = CFStringCompare(type, CFSTR(kIOPMBatteryPowerKey), 0) == kCFCompareEqualTo;
        CFRelease(info);
    }
    return battery;
#else
    return false;
#endif
}

namespace {
std::atomic<double> g_availableGb{-1};
std::atomic<bool> g_memoryPressure{false};
}

void Settings::setMemoryState(double availableGb, bool pressure) { g_availableGb = availableGb; g_memoryPressure = pressure; }

qint64 Settings::memoryBudget(qint64 most) {
    double available = g_availableGb.load();
    if (available < 0) { const double installed = installedRamGb(); available = qMax(1.0, installed - defaultReservedGb(installed)); }
    double share = std::clamp(available / 12.0, 0.25, 1.0);
    if (g_memoryPressure.load()) share *= 0.5;
    return qint64(double(most) * share);
}

bool Settings::isRotational(const QString &path) {
    static QMutex mutex;
    static QHash<QString, bool> known;
    if (!qEnvironmentVariableIsEmpty("A1EDIT_ROTATIONAL")) return qEnvironmentVariableIntValue("A1EDIT_ROTATIONAL") != 0;
    const QString volume = QStorageInfo(path).rootPath();
    if (volume.isEmpty()) return false;
    {
        QMutexLocker lock(&mutex);
        if (const auto it = known.constFind(volume); it != known.constEnd()) return *it;
    }
    const bool rotational = rotationalNow(path);
    QMutexLocker lock(&mutex);
    known.insert(volume, rotational);
    return rotational;
}

bool Settings::rotationalMedia() { return g_rotationalMedia.load(std::memory_order_relaxed); }

bool Settings::noteMediaDisk(const QString &path) {
    if (rotationalMedia() || !isRotational(path)) return false;
    g_rotationalMedia = true; ioPool()->setMaxThreadCount(kIoThreadsRotational);
    qInfo().noquote() << "Media on a hard disk (" + QStorageInfo(path).rootPath() + "): two I/O threads, the longer audio buffer";
    return true;
}

double Settings::defaultReservedGb(double installedGb) { return std::round(std::clamp(installedGb * 0.35, 1.5, 4.0) * 2.0) / 2.0; }

double Settings::availableRamGb() const { return qMax(1.0, installedRamGb() - get("memoryReservedGb").toDouble()); }

QString Settings::findProgram(const QStringList &names) {
    for (const QString &name : names) {
        QString found = QStandardPaths::findExecutable(name, {QCoreApplication::applicationDirPath()});
        if (found.isEmpty()) found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty()) return found;
    }
    return {};
}

qint64 Settings::gpuMemoryMb(const QString &drmRoot, bool askNvidia) { return gpuMemoryMbNow(drmRoot, askNvidia); }

qint64 Settings::gpuMemoryMbNow(const QString &drmRoot, bool askNvidia) {
    const bool machine = drmRoot == QLatin1String("/sys/class/drm") && askNvidia;
    if (machine) return gpuinfo::drawing().usableMb();
    qint64 best = -1;
    for (const gpuinfo::Adapter &adapter : gpuinfo::readDrm(drmRoot, askNvidia, 0))
        if (!adapter.software) best = std::max(best, adapter.usableMb());
    return best;
}

QVariantMap Settings::gpuMemoryIssue(qint64 mb) {
    if (mb < 0) return {};
    const QString gb = QString::number(mb / 1024.0, 'f', 1);
    if (mb < 2048)
        return {{"id", "gpu-memory-minimum"}, {"title", tr("GPU memory below the minimum: %1 GB").arg(gb)},
                {"detail", tr("A1Edit needs 2 GB of GPU memory; effects, scaling and exports may fall back to the CPU or fail. "
                              "Use proxies and a lower playback resolution.")}};
    if (mb < 4096)
        return {{"id", "gpu-memory-4k"}, {"title", tr("Little GPU memory for 4K: %1 GB").arg(gb)},
                {"detail", tr("4 GB or more is recommended for 4K and HDR editing. HD works as it is.")}};
    return {};
}

QVariantMap Settings::gpuMemoryIssue(qint64 mb, bool integrated, double ramGb) {
    if (!integrated) return gpuMemoryIssue(mb);
    if (ramGb >= 8 && ramGb < 16)
        return {{"id", "gpu-integrated-4k"}, {"title", tr("Integrated graphics sharing %1 GB of memory").arg(ramGb, 0, 'f', 0)},
                {"detail", tr("HD editing works as it is. For 4K and HDR, use proxies or a lower playback resolution; 16 GB of memory or more is recommended.")}};
    return {};
}

QVariantMap Settings::osIssue(const QString &os, int major, int minor, int build) {
    QString minimum;
    if (os == "windows" && (major < 10 || (major == 10 && minor == 0 && build < 17763)))
        minimum = tr("Windows 10 version 1809");
    else if (os == "macos" && (major < 13 || (major == 13 && minor < 3)))
        minimum = tr("macOS 13.3 Ventura");
    else if (os == "linux" && (major < 5 || (major == 5 && minor < 4))) minimum = tr("Linux kernel 5.4");
    if (minimum.isEmpty()) return {};
    return {{"id", "os"}, {"title", tr("This system is older than A1Edit supports")},
            {"detail", tr("A1Edit needs %1 or later. It may still start, but drawing, playback, audio devices and updates aren't "
                          "tested here. Update the operating system.").arg(minimum)}};
}

QVariantMap Settings::systemSummary() {
    const gpuinfo::Adapter gpu = gpuinfo::drawing();
    QVariantMap summary{{"os", QSysInfo::prettyProductName()}, {"cpus", QThread::idealThreadCount()}, {"ramGb", installedRamGb()},
                        {"gpuMemoryMb", gpu.usableMb()}, {"gpuName", gpu.name}, {"gpuDriver", gpu.driver},
                        {"gpuIntegrated", gpu.integrated}, {"gpus", gpuinfo::toVariant()}};
    const QVariantMap facts = systemFacts();
    for (auto it = facts.cbegin(); it != facts.cend(); ++it) summary.insert(it.key(), it.value());
    return summary;
}

namespace {
QMutex g_factsMutex;
QVariantMap g_facts;
}

void Settings::setSystemFact(const QString &key, const QString &value) { QMutexLocker locker(&g_factsMutex); g_facts.insert(key, value); }

QVariantMap Settings::systemFacts() { QMutexLocker locker(&g_factsMutex); return g_facts; }

void Settings::retryGpu() { gpuguard::clearBlocks(); }

QStringList Settings::gpuBlockedSteps() { return gpuguard::blockedSteps(); }

QString Settings::systemReport() {
    const QVariantMap summary = systemSummary();
    QStringList lines;
    lines << QStringLiteral("A1Edit %1").arg(QCoreApplication::applicationVersion());
    lines << QStringLiteral("System: %1 (%2)").arg(summary.value("os").toString(), QSysInfo::currentCpuArchitecture());
    lines << QStringLiteral("CPU threads: %1").arg(summary.value("cpus").toInt());
    lines << QStringLiteral("RAM: %1 GB").arg(summary.value("ramGb").toDouble(), 0, 'f', 1);
    for (const gpuinfo::Adapter &adapter : gpuinfo::adapters()) lines << QStringLiteral("GPU: ") + adapter.describe();
    if (gpuinfo::drawingKnown()) lines << QStringLiteral("Drawing on: ") + gpuinfo::drawing().name;
    for (const char *key : {"interface", "decode", "export"})
        if (summary.contains(QLatin1String(key)))
            lines << QString::fromLatin1(key).replace(0, 1, QChar(QLatin1Char(key[0])).toUpper()) + QStringLiteral(": ") + summary.value(QLatin1String(key)).toString();
    for (const QString &step : gpuguard::blockedSteps()) lines << QStringLiteral("GPU step turned off: ") + step;
    for (const QVariant &issue : compatibilityIssues(false)) lines << QStringLiteral("Issue: ") + issue.toMap().value("title").toString();
    return lines.join(QLatin1Char('\n'));
}

void Settings::checkCompatibility(bool always) {
    QPointer<Settings> self(this);
    const QStringList dismissed = get("generalCompatibilityDismissed").toStringList();
    const QString configuredCache = get(QStringLiteral("cacheDirectory")).toString().trimmed();
    const QString effectiveCache = configuredCache.isEmpty() ? cacheDirectory() : configuredCache;
    const bool customCache = !configuredCache.isEmpty();
    QThreadPool::globalInstance()->start([self, always, dismissed, effectiveCache, customCache] {
        QVariantList issues = compatibilityIssues(true, effectiveCache, customCache);
        if (!always) issues.removeIf([&](const QVariant &issue) { return dismissed.contains(issue.toMap().value("id").toString()); });
        const QVariantMap summary = always ? systemSummary() : QVariantMap();
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, issues, always, summary] {
            if (self) emit self->compatibilityChecked(issues, always, summary);
        });
    });
}

QVariantMap Settings::cacheDiskIssue(const QString &cachePath, bool accessible, bool valid, qint64 bytesAvailable, const QString &rootPath) {
    if (!accessible || !valid) {
        return QVariantMap{
            {"id", "cache-disk"}, {"title", tr("Media Cache location is unavailable")},
            {"detail", tr("The configured Media Cache folder (%1) cannot be accessed or its drive isn't mounted. Choose another Media Cache location in Preferences.").arg(cachePath)}
        };
    }
    if (bytesAvailable < qint64(5) * 1024 * 1024 * 1024) {
        const QString where = rootPath.isEmpty() ? cachePath : QStringLiteral("%1 (%2)").arg(rootPath, cachePath);
        return QVariantMap{
            {"id", "cache-disk"}, {"title", tr("Little free disk space for the media cache")},
            {"detail", tr("%1 GB free on %2. Previews and proxies need room; choose another Media Cache location.") .arg(bytesAvailable / 1e9, 0, 'f', 1).arg(where)}
        };
    }
    return {};
}

QVariantMap Settings::checkCacheDiskAt(const QString &target, bool customConfigured) {
    const QString effective = target.isEmpty() ? apppaths::writable(QStandardPaths::GenericCacheLocation) : target;
    QFileInfo info(effective);
    QString probePath = effective;
    bool accessible = info.exists() && info.isDir();
    if (!accessible && !customConfigured) {
        QDir().mkpath(effective);
        accessible = QFileInfo(effective).isDir();
    } else if (!accessible) {
        const QString parent = info.absolutePath();
        if (!parent.isEmpty() && parent != effective && QFileInfo(parent).isDir()
            && parent != QStringLiteral("/Volumes") && parent != QStringLiteral("/media") && parent != QStringLiteral("/mnt")) {
            const QStorageInfo parentStorage(parent);
            if (parentStorage.isValid() && parentStorage.isReady()) { accessible = true; probePath = parent; }
        }
    }
    if (!accessible) return cacheDiskIssue(effective, false, false, 0, {});
    const QStorageInfo cacheDisk(probePath);
    return cacheDiskIssue(effective, true, cacheDisk.isValid() && cacheDisk.isReady(), cacheDisk.bytesAvailable(), cacheDisk.rootPath());
}

QVariantMap Settings::checkCacheDisk() const {
    const QString configured = get(QStringLiteral("cacheDirectory")).toString().trimmed();
    return checkCacheDiskAt(configured.isEmpty() ? cacheDirectory() : configured, !configured.isEmpty());
}

QVariantList Settings::compatibilityIssues(bool audio, const QString &cachePath, bool customCache) {
    QVariantList issues;
    {
        const QOperatingSystemVersion v = QOperatingSystemVersion::current();
#if defined(Q_OS_WIN)
        const QVariantMap os = osIssue("windows", v.majorVersion(), v.minorVersion(), v.microVersion());
#elif defined(Q_OS_MACOS)
        const QVariantMap os = osIssue("macos", v.majorVersion(), v.minorVersion(), v.microVersion());
#else
        Q_UNUSED(v);
        const QStringList kernel = QSysInfo::kernelVersion().split(QRegularExpression("[.-]"));
        const QVariantMap os = osIssue(QSysInfo::kernelType(), kernel.value(0).toInt(), kernel.value(1).toInt(), kernel.value(2).toInt());
#endif
        if (!os.isEmpty()) issues.append(os);
    }
    const gpuinfo::Adapter adapter = gpuinfo::drawing();
    if (const QVariantMap gpu = gpuMemoryIssue(adapter.usableMb(), adapter.integrated, installedRamGb()); !gpu.isEmpty()) issues.append(gpu);
    if (findProgram({"ffmpeg"}).isEmpty())
        issues.append(QVariantMap{{"id", "ffmpeg"}, {"title", tr("ffmpeg isn't installed")},
                                  {"detail", tr("Proxies, ingest transcodes, render previews and some exports run the ffmpeg program. Install it from your package manager.")}});
    if (findProgram({"ffprobe"}).isEmpty() && !findProgram({"ffmpeg"}).isEmpty())
        issues.append(QVariantMap{{"id", "ffprobe"}, {"title", tr("ffprobe isn't installed")}, {"detail", tr("Some media details are read with ffprobe.")}});
    if (const machinebench::Result bench = machinebench::stored(); machinebench::slow(bench))
        issues.append(QVariantMap{{"id", "cpu-slow"}, {"title", tr("This processor decodes HD video slowly")},
                                  {"detail", tr("1080p in software: H.264 at %1 frames a second, HEVC at %2; playing 30 needs about twice that. Quarter-resolution playback and proxies keep it smooth.")
                                                 .arg(qRound(bench.h264Fps)).arg(qRound(bench.hevcFps))}});
    const double ram = installedRamGb();
    if (ram < 8)
        issues.append(QVariantMap{{"id", "ram"}, {"title", tr("Low memory: %1 GB").arg(ram, 0, 'f', 1)},
                                  {"detail", tr("8 GB or more is recommended for HD editing; 16 GB for 4K. Lower Memory > RAM reserved for other applications, or use proxies.")}});
    if (audio && QMediaDevices::defaultAudioOutput().isNull())
        issues.append(QVariantMap{{"id", "audio"}, {"title", tr("No audio output device")}, {"detail", tr("Playback will be silent. Check Preferences > Audio Hardware.")}});
    if (const QVariantMap disk = checkCacheDiskAt(cachePath, customCache); !disk.isEmpty()) issues.append(disk);
    return issues;
}

bool Settings::openSoundSettings() {
    const QList<QStringList> candidates{{"pavucontrol"}, {"pwvucontrol"}, {"helvum"},
                                        {"gnome-control-center", "sound"}, {"systemsettings", "kcm_pulseaudio"}, {"xfce4-pulseaudio-plugin"}};
    for (const QStringList &command : candidates)
        if (!findProgram({command.first()}).isEmpty() && QProcess::startDetached(command.first(), command.mid(1))) return true;
    return false;
}

int Settings::deleteCacheFiles(bool unusedOnly, const QStringList &keep) { return deleteCacheFilesIn(cacheDirectory(), unusedOnly, keep); }

bool Settings::deleteCacheFilesLater(bool unusedOnly, const QStringList &keep) {
    QPointer<Settings> self(this);
    ioPool()->start([self, directory = cacheDirectory(), unusedOnly, keep] {
        const int count = deleteCacheFilesIn(directory, unusedOnly, keep);
        QMetaObject::invokeMethod(qApp, [self, count] {
            if (self) emit self->cacheFilesDeleted(count);
        }, Qt::QueuedConnection);
    });
    return true;
}

int Settings::deleteCacheFilesIn(const QString &directory, bool unusedOnly, const QStringList &keep) {
    const auto cacheDirectory = [&directory] { return directory; };
    if (!unusedOnly) {
        int count = 0;
        for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("thumbnails"), QStringLiteral("analysis"), QStringLiteral("conformed")}) {
            QDirIterator it(cacheDirectory() + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                if (QFile::remove(it.next())) ++count;
        }
        return count;
    }
    QSet<QString> used;
    for (const QString &path : keep) used.insert(QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(24)));
    int count = 0;
    for (const QString &sub : {QStringLiteral("waveforms"), QStringLiteral("analysis"), QStringLiteral("conformed")}) {
        QDirIterator it(cacheDirectory() + "/" + sub, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QFileInfo file = it.nextFileInfo();
            if (!used.contains(file.completeBaseName().left(24)) && QFile::remove(file.absoluteFilePath())) ++count;
        }
    }
    return count;
}

bool Settings::openInNewWindow(const QString &path) { return QProcess::startDetached(QCoreApplication::applicationFilePath(), {path}); }

QVariant Settings::readJsonFile(const QString &path) const {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return {};
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError) return {};
    return document.toVariant();
}

bool Settings::writeJsonFile(const QString &path, const QVariant &value) const {
    QVariant plain = value;
    if (plain.canConvert<QJSValue>()) plain = plain.value<QJSValue>().toVariant();
    const QJsonDocument document = QJsonDocument::fromVariant(plain);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(document.toJson()) >= 0 && file.commit();
}
