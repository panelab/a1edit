#include "compositor.h"
#include "datatemplate.h"
#include "timeline.h"
#include <QFileInfo>
#include "textpath.h"

#include <QSet>
#include <QTransform>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>

// Graphics and Titles: arranging and aligning a graphic's layers, and the
// fonts the project uses. A layer is an effect on the title clip; the last
// one in the list draws on top.

namespace {
QList<int> layerSlots(const Clip &clip)
{
    QList<int> places;
    for (int i = 0; i < clip.effects.size(); ++i)
        if (effects::isLayer(clip.effects[i].type))
            places.append(i);
    return places;
}

// Where a layer sits in the sequence frame, before the clip's Motion.
QRectF layerRect(const Effect &e, double time, QSizeF frame)
{
    return Compositor::layerFrameRect(e, time).translated(frame.width() / 2, frame.height() / 2);
}
}

int Timeline::arrangeLayer(int id, int index, const QString &how)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title")
        return -1;
    const QList<int> places = layerSlots(*clip);
    const int at = places.indexOf(index);
    if (at < 0)
        return -1;
    int to = how == "front" ? int(places.size()) - 1 : how == "back" ? 0 : how == "forward" ? at + 1 : how == "backward" ? at - 1 : at;
    to = std::clamp(to, 0, int(places.size()) - 1);
    if (to == at)
        return index;
    const QString label = how == "front" ? tr("Bring to Front") : how == "back" ? tr("Send to Back")
                        : how == "forward" ? tr("Bring Forward") : tr("Send Backward");
    const bool done = editWith(label, [&](TimelineState &state) {
        Clip *target = state.find(id);
        if (!target || !state.editable(target->track))
            return;
        // Reorder the layers among themselves; other effects keep their places.
        QVector<Effect> layers;
        for (const int slot : places)
            layers.append(target->effects[slot]);
        const Effect moved = layers.takeAt(at);
        layers.insert(to, moved);
        for (int i = 0; i < places.size(); ++i)
            target->effects[places[i]] = layers[i];
    });
    return done ? places[to] : -1;
}

bool Timeline::alignLayers(int id, const QVariantList &indexes, const QString &how, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title")
        return false;
    const double time = keyTime(*clip, frame);
    const QSizeF size(m_state.width, m_state.height);
    struct Item { int index; QRectF box; };
    QVector<Item> items;
    // Pinned layers line up where they show; the shift goes on their own values.
    // Boxes are where the layers show in the video frame, through the clip's
    // Motion: a moved or scaled graphic still aligns its text to the frame.
    const QTransform motion = graphicMotion(*clip, frame);
    const QVector<Effect> pinned = Compositor::pinLayers(clip->effects, time, size);
    for (const QVariant &v : indexes) {
        const int i = v.toInt();
        if (i >= 0 && i < clip->effects.size() && effects::isLayer(clip->effects[i].type)
            && !std::any_of(items.begin(), items.end(), [i](const Item &it) { return it.index == i; }))
            items.append({i, motion.mapRect(layerRect(pinned[i], time, size))});
    }
    if (items.isEmpty())
        return false;
    const bool distribute = how.startsWith("distribute");
    if (distribute && items.size() < 3)
        return false;
    // One layer aligns to the video frame, several to the box around them.
    QRectF area(QPointF(0, 0), size);
    if (items.size() > 1) {
        area = items.first().box;
        for (const Item &it : items)
            area = area.united(it.box);
    }
    QHash<int, QPointF> shifts;
    if (distribute) {
        const bool horizontal = how == "distributeH";
        std::sort(items.begin(), items.end(), [horizontal](const Item &a, const Item &b) {
            return horizontal ? a.box.center().x() < b.box.center().x() : a.box.center().y() < b.box.center().y();
        });
        // Even gaps between the boxes, the outer two staying put.
        double total = 0;
        for (const Item &it : items)
            total += horizontal ? it.box.width() : it.box.height();
        const double span = horizontal ? items.last().box.right() - items.first().box.left()
                                       : items.last().box.bottom() - items.first().box.top();
        const double gap = (span - total) / (items.size() - 1);
        double cursor = horizontal ? items.first().box.left() : items.first().box.top();
        for (const Item &it : items) {
            const double delta = cursor - (horizontal ? it.box.left() : it.box.top());
            shifts[it.index] = horizontal ? QPointF(delta, 0) : QPointF(0, delta);
            cursor += (horizontal ? it.box.width() : it.box.height()) + gap;
        }
    } else {
        for (const Item &it : items) {
            QPointF d;
            if (how == "left") d.setX(area.left() - it.box.left());
            else if (how == "hcenter") d.setX(area.center().x() - it.box.center().x());
            else if (how == "right") d.setX(area.right() - it.box.right());
            else if (how == "top") d.setY(area.top() - it.box.top());
            else if (how == "vcenter") d.setY(area.center().y() - it.box.center().y());
            else if (how == "bottom") d.setY(area.bottom() - it.box.bottom());
            else return false;
            shifts[it.index] = d;
        }
    }
    // Back from the video frame into the graphic's own: Motion's scale and
    // turn undone (its position doesn't change a shift).
    bool invertible = false;
    const QTransform back = QTransform(motion.m11(), motion.m12(), motion.m21(), motion.m22(), 0, 0).inverted(&invertible);
    if (!invertible)
        return false;
    for (QPointF &shift : shifts)
        shift = back.map(shift);
    return editWith(distribute ? tr("Distribute Layers") : tr("Align Layers"), [&](TimelineState &state) {
        for (auto it = shifts.begin(); it != shifts.end(); ++it) {
            const Effect &e = state.find(id)->effects[it.key()];
            if (std::abs(it->x()) > 1e-6)
                state.setParam(id, it.key(), "x", e.param("x", time) + std::round(it->x() * 10) / 10, time);
            if (std::abs(it->y()) > 1e-6)
                state.setParam(id, it.key(), "y", e.param("y", time) + std::round(it->y() * 10) / 10, time);
        }
    });
}

QVariantList Timeline::textAnimatorPresets() const
{
    return textpath::presets();
}

bool Timeline::applyTextAnimator(int id, int index, const QString &preset, qint64 frame, double seconds)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title" || index < 0 || index >= clip->effects.size() || clip->effects[index].type != "text")
        return false;
    if (preset != "none") {
        Effect probe = clip->effects[index];
        if (!textpath::applyPreset(probe, preset, 0, 1))
            return false;
    }
    const double start = keyTime(*clip, frame);
    // The animation fits in what's left of the clip.
    const double room = keyTime(*clip, clip->end() - 1) - start;
    const double length = std::max(1.0, std::min(seconds * m_state.fps(), room));
    return editWith(preset == "none" ? tr("Remove Text Animator") : tr("Text Animator"), [&](TimelineState &state) {
        Effect &text = state.find(id)->effects[index];
        if (preset == "none")
            text.params["animOn"] = Param{0, {}};
        else
            textpath::applyPreset(text, preset, start, length);
    });
}

bool Timeline::setTextPath(int id, int index, const QString &kind, int target)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title" || index < 0 || index >= clip->effects.size() || clip->effects[index].type != "text")
        return false;
    const bool onLayer = kind == "Shape Layer" || target >= 0;
    if (onLayer && (target < 0 || target >= clip->effects.size() || clip->effects[target].type != "shape"))
        return false;
    if (!onLayer && !QStringList{"None", "Circle", "Arc", "Wave"}.contains(kind))
        return false;
    return editWith(tr("Text on Path"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        Effect &text = c->effects[index];
        if (!onLayer) {
            text.strings.insert("textPath", kind);
            text.strings.remove("textPathLayer");
            return;
        }
        Effect &host = c->effects[target];
        QString uid = host.strings.value("uid").toString();
        if (uid.isEmpty()) {
            int next = 1;
            for (const Effect &e : c->effects)
                next = std::max(next, e.strings.value("uid").toString().mid(1).toInt() + 1);
            uid = QString("L%1").arg(next);
            host.strings.insert("uid", uid);
        }
        text.strings.insert("textPath", QStringLiteral("Shape Layer"));
        text.strings.insert("textPathLayer", uid);
    });
}

bool Timeline::pinLayer(int id, int index, int target, const QString &edges, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title" || index < 0 || index >= clip->effects.size() || !effects::isLayer(clip->effects[index].type))
        return false;
    if (target >= 0 && (target == index || target >= clip->effects.size() || !effects::isLayer(clip->effects[target].type)))
        return false;
    const double time = keyTime(*clip, frame);
    const QSizeF size(m_state.width, m_state.height);
    const QVector<Effect> pinned = Compositor::pinLayers(clip->effects, time, size);
    // A layer can't pin to one that's pinned to it, however far down.
    if (target >= 0) {
        QString uid = clip->effects[index].strings.value("uid").toString();
        for (int at = target, steps = 0; !uid.isEmpty() && at >= 0 && steps < clip->effects.size(); ++steps) {
            const QString up = clip->effects[at].strings.value("pinTo").toString();
            if (up == uid)
                return false;
            at = -1;
            for (int j = 0; j < clip->effects.size(); ++j)
                if (!up.isEmpty() && clip->effects[j].strings.value("uid").toString() == up)
                    at = j;
        }
    }
    QString keep;
    for (const QChar c : edges)
        if (QStringLiteral("ltrb").contains(c) && !keep.contains(c))
            keep += c;
    return editWith(tr("Responsive Design"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        Effect &layer = c->effects[index];
        // Where it shows now becomes its own value, so re-pinning doesn't jump.
        const Effect &shown = pinned[index];
        for (const QString key : {"x", "y", "width", "height"})
            if (layer.params.contains(key) && std::abs(shown.param(key, time) - layer.param(key, time)) > 1e-6)
                state.setParam(id, index, key, shown.param(key, time), time);
        if (target == -2 || keep.isEmpty()) {
            layer.strings.remove("pinTo");
            layer.strings.remove("pinEdges");
            layer.strings.remove("pinRef");
            return;
        }
        QRectF parent(-size.width() / 2, -size.height() / 2, size.width(), size.height());
        QString to = "frame";
        if (target >= 0) {
            Effect &host = c->effects[target];
            to = host.strings.value("uid").toString();
            if (to.isEmpty()) {
                int next = 1;
                for (const Effect &e : c->effects)
                    next = std::max(next, e.strings.value("uid").toString().mid(1).toInt() + 1);
                to = QString("L%1").arg(next);
                host.strings.insert("uid", to);
            }
            parent = Compositor::layerFrameRect(pinned[target], time);
        }
        if (layer.strings.value("uid").toString().isEmpty()) {
            int next = 1;
            for (const Effect &e : c->effects)
                next = std::max(next, e.strings.value("uid").toString().mid(1).toInt() + 1);
            layer.strings.insert("uid", QString("L%1").arg(next));
        }
        layer.strings.insert("pinTo", to);
        layer.strings.insert("pinEdges", keep);
        const auto exact = [](double v) { return QString::number(v, 'g', 17); };
        layer.strings.insert("pinRef", QStringList{exact(parent.left()), exact(parent.top()), exact(parent.right()), exact(parent.bottom())}.join(","));
    });
}

namespace {
// What a text style holds: everything but the words, the place and the
// layer's own bookkeeping.
bool styleParam(const QString &key)
{
    static const QStringList place{"x", "y", "scale", "rotation", "opacity"};
    return !place.contains(key);
}

bool styleString(const QString &key)
{
    static const QStringList own{"text", "uid", "pinTo", "pinEdges", "pinRef", "styleId", "layerName"};
    return !own.contains(key);
}

Effect lookOf(const Effect &layer, double time)
{
    Effect look;
    look.type = layer.type;
    if (const EffectDef *def = effects::find(layer.type)) {
        for (const ParamDef &p : def->params)
            if (styleParam(p.key))
                look.params.insert(p.key, Param{layer.param(p.key, time), {}});
        for (const StringDef &s : def->strings)
            if (styleString(s.key))
                look.strings.insert(s.key, layer.strings.value(s.key, s.defaultValue));
    }
    return look;
}

void wearLook(Effect &layer, const Effect &look, int styleId)
{
    for (auto it = look.params.begin(); it != look.params.end(); ++it)
        layer.params.insert(it.key(), it.value());
    for (auto it = look.strings.begin(); it != look.strings.end(); ++it)
        layer.strings.insert(it.key(), it.value());
    layer.strings.insert("styleId", QString::number(styleId));
}

TimelineState::TextStyle *findTextStyle(TimelineState &state, int id)
{
    for (TimelineState::TextStyle &s : state.textStyles)
        if (s.id == id)
            return &s;
    return nullptr;
}
}

QVariantList Timeline::textStyles() const
{
    QVariantList list;
    if (m_state.textStyles.isEmpty())
        return list;
    // One pass over the clips (this runs after every edit): each style's
    // layers, graphics and earliest graphic, for the usage indicator.
    struct Use { int layers = 0, graphics = 0; const Clip *first = nullptr; };
    QHash<int, Use> uses;
    for (const Clip &clip : m_state.clips) {
        if (clip.kind != QLatin1String("title"))
            continue;
        QVarLengthArray<int, 8> seen; // styles already counted for this graphic
        for (const Effect &e : clip.effects) {
            if (e.type != QLatin1String("text"))
                continue;
            const auto it = e.strings.constFind(QStringLiteral("styleId"));
            if (it == e.strings.cend())
                continue;
            const int id = it->toInt();
            if (id <= 0)
                continue;
            Use &u = uses[id];
            ++u.layers;
            if (!seen.contains(id)) {
                seen.append(id);
                ++u.graphics;
                if (!u.first || clip.start < u.first->start)
                    u.first = &clip;
            }
        }
    }
    // The list as made last time when nothing it shows changed: the styles
    // and each one's use (the timecode text per style was made per edit).
    size_t print = qHashMulti(0, m_state.textStyles.size(), m_state.fpsNum, m_state.fpsDen, m_state.dropFrame);
    for (const TimelineState::TextStyle &s : m_state.textStyles) {
        const Use u = uses.value(s.id);
        print = qHashMulti(print, s.id, s.name, s.look.strings.value("font").toString(), s.look.param("size", 0),
                           s.look.strings.value("color").toString(), u.layers, u.graphics, u.first ? u.first->id : -1,
                           u.first ? u.first->start : -1, u.first ? u.first->track : -1);
    }
    if (m_textStylesKnown && print == m_textStylesPrint)
        return m_textStylesList;
    for (const TimelineState::TextStyle &s : m_state.textStyles) {
        const Use u = uses.value(s.id);
        QVariantMap entry{{"id", s.id}, {"name", s.name}, {"uses", u.layers}, {"graphics", u.graphics},
                          {"font", s.look.strings.value("font").toString()},
                          {"size", s.look.param("size", 0)},
                          {"color", s.look.strings.value("color").toString()}};
        if (u.first) {
            entry.insert("firstClip", u.first->id);
            entry.insert("firstStart", u.first->start);
            entry.insert("firstTrack", m_state.trackName(u.first->track));
            entry.insert("firstTimecode", m_state.timecode(u.first->start));
        }
        list.append(entry);
    }
    m_textStylesList = list;
    m_textStylesPrint = print;
    m_textStylesKnown = true;
    return list;
}

int Timeline::createTextStyle(int id, int index, const QString &name, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size() || clip->effects[index].type != "text" || name.trimmed().isEmpty())
        return 0;
    const Effect look = lookOf(clip->effects[index], keyTime(*clip, frame < 0 ? clip->start : frame));
    int styleId = 1;
    for (const TimelineState::TextStyle &s : m_state.textStyles)
        styleId = std::max(styleId, s.id + 1);
    const bool ok = editWith(tr("Create Style"), [&](TimelineState &state) {
        state.textStyles.append({styleId, name.trimmed(), look});
        state.find(id)->effects[index].strings.insert("styleId", QString::number(styleId));
    });
    return ok ? styleId : 0;
}

int Timeline::importTextStyle(const QString &name, const Effect &look)
{
    const QString base = name.trimmed();
    if (base.isEmpty() || look.type != QLatin1String("text"))
        return 0;
    QStringList taken;
    int styleId = 1;
    for (const TimelineState::TextStyle &s : m_state.textStyles) {
        if (s.name == base && s.look == look)
            return s.id;
        taken.append(s.name);
        styleId = std::max(styleId, s.id + 1);
    }
    QString unique = base;
    for (int n = 2; taken.contains(unique); ++n)
        unique = QString("%1 %2").arg(base).arg(n);
    const bool ok = editWith(tr("Add Style"), [&](TimelineState &state) { state.textStyles.append({styleId, unique, look}); });
    return ok ? styleId : 0;
}

bool Timeline::setLayerTextStyle(int id, const QVariantList &indexes, int styleId)
{
    const Clip *clip = m_state.find(id);
    if (!clip || (styleId != 0 && !std::any_of(m_state.textStyles.begin(), m_state.textStyles.end(),
                                               [styleId](const TimelineState::TextStyle &s) { return s.id == styleId; })))
        return false;
    return editWith(styleId ? tr("Apply Style") : tr("Unlink Style"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!state.editable(c->track))
            return;
        const TimelineState::TextStyle *style = findTextStyle(state, styleId);
        for (const QVariant &v : indexes) {
            const int i = v.toInt();
            if (i < 0 || i >= c->effects.size() || c->effects[i].type != "text")
                continue;
            if (style)
                wearLook(c->effects[i], style->look, styleId);
            else
                c->effects[i].strings.remove("styleId");
        }
    });
}

bool Timeline::pushTextStyle(int id, int index, qint64 frame)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const int styleId = clip->effects[index].strings.value("styleId").toInt();
    if (!styleId)
        return false;
    const Effect look = lookOf(clip->effects[index], keyTime(*clip, frame < 0 ? clip->start : frame));
    return editWith(tr("Push to Style"), [&](TimelineState &state) {
        TimelineState::TextStyle *style = findTextStyle(state, styleId);
        if (!style)
            return;
        style->look = look;
        // Every layer linked to it, in every graphic of the sequence.
        for (Clip &c : state.clips) {
            if (!state.editable(c.track))
                continue;
            for (Effect &e : c.effects)
                if (e.type == "text" && e.strings.value("styleId").toInt() == styleId)
                    wearLook(e, look, styleId);
        }
    });
}

bool Timeline::syncTextStyle(int id, int index)
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const int styleId = clip->effects[index].strings.value("styleId").toInt();
    return styleId && setLayerTextStyle(id, {index}, styleId);
}

bool Timeline::renameTextStyle(int styleId, const QString &name)
{
    if (name.trimmed().isEmpty())
        return false;
    return editWith(tr("Rename Style"), [&](TimelineState &state) {
        if (TimelineState::TextStyle *style = findTextStyle(state, styleId))
            style->name = name.trimmed();
    });
}

bool Timeline::deleteTextStyle(int styleId)
{
    return editWith(tr("Delete Style"), [&](TimelineState &state) {
        state.textStyles.removeIf([styleId](const TimelineState::TextStyle &s) { return s.id == styleId; });
        // The layers keep their look, unlinked.
        for (Clip &c : state.clips)
            for (Effect &e : c.effects)
                if (e.strings.value("styleId").toInt() == styleId)
                    e.strings.remove("styleId");
    });
}

bool Timeline::textStyleMatches(int id, int index) const
{
    return memo(QStringLiteral("styleMatch:%1:%2").arg(id).arg(index), [&] { return QVariant(textStyleMatchesNow(id, index)); }).toBool();
}

bool Timeline::textStyleMatchesNow(int id, int index) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || index < 0 || index >= clip->effects.size())
        return false;
    const Effect &layer = clip->effects[index];
    const int styleId = layer.strings.value("styleId").toInt();
    for (const TimelineState::TextStyle &s : m_state.textStyles)
        if (s.id == styleId) {
            const Effect look = lookOf(layer, keyTime(*clip, clip->start));
            for (auto it = s.look.params.begin(); it != s.look.params.end(); ++it)
                if (std::abs(look.param(it.key(), 0) - it->value) > 1e-6)
                    return false;
            for (auto it = s.look.strings.begin(); it != s.look.strings.end(); ++it)
                if (look.strings.value(it.key()) != it.value())
                    return false;
            return true;
        }
    return false;
}

QStringList Timeline::fontsInUse() const
{
    QStringList fonts;
    QSet<QString> seen; // a set beside the list (contains() was O(n^2))
    const auto add = [&](const QString &font) {
        if (!seen.contains(font)) {
            seen.insert(font);
            fonts.append(font);
        }
    };
    for (const SequenceEntry &entry : m_sequences) {
        for (const Clip &clip : stateOf(entry).clips)
            for (const Effect &e : clip.effects)
                if (e.type == "text")
                    add(e.strings.value("font", "Noto Sans").toString());
        for (const CaptionStyle &style : stateOf(entry).captionStyles)
            add(style.font);
    }
    std::sort(fonts.begin(), fonts.end(), [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return fonts;
}

int Timeline::replaceFont(const QString &from, const QString &to)
{
    if (from.isEmpty() || to.isEmpty() || from == to)
        return 0;
    QVector<SequenceEntry> next = library();
    int count = 0;
    for (SequenceEntry &entry : next) {
        for (Clip &clip : entry.state.clips)
            for (Effect &e : clip.effects)
                if (e.type == "text" && e.strings.value("font", "Noto Sans").toString() == from) {
                    e.strings["font"] = to;
                    ++count;
                }
        for (CaptionStyle &style : entry.state.captionStyles)
            if (style.font == from) {
                style.font = to;
                ++count;
            }
    }
    if (count > 0)
        editLibrary(tr("Replace Fonts"), next, m_active);
    return count;
}

int Timeline::obsoleteAudioEffects() const
{
    int count = 0;
    for (const SequenceEntry &entry : m_sequences) {
        for (const Clip &clip : stateOf(entry).clips)
            for (const Effect &e : clip.effects)
                count += effects::isObsoleteAudio(e.type);
        for (const Track &track : stateOf(entry).tracks)
            for (const Effect &e : track.effects)
                count += effects::isObsoleteAudio(e.type);
    }
    return count;
}

QVariantMap Timeline::missingEffects() const
{
    int count = 0;
    QStringList types;
    auto scan = [&](const QVector<Effect> &list) {
        for (const Effect &e : list)
            if (!effects::find(e.type)) {
                ++count;
                if (!types.contains(e.type))
                    types.append(e.type);
            }
    };
    for (const SequenceEntry &entry : m_sequences) {
        for (const Clip &clip : stateOf(entry).clips)
            scan(clip.effects);
        for (const Track &track : stateOf(entry).tracks)
            scan(track.effects);
    }
    QStringList names;
    for (const QString &type : types)
        names.append(effects::missingName(type));
    return {{"count", count}, {"names", names}};
}

int Timeline::replaceObsoleteAudioEffects()
{
    QVector<SequenceEntry> next = library();
    int count = 0;
    auto replace = [&count](QVector<Effect> &list) {
        for (Effect &e : list) {
            Effect modern;
            if (effects::modernize(e, &modern)) {
                e = modern;
                ++count;
            }
        }
    };
    for (SequenceEntry &entry : next) {
        for (Clip &clip : entry.state.clips)
            replace(clip.effects);
        for (Track &track : entry.state.tracks)
            replace(track.effects);
    }
    if (count > 0)
        editLibrary(tr("Replace Obsolete Audio Effects"), next, m_active);
    return count;
}

// Layer groups: members carry the group's name, and grouping gathers them
// into one run of the stack at the frontmost member, keeping their order.
bool Timeline::groupLayers(int id, const QVariantList &indexes, const QString &name)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != "title")
        return false;
    QList<int> members;
    for (const QVariant &v : indexes) {
        const int i = v.toInt();
        if (i >= 0 && i < clip->effects.size() && effects::isLayer(clip->effects[i].type) && !members.contains(i))
            members.append(i);
    }
    if (members.isEmpty())
        return false;
    std::sort(members.begin(), members.end());
    const QString group = name.simplified().left(80);
    return editWith(group.isEmpty() ? tr("Ungroup Layers") : tr("Group Layers"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        QVector<Effect> moved;
        for (int i : members) {
            Effect e = c->effects[i];
            if (group.isEmpty())
                e.strings.remove("group");
            else
                e.strings["group"] = group;
            moved.append(e);
        }
        if (group.isEmpty()) {
            for (int k = 0; k < members.size(); ++k)
                c->effects[members[k]] = moved[k];
            return;
        }
        for (int k = members.size() - 1; k >= 0; --k)
            c->effects.removeAt(members[k]);
        const int at = members.last() - (members.size() - 1);
        for (int k = 0; k < moved.size(); ++k)
            c->effects.insert(at + k, moved[k]);
    });
}

bool Timeline::setLayerGroupEnabled(int id, const QString &group, bool enabled)
{
    const Clip *clip = m_state.find(id);
    if (!clip || group.isEmpty())
        return false;
    bool any = false;
    for (const Effect &e : clip->effects)
        any |= e.strings.value("group").toString() == group;
    if (!any)
        return false;
    return editWith(enabled ? tr("Show Group") : tr("Hide Group"), [&](TimelineState &state) {
        for (Effect &e : state.find(id)->effects)
            if (e.strings.value("group").toString() == group)
                e.enabled = enabled;
    });
}

bool Timeline::renameLayerGroup(int id, const QString &from, const QString &to)
{
    const Clip *clip = m_state.find(id);
    const QString name = to.simplified().left(80);
    if (!clip || from.isEmpty() || name.isEmpty() || name == from)
        return false;
    return editWith(tr("Rename Group"), [&](TimelineState &state) {
        for (Effect &e : state.find(id)->effects)
            if (e.strings.value("group").toString() == from)
                e.strings["group"] = name;
    });
}

// A credits roll's travel (text layout of every layer): once per change.
double Timeline::rollDistanceOf(const Clip &clip) const
{
    return memo(QStringLiteral("roll:%1").arg(clip.id),
                [&] { return QVariant(Compositor::rollDistance(clip, 0, QSizeF(m_state.width, m_state.height))); }).toDouble();
}

double Timeline::rollSpeed(int id) const
{
    const Clip *clip = m_state.find(id);
    const Effect *roll = clip ? clip->effect("roll") : nullptr;
    if (!roll)
        return 0;
    const double distance = rollDistanceOf(*clip);
    const double travel = clip->duration - roll->param("preroll", 0) - roll->param("postroll", 0);
    return travel > 0 ? distance / (travel / m_state.fps()) : 0;
}

QVariantMap Timeline::rollRange(int id, bool measure) const
{
    const Clip *clip = m_state.find(id);
    const Effect *roll = clip ? clip->effect("roll") : nullptr;
    if (!roll || !roll->enabled)
        return {};
    const qint64 start = clip->start + qint64(roll->param("preroll", 0));
    const qint64 end = std::max(start + 1, clip->end() - 1 - qint64(roll->param("postroll", 0)));
    QVariantMap out{{"start", start}, {"end", end}};
    if (measure) {
        const double distance = rollDistanceOf(*clip);
        const double frameSize = roll->param("crawl", 0) >= 0.5 ? m_state.width : m_state.height;
        out.insert("view", distance > 0 ? std::clamp(frameSize / (distance + frameSize), 0.05, 1.0) : 1.0);
    }
    return out;
}

bool Timeline::setRollSpeed(int id, double pixelsPerSecond)
{
    const Clip *clip = m_state.find(id);
    const Effect *roll = clip ? clip->effect("roll") : nullptr;
    if (!roll || pixelsPerSecond <= 0)
        return false;
    const double distance = rollDistanceOf(*clip);
    if (distance <= 0)
        return false;
    const qint64 travel = std::max<qint64>(1, std::llround(distance / pixelsPerSecond * m_state.fps()));
    const qint64 wanted = travel + qint64(roll->param("preroll", 0)) + qint64(roll->param("postroll", 0));
    return wanted != clip->duration && trimClip(id, false, wanted - clip->duration, false);
}

// ---- Data-driven graphics ----------------------------------------------------------

QVariantMap Timeline::readDataTable(const QString &path) const
{
    // Read and parsed once per (path, modification time): DataFields asks
    // on every dataPath change and refresh.
    static QHash<QString, QPair<qint64, QVariantMap>> tables;
    const qint64 modified = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    if (const auto it = tables.constFind(path); it != tables.constEnd() && it->first == modified)
        return it->second;
    const QVariantMap table = readDataTableNow(path);
    if (tables.size() > 32)
        tables.clear();
    tables.insert(path, {modified, table});
    return table;
}

QVariantMap Timeline::readDataTableNow(const QString &path)
{
    const datatemplate::Table t = datatemplate::read(path);
    QVariantList rows;
    for (const QStringList &r : t.rows)
        rows.append(r);
    return {{"columns", t.columns}, {"types", t.types}, {"rows", rows}, {"error", t.error}};
}

QVariantList Timeline::templateFields(int id) const
{
    return memo(QStringLiteral("fields:%1").arg(id), [&] { return QVariant(templateFieldsNow(id)); }).toList();
}

QVariantList Timeline::templateFieldsNow(int id) const
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != QLatin1String("title"))
        return {};
    const QVariantMap map = clip->item.value("dataMap").toMap();
    QVariantList out;
    for (const datatemplate::Field &f : datatemplate::fields(*clip))
        out.append(QVariantMap{{"name", f.name}, {"kind", f.kind}, {"value", datatemplate::value(*clip, f)},
                               {"column", map.value(f.name).toString()}});
    return out;
}

bool Timeline::setTemplateField(int id, const QString &field, const QString &value)
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return false;
    for (const datatemplate::Field &f : datatemplate::fields(*clip))
        if (f.name == field) {
            Clip probe = *clip;
            if (!datatemplate::apply(probe, f, value))
                return false;
            return editWith(tr("Change %1").arg(field), [&](TimelineState &state) {
                if (Clip *c = state.find(id); c && state.editable(c->track))
                    datatemplate::apply(*c, f, value);
            });
        }
    return false;
}

bool Timeline::linkDataTable(int id, const QString &path, int row, const QVariantMap &mapping)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != QLatin1String("title"))
        return false;
    if (path.isEmpty())
        return editWith(tr("Unlink Spreadsheet"), [&](TimelineState &state) {
            if (Clip *c = state.find(id)) {
                c->item.remove("dataPath");
                c->item.remove("dataRow");
                c->item.remove("dataMap");
            }
        });
    const datatemplate::Table table = datatemplate::read(path);
    if (!table.error.isEmpty() || row < 0 || row >= table.rows.size()) {
        if (!table.error.isEmpty())
            emit message(table.error);
        return false;
    }
    const QVector<datatemplate::Field> list = datatemplate::fields(*clip);
    const QHash<QString, int> columns = datatemplate::resolve(list, table, mapping);
    QVariantMap map;
    for (auto it = columns.begin(); it != columns.end(); ++it)
        map.insert(it.key(), table.columns[it.value()]);
    return editWith(tr("Link Spreadsheet"), [&](TimelineState &state) {
        Clip *c = state.find(id);
        if (!c || !state.editable(c->track))
            return;
        for (const datatemplate::Field &f : list)
            if (columns.contains(f.name))
                datatemplate::apply(*c, f, table.rows[row].value(columns.value(f.name)));
        c->item.insert("dataPath", path);
        c->item.insert("dataRow", row);
        c->item.insert("dataMap", map);
    });
}

int Timeline::graphicsFromDataTable(int id, const QString &path, const QVariantMap &mapping)
{
    const Clip *clip = m_state.find(id);
    if (!clip || clip->kind != QLatin1String("title"))
        return 0;
    const datatemplate::Table table = datatemplate::read(path);
    if (!table.error.isEmpty() || table.rows.isEmpty()) {
        emit message(table.error.isEmpty() ? tr("The spreadsheet has no rows.") : table.error);
        return 0;
    }
    const QVector<datatemplate::Field> list = datatemplate::fields(*clip);
    const QHash<QString, int> columns = datatemplate::resolve(list, table, mapping);
    if (columns.isEmpty()) {
        emit message(tr("No column matches a field of this graphic: name the columns after its fields."));
        return 0;
    }
    QVariantMap map;
    for (auto it = columns.begin(); it != columns.end(); ++it)
        map.insert(it.key(), table.columns[it.value()]);
    int made = 0;
    editWith(tr("Graphics from Spreadsheet"), [&](TimelineState &state) {
        const Clip source = *state.find(id);
        if (!state.editable(source.track))
            return;
        // The first row fills the graphic itself; the rest follow it.
        qint64 at = source.start;
        for (int r = 0; r < table.rows.size(); ++r) {
            Clip copy = source;
            if (r > 0) {
                copy.id = state.nextId++;
                copy.start = at;
                copy.link = 0;
                copy.group = 0;
                state.clearRange(copy.track, copy.start, copy.end());
            }
            for (const datatemplate::Field &f : list)
                if (columns.contains(f.name))
                    datatemplate::apply(copy, f, table.rows[r].value(columns.value(f.name)));
            copy.item.insert("dataPath", path);
            copy.item.insert("dataRow", r);
            copy.item.insert("dataMap", map);
            if (r == 0)
                *state.find(id) = copy;
            else
                state.clips.append(copy);
            at = copy.end();
            ++made;
        }
    });
    return made;
}

int Timeline::addDataChart(const QString &path, int labelColumn, int valueColumn, bool line, qint64 frame)
{
    const datatemplate::Table table = datatemplate::read(path);
    if (!table.error.isEmpty() || valueColumn < 0 || valueColumn >= table.columns.size()) {
        if (!table.error.isEmpty())
            emit message(table.error);
        return 0;
    }
    QStringList labels;
    QVector<double> values;
    for (const QStringList &r : table.rows) {
        bool ok = false;
        const double v = r.value(valueColumn).trimmed().toDouble(&ok);
        if (!ok)
            continue;
        labels.append(labelColumn >= 0 ? r.value(labelColumn) : QString());
        values.append(v);
        if (values.size() >= 60) // a chart with more bars than that can't be read
            break;
    }
    if (values.isEmpty()) {
        emit message(tr("%1 has no numbers to chart.").arg(table.columns[valueColumn]));
        return 0;
    }
    return addGraphic(datatemplate::chartLayers(labels, values, line, m_state.width, m_state.height), frame, -1,
                      line ? tr("Line Chart") : tr("Bar Chart"));
}
