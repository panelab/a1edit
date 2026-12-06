// Premiere 27's Color Mode, the parts that live in the timeline: the Clip
// Grid's list, operations at the Clip, Custom Group and Sequence levels,
// Custom Groups, and copying and pasting grades.

#include "colorlut.h"
#include "effects.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "timeline.h"

#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace {

QList<int> idList(const QVariantList &ids)
{
    QList<int> out;
    for (const QVariant &v : ids)
        if (const int id = v.toInt(); id != 0 && !out.contains(id))
            out.append(id);
    return out;
}

bool isOperation(const Effect &e)
{
    return e.type == QLatin1String("colorMode") || e.type == QLatin1String("colorStyle");
}

// An operation and the masks that follow it, as indexes.
QVector<int> withMasks(const QVector<Effect> &list, int index)
{
    QVector<int> out{index};
    out += effects::adjustmentMasks(list, index);
    return out;
}

void hashEffect(size_t &seed, const Effect &e)
{
    seed = qHashMulti(seed, e.type, e.enabled);
    for (auto it = e.params.cbegin(); it != e.params.cend(); ++it) {
        seed = qHashMulti(seed, it.key(), it.value().value);
        for (const Keyframe &k : it.value().keys)
            seed = qHashMulti(seed, k.time, k.value);
    }
    for (auto it = e.strings.cbegin(); it != e.strings.cend(); ++it)
        seed = qHashMulti(seed, it.key(), it.value().toString());
}

// File creation times for the Clip Grid's Date Created sort, looked up once
// per file (it is a disk call).
QHash<QString, qint64> &createdCache()
{
    static QHash<QString, qint64> cache;
    return cache;
}

qint64 createdMs(const QString &path)
{
    auto &cache = createdCache();
    if (const auto it = cache.constFind(path); it != cache.constEnd())
        return it.value();
    const QFileInfo info(path);
    QDateTime when = info.birthTime();
    if (!when.isValid())
        when = info.lastModified();
    const qint64 ms = when.isValid() ? when.toMSecsSinceEpoch() : 0;
    if (cache.size() > 4096)
        cache.clear();
    cache.insert(path, ms);
    return ms;
}

} // namespace

QVariantList Timeline::clipGrid(const QVariantMap &options) const
{
    const bool showHidden = options.value("hidden").toBool();
    const QString filter = options.value("filter", "all").toString();
    const int label = options.value("label", -1).toInt();
    const QString sort = options.value("sort", "sequence").toString();

    struct Row {
        const Clip *clip;
        bool hidden;
    };
    QVector<Row> rows;
    rows.reserve(m_state.clips.size());
    for (const Clip &clip : m_state.clips) {
        if (!clip.video || clip.kind == "adjustment")
            continue;
        const Track *track = m_state.validTrack(clip.track) ? &m_state.tracks[clip.track] : nullptr;
        if (!track || !track->video)
            continue;
        const bool hidden = !clip.enabled || track->hidden;
        if (hidden && !showHidden)
            continue;
        rows.append({&clip, hidden});
    }
    // Record order; clips that start together stack in track order.
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        return a.clip->start != b.clip->start ? a.clip->start < b.clip->start : a.clip->track < b.clip->track;
    });

    // The Sequence Style's part of every stamp.
    size_t styleSeed = 0;
    for (const Effect &e : m_state.style.effects)
        hashEffect(styleSeed, e);

    QVariantList out;
    out.reserve(rows.size());
    int shot = 0;
    struct Sorted {
        QVariantMap map;
        QString key;
        double number = 0;
        qint64 start = 0;
        int track = 0;
    };
    QVector<Sorted> list;
    list.reserve(rows.size());
    // The Scene typed in the Project panel (its logging metadata), read once.
    const QVariantMap logged = m_pool ? m_pool->viewState("metadata").toMap() : QVariantMap();
    // Scenes sort as numbers first ("2" before "10", "12A" after "12"),
    // clips with none last.
    const auto sceneKey = [](const QString &scene) {
        if (scene.isEmpty())
            return QString(QChar(0xffff));
        int digits = 0;
        while (digits < scene.size() && scene[digits].isDigit())
            ++digits;
        return digits > 0 ? scene.left(digits).rightJustified(10, '0') + scene.mid(digits).toLower() : scene.toLower();
    };
    for (const Row &row : rows) {
        const Clip &clip = *row.clip;
        ++shot;
        bool graded = false;
        size_t seed = qHashMulti(styleSeed, clip.path, clip.in, clip.speed, clip.reverse, clip.kind);
        for (const Effect &e : clip.effects) {
            hashEffect(seed, e);
            if (e.enabled && !graded && effects::gradesColor(e.type))
                graded = true;
        }
        QVariantList groups;
        for (const TimelineState::ColorGroup &group : m_state.colorGroups)
            if (group.members.contains(clip.id)) {
                groups.append(group.op.id);
                graded = true;
                for (const Effect &e : group.op.effects)
                    hashEffect(seed, e);
            }
        if (filter == "selected" && !m_selection.contains(clip.id))
            continue;
        if (filter == "graded" && !graded)
            continue;
        if (filter == "ungraded" && graded)
            continue;
        if (label >= 0 && clip.label != label)
            continue;
        const MediaInfo *info = m_pool && clip.kind == "media" ? m_pool->info(clip.path) : nullptr;
        QVariantMap map{{"id", clip.id},
                        {"start", double(clip.start)},
                        {"end", double(clip.end())},
                        {"track", clip.track},
                        {"name", clip.name},
                        {"label", clip.label},
                        {"path", clip.path},
                        {"kind", clip.kind},
                        {"in", double(clip.in)},
                        {"hidden", row.hidden},
                        {"markers", !clip.markers.isEmpty()
                                        || std::any_of(m_state.markers.begin(), m_state.markers.end(), [&clip](const Marker &m) {
                                               return m.frame >= clip.start && m.frame < clip.end();
                                           })},
                        {"graded", graded},
                        {"groups", groups},
                        {"shot", shot},
                        {"stamp", QString::number(seed, 36)},
                        {"codec", info ? info->videoCodec : QString()},
                        {"scene", logged.value(clip.path).toMap().value("scene").toString()},
                        {"fps", info ? info->fps() : 0.0},
                        {"width", info ? info->width : 0},
                        {"height", info ? info->height : 0},
                        {"colorSpace", info ? (info->hdr.isEmpty() ? QStringLiteral("Rec. 709") : info->hdr == "PQ" ? QStringLiteral("Rec. 2100 PQ")
                                                                                                   : QStringLiteral("Rec. 2100 HLG"))
                                            : QStringLiteral("Rec. 709")}};
        Sorted entry{map, {}, 0, clip.start, clip.track};
        if (sort == "source")
            entry.key = QFileInfo(clip.path).fileName().toLower();
        else if (sort == "name")
            entry.key = clip.name.toLower();
        else if (sort == "codec")
            entry.key = map.value("codec").toString().toLower();
        else if (sort == "date")
            entry.number = clip.kind == "media" ? double(createdMs(clip.path)) : 0;
        else if (sort == "fps")
            entry.number = map.value("fps").toDouble();
        else if (sort == "resolution")
            entry.number = double(map.value("width").toInt()) * map.value("height").toInt();
        else if (sort == "clipTimecode")
            entry.number = double(clip.in);
        else if (sort == "scene")
            entry.key = sceneKey(map.value("scene").toString());
        list.append(entry);
    }
    if (sort != "sequence" && sort != "sequenceTimecode")
        std::stable_sort(list.begin(), list.end(), [](const Sorted &a, const Sorted &b) {
            if (a.key != b.key)
                return a.key < b.key;
            return a.number < b.number;
        });
    for (Sorted &entry : list)
        out.append(entry.map);
    return out;
}

// ---- Operations -------------------------------------------------------------------

namespace {

// The next free "<prefix> n" name among the clip's operations.
QString nextName(const Clip &clip, const QString &prefix)
{
    int number = 1;
    for (bool taken = true; taken && number < 1000;) {
        taken = false;
        for (const Effect &e : clip.effects)
            if (isOperation(e) && e.strings.value("instanceName").toString() == prefix.arg(number)) {
                taken = true;
                ++number;
                break;
            }
    }
    return prefix.arg(number);
}

// Moves the operations listed (sorted) out of `list`, with their masks.
QVector<Effect> takeOperations(QVector<Effect> &list, QVector<int> indexes)
{
    QVector<int> gone;
    for (const int index : indexes)
        if (index >= 0 && index < list.size() && isOperation(list[index]))
            for (const int i : withMasks(list, index))
                if (!gone.contains(i))
                    gone.append(i);
    std::sort(gone.begin(), gone.end());
    QVector<Effect> out;
    for (const int i : gone)
        out.append(list[i]);
    for (int i = int(gone.size()) - 1; i >= 0; --i)
        list.removeAt(gone[i]);
    return out;
}

// Group and Sequence operations keep neither keyframes nor masks.
QVector<Effect> forLevel(QVector<Effect> ops, bool clipLevel)
{
    if (clipLevel)
        return ops;
    QVector<Effect> out;
    for (Effect e : ops) {
        if (e.type == "colorMask")
            continue;
        for (auto it = e.params.begin(); it != e.params.end(); ++it)
            if (it.value().animated()) {
                it.value().value = it.value().keys.first().value;
                it.value().keys.clear();
            }
        out.append(e);
    }
    return out;
}

QVector<int> indexList(const QVariantList &list)
{
    QVector<int> out;
    for (const QVariant &v : list)
        out.append(v.toInt());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

} // namespace

int Timeline::addColorStyle(int id, const QVariantMap &preset)
{
    const Clip *clip = m_state.find(id);
    if (!clip || !clip->video)
        return -1;
    const int index = int(clip->effects.size());
    const QString name = nextName(*clip, preset.value("name").toString().isEmpty() ? tr("Style %1")
                                                                                    : preset.value("name").toString() + QStringLiteral(" %1"));
    const bool done = editWith(tr("Add Style"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        Effect style = effects::make("colorStyle");
        style.strings["instanceName"] = name;
        const QVariantMap values = preset.value("values").toMap();
        style.strings["modules"] = preset.value("modules", "cc").toString();
        if (preset.contains("preset"))
            style.strings["preset"] = preset.value("preset").toString();
        if (preset.contains("lookPath"))
            style.strings["lookPath"] = preset.value("lookPath").toString();
        for (auto it = values.begin(); it != values.end(); ++it)
            if (style.params.contains(it.key()))
                style.params[it.key()] = Param{it.value().toDouble(), {}};
        target->effects.append(style);
    });
    return done ? index : -1;
}

int Timeline::duplicateColorOperation(int id, int index)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || !isOperation(clip->effects[index]))
        return -1;
    const QVector<int> parts = withMasks(clip->effects, index);
    const int at = parts.last() + 1;
    const Effect &source = clip->effects[index];
    const QString base = source.strings.value("instanceName").toString();
    const QString name = nextName(*clip, (base.isEmpty() ? tr("Adjust") : base.section(' ', 0, -2).isEmpty() ? base : base.section(' ', 0, -2))
                                             + QStringLiteral(" %1"));
    const bool done = editWith(tr("Duplicate Operation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        QVector<Effect> copies;
        for (const int i : parts)
            copies.append(target->effects[i]);
        copies.first().strings["instanceName"] = name;
        for (int i = 0; i < copies.size(); ++i)
            target->effects.insert(at + i, copies[i]);
    });
    return done ? at : -1;
}

bool Timeline::moveColorOperation(int id, int from, int to)
{
    const Clip *clip = m_state.find(id);
    if (!clip || from < 0 || from >= clip->effects.size() || !isOperation(clip->effects[from]) || from == to)
        return false;
    return editWith(tr("Move Operation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        // Where `to` points, counted without the moving operation.
        const Effect *anchor = to >= 0 && to < target->effects.size() ? &target->effects[to] : nullptr;
        const Effect anchorCopy = anchor ? *anchor : Effect{};
        const int anchorOrdinal = anchor ? int(std::count_if(target->effects.begin(), target->effects.begin() + to, isOperation)) : -1;
        const int fromOrdinal = int(std::count_if(target->effects.begin(), target->effects.begin() + from, isOperation));
        QVector<Effect> moving = takeOperations(target->effects, {from});
        int at = int(target->effects.size());
        if (anchor) {
            // The anchor's place now: its ordinal among operations, one
            // less when the moved one came before it.
            const int wanted = anchorOrdinal - (fromOrdinal < anchorOrdinal ? 1 : 0);
            for (int i = 0, seen = 0; i < target->effects.size(); ++i)
                if (isOperation(target->effects[i]) && seen++ == wanted) {
                    at = i;
                    break;
                }
            Q_UNUSED(anchorCopy);
        }
        for (int i = 0; i < moving.size(); ++i)
            target->effects.insert(at + i, moving[i]);
    });
}

int Timeline::moveColorOperationTo(int id, int index, int targetId, bool copy)
{
    const Clip *clip = m_state.find(id);
    const Clip *destination = m_state.find(targetId);
    if (!clip || !destination || !destination->video || index < 0 || index >= clip->effects.size() || !isOperation(clip->effects[index])
        || (id == targetId && !copy))
        return -1;
    const bool clipLevel = targetId != TimelineState::kStyleClip && !TimelineState::isGroupClip(targetId);
    const int at = int(destination->effects.size()) - (id == targetId ? 0 : 0);
    int landed = -1;
    const bool done = editWith(copy ? tr("Copy Operation") : tr("Move Operation"), [&](TimelineState &state) {
        Clip *source = state.find(id);
        if (!source || !state.editable(source->track))
            return;
        QVector<Effect> moving;
        if (copy)
            for (const int i : withMasks(source->effects, index))
                moving.append(source->effects[i]);
        else
            moving = takeOperations(source->effects, {index});
        moving = forLevel(moving, clipLevel);
        Clip *target = state.find(targetId);
        if (!target || moving.isEmpty())
            return;
        const QString prefix = targetId == TimelineState::kStyleClip && moving.first().type == "colorMode" ? tr("Sequence Style %1") : QString();
        if (!prefix.isEmpty() || target->effects.size() > 0) {
            const QString name = moving.first().strings.value("instanceName").toString();
            bool clash = false;
            for (const Effect &e : target->effects)
                clash |= isOperation(e) && e.strings.value("instanceName").toString() == name;
            if (clash || !prefix.isEmpty())
                moving.first().strings["instanceName"] = nextName(*target, !prefix.isEmpty() ? prefix
                                                                         : moving.first().type == "colorStyle" ? tr("Style %1") : tr("Adjust %1"));
        }
        landed = int(target->effects.size());
        target->effects += moving;
    });
    Q_UNUSED(at);
    return done ? landed : -1;
}

bool Timeline::resetColorOperations(int id, const QVariantList &indexes)
{
    const QVector<int> list = indexList(indexes);
    return editWith(list.size() > 1 ? tr("Reset Operations") : tr("Reset Operation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const int index : list) {
            if (index < 0 || index >= target->effects.size() || !isOperation(target->effects[index]))
                continue;
            const Effect &old = target->effects[index];
            Effect fresh = effects::make(old.type);
            fresh.enabled = old.enabled;
            // A Style keeps its modules and look; their values go back.
            for (const char *key : {"instanceName", "modules", "preset", "lookPath", "pins"})
                if (old.strings.contains(key))
                    fresh.strings[key] = old.strings.value(key);
            target->effects[index] = fresh;
        }
    });
}

bool Timeline::setColorOperationsEnabled(int id, const QVariantList &indexes, bool on)
{
    const QVector<int> list = indexList(indexes);
    return editWith(on ? tr("Turn On Operations") : tr("Turn Off Operations"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        for (const int index : list)
            if (index >= 0 && index < target->effects.size() && isOperation(target->effects[index]))
                target->effects[index].enabled = on;
    });
}

bool Timeline::removeColorOperations(int id, const QVariantList &indexes)
{
    const QVector<int> list = indexList(indexes);
    return editWith(list.size() > 1 ? tr("Delete Operations") : tr("Delete Operation"), [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        takeOperations(target->effects, list);
    });
}

// ---- Custom Groups ----------------------------------------------------------------

QVariantList Timeline::colorGroups() const
{
    QVariantList out;
    for (const TimelineState::ColorGroup &group : m_state.colorGroups) {
        QVariantList members, operations;
        for (const int m : group.members)
            if (m_state.indexOf(m) >= 0)
                members.append(m);
        for (int i = 0; i < group.op.effects.size(); ++i)
            if (isOperation(group.op.effects[i]))
                operations.append(QVariantMap{{"index", i}, {"name", group.op.effects[i].strings.value("instanceName")},
                                              {"type", group.op.effects[i].type}, {"enabled", group.op.effects[i].enabled}});
        out.append(QVariantMap{{"id", group.op.id}, {"name", group.op.name}, {"members", members}, {"operations", operations}});
    }
    return out;
}

QVariantList Timeline::colorGroupsOf(int clipId) const
{
    QVariantList out;
    for (const TimelineState::ColorGroup &group : m_state.colorGroups)
        if (group.members.contains(clipId))
            out.append(group.op.id);
    return out;
}

int Timeline::addColorGroup(const QString &name, const QVariantList &ids)
{
    int serial = 1;
    for (const TimelineState::ColorGroup &group : m_state.colorGroups)
        serial = std::max(serial, group.op.id - TimelineState::kGroupClipBase + 1);
    const int groupId = TimelineState::kGroupClipBase + serial;
    QString title = name.trimmed();
    if (title.isEmpty())
        title = tr("Group %1").arg(serial);
    QVector<int> members;
    for (const int id : idList(ids))
        if (const Clip *clip = m_state.find(id); clip && clip->video && id != TimelineState::kStyleClip && !TimelineState::isGroupClip(id))
            members.append(id);
    const bool done = editWith(tr("New Custom Group"), [&](TimelineState &state) {
        TimelineState::ColorGroup group;
        group.op = TimelineState::makeStyleClip();
        group.op.id = groupId;
        group.op.name = title;
        Effect adjust = effects::make("colorMode");
        adjust.strings["instanceName"] = tr("Adjust %1").arg(1);
        group.op.effects.append(adjust);
        group.members = members;
        state.colorGroups.append(group);
    });
    return done ? groupId : -1;
}

bool Timeline::renameColorGroup(int groupId, const QString &name)
{
    if (name.trimmed().isEmpty())
        return false;
    return editWith(tr("Rename Group"), [&](TimelineState &state) {
        if (TimelineState::ColorGroup *group = state.colorGroup(groupId))
            group->op.name = name.trimmed();
    });
}

bool Timeline::addToColorGroups(const QVariantList &groupIds, const QVariantList &ids)
{
    const QList<int> clips = idList(ids);
    return editWith(tr("Add to Group"), [&](TimelineState &state) {
        for (const int groupId : idList(groupIds))
            if (TimelineState::ColorGroup *group = state.colorGroup(groupId))
                for (const int id : clips)
                    if (const Clip *clip = state.find(id); clip && clip->video && state.indexOf(id) >= 0 && !group->members.contains(id))
                        group->members.append(id);
    });
}

bool Timeline::removeFromColorGroup(int groupId, const QVariantList &ids)
{
    const QList<int> clips = idList(ids);
    return editWith(tr("Remove From Group"), [&](TimelineState &state) {
        if (TimelineState::ColorGroup *group = state.colorGroup(groupId))
            group->members.removeIf([&](int m) { return clips.contains(m); });
    });
}

bool Timeline::removeColorGroup(int groupId)
{
    return editWith(tr("Delete Group"), [&](TimelineState &state) {
        state.colorGroups.removeIf([groupId](const TimelineState::ColorGroup &g) { return g.op.id == groupId; });
    });
}

// ---- Copy and paste grades -------------------------------------------------------

QVariantMap Timeline::copyGrade(int id, int operation) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    QVariantList ops;
    if (operation >= 0) {
        if (operation < clip->effects.size() && isOperation(clip->effects[operation]))
            for (const int i : withMasks(clip->effects, operation))
                ops.append(effectToJson(clip->effects[i]).toVariantMap());
    } else {
        for (const Effect &e : clip->effects)
            if (isOperation(e) || e.type == "colorMask")
                ops.append(effectToJson(e).toVariantMap());
    }
    QVariantList groups, groupOps;
    if (operation < 0 && id != TimelineState::kStyleClip && !TimelineState::isGroupClip(id))
        for (const TimelineState::ColorGroup &group : m_state.colorGroups)
            if (group.members.contains(id)) {
                groups.append(group.op.id);
                for (const Effect &e : group.op.effects)
                    if (isOperation(e))
                        groupOps.append(effectToJson(e).toVariantMap());
            }
    return {{"clip", ops}, {"groups", groups}, {"groupOps", groupOps}, {"from", id}, {"operation", operation}};
}

bool Timeline::pasteGrade(const QVariantList &ids, const QVariantMap &grade, const QString &mode)
{
    QVector<Effect> ops, groupOps;
    for (const QVariant &v : grade.value("clip").toList())
        ops.append(effectFromJson(QJsonObject::fromVariantMap(v.toMap())));
    for (const QVariant &v : grade.value("groupOps").toList())
        groupOps.append(effectFromJson(QJsonObject::fromVariantMap(v.toMap())));
    QVector<int> groups;
    for (const QVariant &v : grade.value("groups").toList())
        groups.append(v.toInt());
    const QList<int> targets = idList(ids);
    if (targets.isEmpty() || (ops.isEmpty() && groupOps.isEmpty() && groups.isEmpty()))
        return false;
    const QString label = mode == "append" ? tr("Paste and Append") : mode == "clip" ? tr("Paste as Clip Operations")
                        : mode == "groups" ? tr("Paste to Preserve Group Relationships") : tr("Paste and Replace");
    return editWith(label, [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track) || id == grade.value("from").toInt())
                continue;
            const bool clipLevel = id != TimelineState::kStyleClip && !TimelineState::isGroupClip(id);
            QVector<Effect> incoming = forLevel(ops, clipLevel);
            if (mode == "clip")
                incoming += forLevel(groupOps, clipLevel);
            if (mode == "groups")
                incoming.clear();
            if (mode == "replace" || mode == "clip") {
                clip->effects.removeIf([](const Effect &e) { return isOperation(e) || e.type == "colorMask"; });
                if (clipLevel)
                    for (TimelineState::ColorGroup &group : state.colorGroups)
                        group.members.removeAll(id);
            }
            // In the copied order, so each mask lands after its operation;
            // names stay unique among the clip's operations.
            for (Effect e : incoming) {
                if (isOperation(e)) {
                    const QString name = e.strings.value("instanceName").toString();
                    const bool clash = std::any_of(clip->effects.begin(), clip->effects.end(), [&](const Effect &o) {
                        return isOperation(o) && o.strings.value("instanceName").toString() == name;
                    });
                    if (clash || name.isEmpty())
                        e.strings["instanceName"] = nextName(*clip, e.type == "colorStyle" ? tr("Style %1") : tr("Adjust %1"));
                }
                clip->effects.append(e);
            }
            if (clipLevel && (mode == "groups" || mode == "replace"))
                for (const int groupId : groups)
                    if (TimelineState::ColorGroup *group = state.colorGroup(groupId); group && !group->members.contains(id))
                        group->members.append(id);
        }
    });
}

bool Timeline::pasteColorValues(const QVariantList &ids, const QVariantMap &values, const QString &undoText)
{
    const QList<int> targets = idList(ids);
    if (targets.isEmpty() || values.isEmpty())
        return false;
    return editWith(undoText.isEmpty() ? tr("Paste Color Values") : undoText, [&](TimelineState &state) {
        for (const int id : targets) {
            Clip *clip = state.find(id);
            if (!clip || !clip->video || !state.editable(clip->track))
                continue;
            int index = -1;
            for (int i = 0; i < clip->effects.size() && index < 0; ++i)
                if (clip->effects[i].type == "colorMode")
                    index = i;
            if (index < 0) {
                Effect adjust = effects::make("colorMode");
                adjust.strings["instanceName"] = nextName(*clip, id == TimelineState::kStyleClip ? tr("Sequence Style %1") : tr("Adjust %1"));
                clip->effects.append(adjust);
                index = int(clip->effects.size()) - 1;
            }
            Effect &e = clip->effects[index];
            for (auto it = values.begin(); it != values.end(); ++it)
                if (e.params.contains(it.key()))
                    e.params[it.key()] = Param{it.value().toDouble(), {}};
        }
    });
}
