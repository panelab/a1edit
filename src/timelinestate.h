#pragma once
#include <QRectF>
#include <QSizeF>
#include <functional>
#include <limits>
#include "effects.h"
#include "sequencesettings.h"
#include <QHash>
#include <QMutex>
#include <memory>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariant>
#include <QVector>
struct MediaInfo;
struct Send {
    int target = -1;
    double level = 0;
    bool preFader = false;
    bool operator==(const Send &) const = default;
};
struct Track {
    int uid = 0;
    bool video = true;
    bool hidden = false;
    bool muted = false;
    bool solo = false;
    bool description = false;
    bool locked = false;
    bool syncLock = true;
    bool styleOmit = false;
    QString keyframes;
    double volume = 0;
    double pan = 0;
    QString name;
    int height = 0;
    QVector<Effect> effects;
    Param volumeAuto; Param panAuto;
    QString automation = "read";
    QStringList safe;
    QString kind;
    double surroundY = 100;
    double center = 0;
    double lfe = -96;
    QVector<int> routes;
    int output = -1;
    QVector<Send> sends;
    QString frozen;
    double volumeAt(double frame) const { return automation != "off" && volumeAuto.animated() ? volumeAuto.at(frame) : volume; }
    double panAt(double frame) const { return automation != "off" && panAuto.animated() ? panAuto.at(frame) : pan; }
    bool operator==(const Track &) const = default;
};
struct Marker {
    qint64 frame = 0;
    qint64 duration = 0;
    QString name;
    QString comment;
    int color = 0;
    QString type;
    QString url;
    QString target;
    int id = 0;
    bool operator==(const Marker &o) const {
        return frame == o.frame && duration == o.duration && name == o.name && comment == o.comment && color == o.color
               && type == o.type && url == o.url && target == o.target;
    }
};
struct Caption {
    int id = 0;
    qint64 start = 0;
    qint64 duration = 0;
    QString text;
    int track = 0;
    int style = 0;
    QJsonArray words;
    QString place;
    qint64 end() const { return start + duration; }
    bool operator==(const Caption &) const = default;
};
struct CaptionStyle {
    int id = 0;
    QString name;
    QString font = "Noto Sans";
    double size = 4.5;
    bool bold = false;
    bool italic = false;
    QString color = "#ffffff";
    QString background = "#000000";
    double backgroundOpacity = 75;
    QString outlineColor = "#000000";
    double outline = 0;
    QString align = "Center";
    QString position = "Bottom";
    double margin = 7;
    QString animation = "none";
    QString highlight = "#ffd23f";
    QStringList keywords;
    bool autoEmphasis = false;
    double emphasisScale = 1.25;
    QString emphasisColor = "#ff5c5c";
    bool uppercase = false;
    bool operator==(const CaptionStyle &) const = default;
};
struct CaptionTrack {
    QString name;
    int style = 0;
    QString format = "subtitle";
    QString stream;
    bool shown = false;
    bool operator==(const CaptionTrack &) const = default;
};
struct CaptionFormat {
    int maxChars = 0;
    int maxLines = 0;
    QString sidecar;
    QStringList streams;
};
CaptionFormat captionFormat(const QString &format);
bool isCaptionStandard(const QString &format);
QRectF captionSafeArea(const QString &format, QSizeF frame);
struct Clip {
    int id = 0;
    QString kind = "media";
    QString path;
    int sequenceId = 0;
    QString name;
    int track = 0;
    qint64 start = 0;
    qint64 duration = 0;
    qint64 in = 0;
    qint64 sourceUs = -1;
    double speed = 1;
    bool reverse = false;
    double headSec = -1, tailSec = -1;
    bool maintainPitch = false;
    int stretchQuality = 0;
    int stretchMode = 0;
    int stretchAlgorithm() const { return stretchMode == 3 ? (soundType == QLatin1String("dialogue") ? 1 : 0) : stretchMode; }
    QString soundType;
    bool ignoreTranscript = false;
    int channels = 0;
    static constexpr int PickChannel = 16;
    static constexpr int Surround51 = 5;
    static constexpr int PairChannel = 64;
    int sourceChannels = 0;
    int layout() const {
        if (channels == Surround51 && sourceChannels >= 6) return 6;
        if (channels >= PairChannel) return 2;
        if ((channels >= 1 && channels <= 3) || channels >= PickChannel) return 1;
        return sourceChannels > 0 ? sourceChannels : 2;
    }
    int interpolation = 0;
    int fieldMode = 0;
    bool reverseFields = false;
    int angle = 0;
    double holdAt = -1;
    bool holdFilters = false;
    int fit = -1;
    QVariantMap colorClip;
    bool video = true;
    int link = 0;
    int group = 0;
    int label = -1;
    bool enabled = true;
    QVector<Effect> effects;
    QVector<Marker> markers;
    qint64 transIn = 0;
    qint64 transOut = 0;
    QString transInType = "dissolve";
    QString transOutType = "dissolve";
    QVariantMap transInSettings;
    QVariantMap transOutSettings;
    QVariantMap item;
    qint64 end() const { return start + duration; }
    double sourceAt(double frame) const;
    double frameAt(double sourceTime) const;
    std::pair<double, double> audioEdges(double fps) const;
    const Param *remap() const;
    double responsiveFrames(double framesIn) const;
    const Effect *effect(const QString &type) const;
    Effect *effect(const QString &type);
    double param(const QString &type, const QString &key, double sourceTime, double fallback) const;
    bool operator==(const Clip &) const = default;
};
qint64 transitionLead(const Clip &clip, bool head);
struct TimelineState {
    qint64 startTimecode = 0;
    int fpsNum = 30;
    int fpsDen = 1;
    int width = 1920;
    int height = 1080;
    static constexpr int defaultSampleRate = 48000;
    int sampleRate() const;
    QVector<Track> tracks;
    QVector<Clip> clips;
    QVector<Marker> markers;
    QVector<Caption> captions;
    QVector<Track> submixes;
    static constexpr int kSubmixBase = 1000;
    Track *bus(int id);
    const Track *bus(int id) const;
    bool showCaptions = true;
    QVector<CaptionTrack> captionTracks;
    int activeCaptionTrack = 0;
    QVector<CaptionStyle> captionStyles;
    struct TextStyle {
        int id = 0;
        QString name;
        Effect look;
        bool operator==(const TextStyle &) const = default;
    };
    QVector<TextStyle> textStyles;
    QHash<QString, QVector<Effect>> masterEffects;
    static std::function<QVariantList(const QString &path)> mediaMarkers;
    const Clip &withMasterEffects(const Clip &stored, Clip &scratch) const;
    const Clip &withMasterOnly(const Clip &stored, Clip &scratch) const;
    static constexpr int kStyleClip = 1 << 30;
    static constexpr int kStyleTrack = -100;
    static Clip makeStyleClip();
    Clip style = makeStyleClip();
    struct ColorGroup {
        Clip op;
        QVector<int> members;
        bool operator==(const ColorGroup &) const = default;
    };
    QVector<ColorGroup> colorGroups;
    static constexpr int kGroupClipBase = kStyleClip + 4096;
    static bool isGroupClip(int id) { return id >= kGroupClipBase && id < kGroupClipBase + 1000000; }
    ColorGroup *colorGroup(int id);
    const ColorGroup *colorGroup(int id) const;
    QVector<Effect> groupEffectsFor(int id) const;
    bool hasStyle() const;
    TimelineState styled() const;
    const CaptionStyle &captionStyleFor(const Caption &caption) const;
    const CaptionStyle *findCaptionStyle(int id) const;
    void ensureCaptionTrack();
    int addCaption(qint64 start, qint64 duration, const QString &text);
    void placeCaption(int id, qint64 start, qint64 duration, const QString &text);
    bool setCaption(int id, qint64 start, qint64 duration, const QString &text);
    bool removeCaption(int id);
    const Caption *captionAt(qint64 frame) const;
    QVector<const Caption *> captionsShownAt(qint64 frame) const;
    QString toSrt() const;
    int addSrt(const QString &srt, qint64 shift = 0, qint64 from = std::numeric_limits<qint64>::min(), qint64 to = std::numeric_limits<qint64>::max());
    qint64 inPoint = -1;
    qint64 outPoint = -1;
    qint64 workIn = -1;
    qint64 workOut = -1;
    double masterVolume = 0;
    Param masterAuto;
    QString masterAutomation = "read";
    bool masterSafe = false;
    static constexpr int kMasterBus = -2;
    double masterAt(double frame) const { return masterAutomation != "off" && masterAuto.animated() ? masterAuto.at(frame) : masterVolume; }
    int nextId = 1;
    int nextLink = 1;
    bool formatSet = false;
    bool dropFrame = true;
    bool multicam = false;
    SequenceSettings settings;
    bool usesDropFrame() const;
    qint64 framesFromTimecode(qint64 hours, qint64 minutes, qint64 seconds, qint64 frames) const;
    static TimelineState makeDefault(int videoTracks = 3, int audioTracks = 3);
    struct EditOptions {
        bool rippleMarkers = false;
        bool shiftOverlapping = false;
        bool addEdits = false;
        QString videoTransition = "dissolve";
        QString audioTransition = "crossfade";
    };
    static EditOptions &editOptions();
    struct DisplayOptions {
        QString video = "timecode";
        int frameStart = 0;
        QString audio = "samples";
    };
    static DisplayOptions &displayOptions();
    double fps() const { return double(fpsNum) / fpsDen; }
    qint64 framesToUs(qint64 frames) const;
    qint64 usToFrames(qint64 us) const;
    double usToFramesF(double us) const;
    qint64 framesToSamples(qint64 frames) const;
    double samplesToFrames(double samples) const;
    qint64 sourceFrames(const Clip &clip) const;
    qint64 roomBefore(const Clip &clip) const;
    qint64 roomAfter(const Clip &clip) const;
    qint64 duration() const;
    QString timecode(qint64 frame) const;
    QString displayTime(qint64 frame, qint64 timecodeStart = 0) const;
    qint64 timecodeNumber(qint64 frame) const;
    qint64 parseDisplay(const QString &text, qint64 timecodeStart = 0) const;
    int indexOf(int id) const;
    Clip *find(int id);
    const Clip *find(int id) const;
    QList<int> withLinked(const QList<int> &ids) const;
    std::function<const Clip *(int)> finder(qsizetype lookups) const;
    QVector<int> clipsOnTrack(int track) const;
    const Clip *clipAt(int track, qint64 frame) const;
    const Clip *adjacentBefore(const Clip &clip) const;
    const Clip *adjacentAfter(const Clip &clip) const;
    QVector<int> displayOrder() const;
    int displayRow(int track) const;
    QString trackName(int track) const;
    QString trackLabel(int track) const;
    int trackNumber(int track) const;
    int trackOfKind(bool video, int number) const;
    bool validTrack(int track) const { return track >= 0 && track < tracks.size(); }
    bool editable(int track) const { return track == kStyleTrack || (validTrack(track) && !tracks[track].locked && tracks[track].frozen.isEmpty()); }
    void adoptFormat(const MediaInfo &info); void setFormat(int width, int height, int fpsNum, int fpsDen);
    void clearRange(int track, qint64 from, qint64 to, const QSet<int> &keep = {}, QHash<int, int> *links = nullptr);
    void openGap(qint64 at, qint64 length, const QSet<int> &receivers = {}); void rippleMarkers(qint64 from, qint64 delta);
    void rippleTime(qint64 from, qint64 delta);
    static void moveSourceTime(Clip &clip, double delta);
    bool isThroughEdit(const Clip &left, const Clip &right) const;
    bool joinThroughEdits(const QList<int> &ids);
    static bool kindAccepts(const QString &kind, int layout);
    static QString kindFor(int layout);
    bool accepts(int track, const Clip &clip) const;
    int compatibleAudioTrack(int preferred, int layout, qint64 from, qint64 to) const;
    bool addTracks(bool video, int count, int after, const QString &kind = {});
    bool deleteTracks(const QList<int> &list);
    bool setWorkArea(qint64 in, qint64 out);
    QList<int> place(const MediaInfo &info, qint64 inUs, qint64 outUs, qint64 at, int videoTrack, int audioTrack,
                     bool insert, bool wantVideo = true, bool wantAudio = true, double stillSeconds = 5);
    int placeTitle(qint64 at, int track, qint64 length, const QString &text);
    QList<int> placeSynthetic(const QString &kind, qint64 at, int videoTrack, int audioTrack, qint64 length, const QVariantMap &item = {});
    bool slideLimits(int id, qint64 *low, qint64 *high) const;
    bool rollLimits(int id, bool head, qint64 *low, qint64 *high) const;
    bool slide(int id, qint64 delta);
    bool rateStretch(int id, bool head, qint64 delta);
    bool setLevel(const QList<int> &ids, double db, bool relative);
    bool move(const QList<int> &ids, qint64 frames, int rows, bool mirror = false);
    bool trim(int id, bool head, qint64 delta, bool ripple);
    bool roll(int id, bool head, qint64 delta);
    bool slip(const QList<int> &ids, qint64 delta);
    bool nudge(const QList<int> &ids, qint64 frames);
    QList<int> split(const QList<int> &ids, qint64 frame);
    bool remove(const QList<int> &ids, bool ripple);
    bool lift(qint64 from, qint64 to, bool extract);
    bool setSpeed(const QList<int> &ids, double speed, bool reverse, bool ripple);
    bool setTransition(int id, bool head, qint64 frames, const QString &type = {});
    bool setTransitionSetting(int id, bool head, const QString &key, const QVariant &value);
    bool link(const QList<int> &ids, bool linked);
    bool group(const QList<int> &ids, bool grouped);
    QList<int> withGroups(const QList<int> &ids) const;
    QVector<QPair<qint64, qint64>> gaps() const;
    bool closeGaps(qint64 from = 0, qint64 to = -1);
    bool addTrack(bool video);
    bool removeTrack(int track);
    bool setTrackFlag(int track, const QString &flag, const QVariant &value);
    bool toggleMarker(qint64 frame);
    bool setMarker(qint64 frame, const Marker &marker);
    bool removeMarker(qint64 frame);
    int markerAt(qint64 frame) const;
    void assignMarkerIds(); void assignTrackIds(); void applyRove(const TimelineState &before);
    bool setInOut(qint64 in, qint64 out);
    QList<int> paste(const QVector<Clip> &clips, qint64 at, bool insert);
    bool addEffect(int id, const QString &type);
    bool removeEffect(int id, int index);
    bool moveEffect(int id, int index, int to);
    bool setEffectEnabled(int id, int index, bool enabled);
    bool setParam(int id, int index, const QString &key, double value, double keyTime);
    bool setAnimated(int id, int index, const QString &key, bool animated, double keyTime);
    bool toggleKey(int id, int index, const QString &key, double keyTime);
    bool setString(int id, int index, const QString &key, const QString &value);
    bool moveKey(int id, int index, const QString &key, double fromTime, double toTime, double value);
    bool setKeyInterpolation(int id, int index, const QString &key, double time, int interpolation);
    bool setClipValue(int id, const QString &key, const QVariant &value);
    qint64 snap(qint64 frame, qint64 threshold, const QSet<int> &exclude, qint64 playhead, bool *snapped = nullptr) const;
    qint64 nextEdit(qint64 frame) const;
    bool nearestTrackEdge(int track, qint64 frame, qint64 *edge, int *outgoing, int *incoming) const;
    qint64 previousEdit(qint64 frame) const;
    QJsonObject toJson() const;
    static TimelineState fromJson(const QJsonObject &json, QString *error = nullptr);
    void sanitize();
    bool operator==(const TimelineState &) const = default;
private:
    struct RowIndex {
        const Clip *data = nullptr;
        qsizetype size = -1;
        QHash<int, int> rows;
        int scans = 0;
        bool operator==(const RowIndex &) const { return true; }
        RowIndex() = default;
        RowIndex(const RowIndex &) {}
        RowIndex &operator=(const RowIndex &other) {
            if (this != &other) { data = nullptr; size = -1; rows.clear(); scans = 0; }
            return *this;
        }
    };
    RowIndex m_rowIndex;
    int rowOf(int id);
    struct SpanIndex {
        struct Span { qint64 start, end; int row; };
        QVector<Clip> clips;
        QHash<int, QVector<Span>> byStart;
        QHash<int, QVector<Span>> byEnd;
        QHash<int, qint64> longest;
        QVector<qint64> edges;
        QVector<std::pair<qint64, int>> edgeRows;
    };
    struct SpanCache {
        mutable QMutex mutex; mutable std::shared_ptr<const SpanIndex> index; mutable const Clip *seenData = nullptr; mutable qsizetype seenSize = -1;
        mutable int scans = 0;
        bool operator==(const SpanCache &) const { return true; }
        SpanCache() = default;
        SpanCache(const SpanCache &) {}
        SpanCache &operator=(const SpanCache &) { QMutexLocker lock(&mutex); index.reset(); seenData = nullptr; seenSize = -1; scans = 0; return *this; }
    };
    SpanCache m_spans;
    std::shared_ptr<const SpanIndex> spans() const;
};
struct SequenceSet {
    int root = 0;
    QHash<int, TimelineState> sequences;
    const TimelineState *find(int id) const { const auto it = sequences.find(id); return it == sequences.end() ? nullptr : &it.value(); }
};
QJsonObject effectToJson(const Effect &effect);
QJsonObject captionToJson(const Caption &caption);
QJsonObject captionStyleToJson(const CaptionStyle &style);
CaptionStyle captionStyleFromJson(const QJsonObject &json);
QJsonArray captionTracksToJson(const TimelineState &state);
QJsonArray captionStylesToJson(const TimelineState &state);
void captionsFromJson(TimelineState &state, const QJsonObject &json);
Effect effectFromJson(const QJsonObject &json);
