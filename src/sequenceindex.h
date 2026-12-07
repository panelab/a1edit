#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QPointer>
#include <QVariantMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

struct TimelineState;
class Timeline;

// Premiere 26's Sequence Index panel: every clip of the open sequence as a
// table row, searched, filtered and sorted, and exported as CSV. Rows are
// built in one pass over the clips and filtered and sorted here, so the
// panel only shows what comes back.
namespace seqindex {

struct Row {
    int id = 0;
    QString name;
    int track = -1;
    QString trackName;
    QString type;      // "video", "audio", "graphic", "nested", "adjustment", "still", "synthetic"
    QString labelKind; // for the default label color: video, audio, movie, title, sequence, adjustment, still
    int label = -1;    // the clip's own label, -1 for its kind's default
    qint64 start = 0, end = 0, duration = 0, sourceIn = 0;
    int effects = 0;   // effects added (not Motion, Opacity, Volume...)
    QStringList effectNames;
    bool transition = false;
    bool offline = false;
    bool disabled = false;
    bool flash = false; // shorter than the flash frame threshold
    double speed = 1;
    // Timecode text, filled once per row by withText() (the costly part).
    QString startText, endText, durationText, sourceInText;
    QString status() const { return offline ? QStringLiteral("offline") : disabled ? QStringLiteral("disabled") : QStringLiteral("enabled"); }
    bool operator==(const Row &) const = default;
};

struct Query {
    QString search;      // matched against every column
    bool offline = false; // filters: only these (any that are on must all hold)
    bool flash = false;
    bool transitions = false;
    bool effects = false;
    int label = -1;      // only this label color (as shown, defaults included)
    QString type;        // "" any, else a Row::type
    QString status;      // "" any, else enabled, disabled or offline
    QString sortKey = QStringLiteral("start");
    bool descending = false;
    int flashFrames = 3; // clips shorter than this many frames are flash frames
    QHash<QString, int> labelDefaults; // labelKind -> default label index
    QStringList labelNames;            // label index -> name, for search and CSV
};

// Every clip of `state` as a row (no filtering), in timeline order.
QVector<Row> rows(const TimelineState &state, const std::function<bool(const QString &)> &isOffline, int flashFrames);
// The label a row shows: its own, else its kind's default.
int shownLabel(const Row &row, const Query &query);
// `all` narrowed by the query's search and filters, sorted by its column.
QVector<Row> query(const QVector<Row> &all, const Query &query, const TimelineState &state);
// The columns, in a fixed order the panel can rearrange: their keys.
QStringList columnKeys();
// One column's text for a row (timecodes in the sequence's display format).
QString cell(const Row &row, const QString &column, const Query &query, const TimelineState &state);
// Fills a row's timecode text once.
void withText(Row &row, const TimelineState &state);
// The rows as CSV with a header line, the given columns in that order.
QString csv(const QVector<Row> &rows, const QStringList &columns, const QStringList &headers, const Query &query, const TimelineState &state);

} // namespace seqindex

// The Sequence Index panel's rows as a list model: refresh() runs the query
// (rows, filters, sort) and resets the model; a row's text is made only
// when the ListView asks for it, so a long sequence costs the visible rows,
// not every row. QML: SequenceIndexModel { timeline: timeline }.
class SequenceIndexModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QObject *timeline READ timelineObject WRITE setTimeline NOTIFY timelineChanged)
    Q_PROPERTY(int count READ count NOTIFY refreshed)
    Q_PROPERTY(int total READ total NOTIFY refreshed)
    Q_PROPERTY(int flash READ flash NOTIFY refreshed)
    Q_PROPERTY(int offline READ offlineCount NOTIFY refreshed)

public:
    enum Roles { IdRole = Qt::UserRole + 1, NameRole, TrackNameRole, TypeRole, LabelRole, StartRole, EndRole, DurationRole,
                 StartTextRole, EndTextRole, DurationTextRole, SourceInTextRole, LabelNameRole, EffectsRole, EffectsTextRole,
                 TransitionRole, SpeedTextRole, StatusRole, FlashRole };
    explicit SequenceIndexModel(QObject *parent = nullptr);

    QObject *timelineObject() const;
    void setTimeline(QObject *timeline);
    int count() const { return int(m_rows.size()); }
    int total() const { return m_total; }
    int flash() const { return m_flash; }
    int offlineCount() const { return m_offline; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Runs `query` (Timeline::sequenceIndex's keys) and shows the result.
    Q_INVOKABLE void refresh(const QVariantMap &query);
    // Row `i` as a map ({id, start, ...}) for clicks; empty out of range.
    Q_INVOKABLE QVariantMap get(int i) const;
    Q_INVOKABLE int indexOfId(int id) const;

signals:
    void timelineChanged();
    void refreshed();

private:
    QPointer<Timeline> m_timeline;
    mutable QVector<seqindex::Row> m_rows; // text filled in as rows are shown
    QHash<int, int> m_rowOfId; // row id -> index, made in refresh()
    seqindex::Query m_query;
    int m_total = 0, m_flash = 0, m_offline = 0;
};

namespace seqindex {
// Timeline's query parsing, shared with the model.
Query parse(const QVariantMap &map);
}
