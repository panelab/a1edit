#include "sequenceindex.h"

#include "effects.h"
#include "timeline.h"
#include "timelinestate.h"

#include <QCollator>
#include <QFileInfo>
#include <algorithm>

namespace seqindex {

namespace {

QString typeOf(const Clip &clip)
{
    if (clip.kind == QLatin1String("title"))
        return QStringLiteral("graphic");
    if (clip.kind == QLatin1String("sequence"))
        return QStringLiteral("nested");
    if (clip.kind == QLatin1String("adjustment"))
        return QStringLiteral("adjustment");
    if (clip.kind != QLatin1String("media"))
        return QStringLiteral("synthetic");
    if (!clip.video)
        return QStringLiteral("audio");
    return clip.sourceUs < 0 ? QStringLiteral("still") : QStringLiteral("video");
}

// As TimelineClip.qml's labelKind, so the default label colors match the timeline.
QString labelKindOf(const Clip &clip)
{
    if (clip.kind == QLatin1String("title"))
        return QStringLiteral("title");
    if (clip.kind == QLatin1String("sequence"))
        return QStringLiteral("sequence");
    if (clip.kind == QLatin1String("adjustment"))
        return QStringLiteral("adjustment");
    if (clip.kind != QLatin1String("media"))
        return QStringLiteral("video");
    if (clip.sourceUs < 0)
        return QStringLiteral("still");
    if (!clip.video)
        return QStringLiteral("audio");
    return clip.link != 0 ? QStringLiteral("movie") : QStringLiteral("video");
}

bool numeric(const QString &key)
{
    static const QSet<QString> keys{"start", "end", "duration", "sourceIn", "effects", "speed", "track", "label"};
    return keys.contains(key);
}

double number(const Row &row, const QString &key, const Query &q)
{
    if (key == QLatin1String("start")) return double(row.start);
    if (key == QLatin1String("end")) return double(row.end);
    if (key == QLatin1String("duration")) return double(row.duration);
    if (key == QLatin1String("sourceIn")) return double(row.sourceIn);
    if (key == QLatin1String("effects")) return row.effects;
    if (key == QLatin1String("speed")) return row.speed;
    if (key == QLatin1String("track")) return row.track;
    if (key == QLatin1String("label")) return shownLabel(row, q);
    return 0;
}

} // namespace

QStringList columnKeys()
{
    return {"name", "track", "start", "end", "duration", "sourceIn", "type", "label", "effects", "transition", "speed", "status"};
}

QVector<Row> rows(const TimelineState &state, const std::function<bool(const QString &)> &isOffline, int flashFrames)
{
    QVector<Row> out;
    out.reserve(state.clips.size());
    // Each track's name once (trackName counts tracks and formats a string).
    QVector<QString> trackNames(state.tracks.size());
    for (int t = 0; t < trackNames.size(); ++t)
        trackNames[t] = state.trackName(t);
    for (const Clip &clip : state.clips) {
        Row row;
        row.id = clip.id;
        row.name = clip.name.isEmpty() ? clip.path.mid(clip.path.lastIndexOf(u'/') + 1) : clip.name;
        row.track = clip.track;
        row.trackName = clip.track >= 0 && clip.track < trackNames.size() ? trackNames[clip.track] : state.trackName(clip.track);
        row.type = typeOf(clip);
        row.labelKind = labelKindOf(clip);
        row.label = clip.label;
        row.start = clip.start;
        row.duration = clip.duration;
        row.end = clip.start + clip.duration;
        row.sourceIn = clip.in;
        row.speed = clip.reverse ? -clip.speed : clip.speed;
        for (const Effect &effect : clip.effects)
            if (const EffectDef *def = effects::find(effect.type); def && !def->intrinsic && !def->name.isEmpty()) {
                ++row.effects;
                row.effectNames.append(def->name);
            }
        row.transition = clip.transIn > 0 || clip.transOut > 0;
        row.offline = clip.kind == QLatin1String("media") && !clip.path.isEmpty() && isOffline && isOffline(clip.path);
        row.disabled = !clip.enabled;
        row.flash = clip.duration < flashFrames;
        out.append(row);
    }
    std::sort(out.begin(), out.end(), [](const Row &a, const Row &b) { return a.start != b.start ? a.start < b.start : a.track < b.track; });
    return out;
}

void withText(Row &row, const TimelineState &state)
{
    if (!row.startText.isEmpty())
        return;
    row.startText = state.displayTime(row.start);
    row.endText = state.displayTime(row.end);
    // A length isn't a point in the sequence: no Start Time (or Start at 1)
    // added (a 5 s clip read "01:00:05:00" with Start Time 01:00:00:00).
    const TimelineState::DisplayOptions &options = TimelineState::displayOptions();
    row.durationText = options.video == QLatin1String("frames") ? QString::number(row.duration)
                       : options.video.startsWith(QLatin1String("feet")) ? state.displayTime(row.duration)
                                                                         : state.timecode(row.duration);
    // A source time counts from the media, not from the sequence's Start Time.
    row.sourceInText = state.displayTime(row.sourceIn, -state.startTimecode);
}

int shownLabel(const Row &row, const Query &query)
{
    return row.label >= 0 ? row.label : query.labelDefaults.value(row.labelKind, -1);
}

QString cell(const Row &row, const QString &column, const Query &query, const TimelineState &state)
{
    if (column == QLatin1String("name")) return row.name;
    if (column == QLatin1String("track")) return row.trackName;
    if (column == QLatin1String("start")) return row.startText.isEmpty() ? state.displayTime(row.start) : row.startText;
    if (column == QLatin1String("end")) return row.endText.isEmpty() ? state.displayTime(row.end) : row.endText;
    if (column == QLatin1String("duration")) return row.durationText.isEmpty() ? state.displayTime(row.duration) : row.durationText;
    if (column == QLatin1String("sourceIn")) return row.sourceInText.isEmpty() ? state.displayTime(row.sourceIn) : row.sourceInText;
    if (column == QLatin1String("type")) return row.type;
    if (column == QLatin1String("label")) {
        const int label = shownLabel(row, query);
        return label >= 0 && label < query.labelNames.size() ? query.labelNames[label] : QString();
    }
    if (column == QLatin1String("effects")) return row.effectNames.join(QStringLiteral(", "));
    if (column == QLatin1String("transition")) return row.transition ? QStringLiteral("yes") : QString();
    if (column == QLatin1String("speed")) return QString::number(row.speed * 100, 'g', 4) + QLatin1Char('%');
    if (column == QLatin1String("status")) return row.status();
    return {};
}

QVector<Row> query(const QVector<Row> &all, const Query &q, const TimelineState &state)
{
    const QString needle = q.search.trimmed().toLower();
    const QStringList columns = columnKeys();
    QVector<Row> out;
    out.reserve(all.size());
    for (const Row &stored : all) {
        // The flash rule follows the query's threshold.
        const bool flash = stored.duration < q.flashFrames;
        if (q.offline && !stored.offline) continue;
        if (q.flash && !flash) continue;
        // Copied only once it's in the running (every row was copied first).
        Row row = stored;
        row.flash = flash;
        if (q.transitions && !row.transition) continue;
        if (q.effects && row.effects == 0) continue;
        if (q.label >= 0 && shownLabel(row, q) != q.label) continue;
        if (!q.type.isEmpty() && row.type != q.type) continue;
        if (!q.status.isEmpty() && row.status() != q.status) continue;
        if (!needle.isEmpty()) {
            // Text columns first; timecodes only for a search that could
            // be one (digits), since making them is the costly part.
            bool hit = row.name.contains(needle, Qt::CaseInsensitive) || row.trackName.contains(needle, Qt::CaseInsensitive)
                    || row.type.contains(needle, Qt::CaseInsensitive) || row.status().contains(needle, Qt::CaseInsensitive)
                    || std::any_of(row.effectNames.cbegin(), row.effectNames.cend(),
                                   [&needle](const QString &name) { return name.contains(needle, Qt::CaseInsensitive); })
                    || cell(row, QStringLiteral("label"), q, state).contains(needle, Qt::CaseInsensitive)
                    || (row.transition && QStringLiteral("yes").contains(needle));
            if (!hit && std::any_of(needle.begin(), needle.end(), [](QChar c) { return c.isDigit(); })) {
                withText(row, state);
                hit = row.startText.contains(needle) || row.endText.contains(needle) || row.durationText.contains(needle)
                   || row.sourceInText.contains(needle) || cell(row, QStringLiteral("speed"), q, state).contains(needle);
            }
            if (!hit) continue;
        }
        out.append(std::move(row));
    }
    const QString key = columns.contains(q.sortKey) ? q.sortKey : QStringLiteral("start");
    if (numeric(key)) {
        std::stable_sort(out.begin(), out.end(), [&](const Row &a, const Row &b) {
            const double x = number(a, key, q), y = number(b, key, q);
            return q.descending ? x > y : x < y;
        });
    } else {
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        // Each row's text once, not once per comparison.
        QVector<QPair<QString, int>> keyed;
        keyed.reserve(out.size());
        for (int i = 0; i < out.size(); ++i)
            keyed.append({cell(out[i], key, q, state), i});
        std::stable_sort(keyed.begin(), keyed.end(), [&](const QPair<QString, int> &a, const QPair<QString, int> &b) {
            const int c = collator.compare(a.first, b.first);
            return q.descending ? c > 0 : c < 0;
        });
        QVector<Row> sorted;
        sorted.reserve(out.size());
        for (const auto &k : keyed)
            sorted.append(std::move(out[k.second]));
        out = std::move(sorted);
    }
    return out;
}

QString csv(const QVector<Row> &rows, const QStringList &columns, const QStringList &headers, const Query &query, const TimelineState &state)
{
    auto quote = [](QString text) {
        if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"')) || text.contains(QLatin1Char('\n'))) {
            text.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            return QLatin1Char('"') + text + QLatin1Char('"');
        }
        return text;
    };
    QStringList lines;
    QStringList head;
    for (int i = 0; i < columns.size(); ++i)
        head.append(quote(i < headers.size() ? headers[i] : columns[i]));
    lines.append(head.join(QLatin1Char(',')));
    for (const Row &row : rows) {
        QStringList fields;
        for (const QString &column : columns)
            fields.append(quote(cell(row, column, query, state)));
        lines.append(fields.join(QLatin1Char(',')));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace seqindex

namespace seqindex {

Query parse(const QVariantMap &m)
{
    Query q;
    q.search = m.value("search").toString();
    q.offline = m.value("offline").toBool();
    q.flash = m.value("flash").toBool();
    q.transitions = m.value("transitions").toBool();
    q.effects = m.value("effects").toBool();
    q.label = m.value("label", -1).toInt();
    q.type = m.value("type").toString();
    q.status = m.value("status").toString();
    q.sortKey = m.value("sortKey", "start").toString();
    q.descending = m.value("descending").toBool();
    q.flashFrames = std::max(1, m.value("flashFrames", 3).toInt());
    const QVariantMap defaults = m.value("labelDefaults").toMap();
    for (auto it = defaults.cbegin(); it != defaults.cend(); ++it)
        q.labelDefaults.insert(it.key(), it.value().toInt());
    q.labelNames = m.value("labelNames").toStringList();
    return q;
}

} // namespace seqindex

using namespace seqindex;

SequenceIndexModel::SequenceIndexModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

QObject *SequenceIndexModel::timelineObject() const
{
    return m_timeline.data();
}

void SequenceIndexModel::setTimeline(QObject *timeline)
{
    auto *t = qobject_cast<Timeline *>(timeline);
    if (t == m_timeline)
        return;
    m_timeline = t;
    emit timelineChanged();
}

int SequenceIndexModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QHash<int, QByteArray> SequenceIndexModel::roleNames() const
{
    return {{IdRole, "clipId"}, {NameRole, "name"}, {TrackNameRole, "trackName"}, {TypeRole, "type"}, {LabelRole, "label"},
            {StartRole, "start"}, {EndRole, "end"}, {DurationRole, "duration"}, {StartTextRole, "startText"}, {EndTextRole, "endText"},
            {DurationTextRole, "durationText"}, {SourceInTextRole, "sourceInText"}, {LabelNameRole, "labelName"},
            {EffectsRole, "effects"}, {EffectsTextRole, "effectsText"}, {TransitionRole, "transition"}, {SpeedTextRole, "speedText"},
            {StatusRole, "status"}, {FlashRole, "flash"}};
}

QVariant SequenceIndexModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size() || !m_timeline)
        return {};
    Row &row = m_rows[index.row()];
    const TimelineState &state = m_timeline->state();
    switch (role) {
    case IdRole: return row.id;
    case NameRole: return row.name;
    case TrackNameRole: return row.trackName;
    case TypeRole: return row.type;
    case LabelRole: return shownLabel(row, m_query);
    case StartRole: return row.start;
    case EndRole: return row.end;
    case DurationRole: return row.duration;
    case StartTextRole: withText(row, state); return row.startText;
    case EndTextRole: withText(row, state); return row.endText;
    case DurationTextRole: withText(row, state); return row.durationText;
    case SourceInTextRole: withText(row, state); return row.sourceInText;
    case LabelNameRole: return cell(row, QStringLiteral("label"), m_query, state);
    case EffectsRole: return row.effects;
    case EffectsTextRole: return row.effectNames.join(QStringLiteral(", "));
    case TransitionRole: return row.transition;
    case SpeedTextRole: return cell(row, QStringLiteral("speed"), m_query, state);
    case StatusRole: return row.status();
    case FlashRole: return row.flash;
    }
    return {};
}

void SequenceIndexModel::refresh(const QVariantMap &queryMap)
{
    m_query = parse(queryMap);
    QVector<Row> rows;
    m_total = m_flash = m_offline = 0;
    if (m_timeline) {
        const QVector<Row> all = m_timeline->indexRows(m_query.flashFrames);
        for (const Row &row : all) {
            m_flash += row.flash;
            m_offline += row.offline;
        }
        m_total = int(all.size());
        rows = query(all, m_query, m_timeline->state());
    }
    // The same clips in the same order (most edits: a trim, a rename, a
    // label): only the rows that changed are announced, so the delegates,
    // the scroll position and the selection stay. Otherwise a reset.
    bool sameOrder = rows.size() == m_rows.size();
    for (int i = 0; sameOrder && i < rows.size(); ++i)
        sameOrder = rows[i].id == m_rows[i].id;
    if (sameOrder) {
        for (int i = 0; i < rows.size(); ++i)
            if (!(rows[i] == m_rows[i])) {
                m_rows[i] = rows[i];
                emit dataChanged(index(i), index(i));
            }
        emit refreshed();
        return;
    }
    beginResetModel();
    m_rows = rows;
    m_rowOfId.clear();
    m_rowOfId.reserve(m_rows.size());
    for (int i = 0; i < m_rows.size(); ++i)
        m_rowOfId.insert(m_rows[i].id, i);
    endResetModel();
    emit refreshed();
}

QVariantMap SequenceIndexModel::get(int i) const
{
    if (i < 0 || i >= m_rows.size())
        return {};
    QVariantMap out;
    static const QList<QPair<int, QString>> roles = [this] {
        QList<QPair<int, QString>> list;
        const QHash<int, QByteArray> names = roleNames();
        for (auto it = names.cbegin(); it != names.cend(); ++it)
            list.append({it.key(), QString::fromLatin1(it.value())});
        return list;
    }();
    const QModelIndex at = index(i);
    for (const auto &role : roles)
        out.insert(role.second, data(at, role.first));
    return out;
}

int SequenceIndexModel::indexOfId(int id) const
{
    return m_rowOfId.value(id, -1);
}
