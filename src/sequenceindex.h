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
namespace seqindex {
struct Row {
    int id = 0;
    QString name;
    int track = -1;
    QString trackName;
    QString type;
    QString labelKind;
    int label = -1;
    qint64 start = 0, end = 0, duration = 0, sourceIn = 0;
    int effects = 0;
    QStringList effectNames;
    bool transition = false;
    bool offline = false;
    bool disabled = false;
    bool flash = false;
    double speed = 1;
    QString startText, endText, durationText, sourceInText;
    QString status() const { return offline ? QStringLiteral("offline") : disabled ? QStringLiteral("disabled") : QStringLiteral("enabled"); }
    bool operator==(const Row &) const = default;
};
struct Query {
    QString search;
    bool offline = false;
    bool flash = false;
    bool transitions = false;
    bool effects = false;
    int label = -1;
    QString type;
    QString status;
    QString sortKey = QStringLiteral("start");
    bool descending = false;
    int flashFrames = 3;
    QHash<QString, int> labelDefaults;
    QStringList labelNames;
};
QVector<Row> rows(const TimelineState &state, const std::function<bool(const QString &)> &isOffline, int flashFrames);
int shownLabel(const Row &row, const Query &query);
QVector<Row> query(const QVector<Row> &all, const Query &query, const TimelineState &state);
QStringList columnKeys();
QString cell(const Row &row, const QString &column, const Query &query, const TimelineState &state);
void withText(Row &row, const TimelineState &state);
QString csv(const QVector<Row> &rows, const QStringList &columns, const QStringList &headers, const Query &query, const TimelineState &state);
}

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
    Q_INVOKABLE void refresh(const QVariantMap &query);
    Q_INVOKABLE QVariantMap get(int i) const;
    Q_INVOKABLE int indexOfId(int id) const;
signals:
    void timelineChanged(); void refreshed();
private:
    QPointer<Timeline> m_timeline;
    mutable QVector<seqindex::Row> m_rows;
    QHash<int, int> m_rowOfId;
    seqindex::Query m_query;
    int m_total = 0, m_flash = 0, m_offline = 0;
};
namespace seqindex {
Query parse(const QVariantMap &map);
}
