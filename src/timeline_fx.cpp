// Small Timeline queries for the effect editors (Effect Controls, the
// Program Monitor's mask overlay): what they need from a clip on every
// edit, without turning the whole clip into a map for JS.
#include "timeline.h"

#include <QCryptographicHash>

QString Timeline::layerPlaceKey(int id, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {};
    // The values as clip() shows them (at the clip's start), raw into a
    // hash: the key only has to change when one of them does.
    const double time = keyTime(*clip, clip->start);
    QByteArray bytes;
    bytes.reserve(1024);
    const auto addNumber = [&bytes](double v) { bytes.append(reinterpret_cast<const char *>(&v), sizeof(v)); };
    addNumber(id);
    addNumber(double(clip->start));
    addNumber(clip->track);
    addNumber(clip->speed);
    addNumber(double(clip->in));
    addNumber(m_state.width);
    addNumber(m_state.height);
    bool animated = false;
    const Param missing;
    for (const Effect &effect : clip->effects) {
        bytes.append(effect.type.toUtf8());
        bytes.append(effect.enabled ? '\1' : '\0');
        const EffectDef *def = effects::find(effect.type);
        if (!def)
            continue;
        for (const ParamDef &p : def->params) {
            if (p.key.startsWith(QLatin1StringView("mask")))
                continue;
            const auto found = effect.params.constFind(p.key);
            const bool has = found != effect.params.constEnd();
            addNumber(has ? found->at(time) : p.defaultValue);
            animated = animated || (has && found->animated());
        }
    }
    if (animated)
        addNumber(double(frame));
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Md5).toHex());
}

QVariantMap Timeline::effectValues(int id, int effect, const QStringList &keys, qint64 frame) const
{
    const Clip *clip = m_state.find(id);
    if (!clip)
        return {{"index", -1}, {"values", QVariantMap()}};
    int at = effect >= 0 && effect < clip->effects.size() ? effect : -1;
    if (at < 0)
        for (int i = 0; i < clip->effects.size() && at < 0; ++i)
            if (clip->effects[i].type == QLatin1StringView("opacity"))
                at = i;
    QVariantMap values;
    if (at < 0) {
        for (const QString &key : keys)
            values.insert(key, 0.0);
        return {{"index", -1}, {"values", values}};
    }
    const Effect &fx = clip->effects[at];
    const EffectDef *def = effects::find(fx.type);
    const double time = keyTime(*clip, frame < 0 ? clip->start : frame);
    for (const QString &key : keys) {
        double value = 0;
        if (def)
            for (const ParamDef &p : def->params)
                if (p.key == key) {
                    const auto found = fx.params.constFind(key);
                    value = found != fx.params.constEnd() ? found->at(time) : p.defaultValue;
                    break;
                }
        values.insert(key, value);
    }
    return {{"index", at}, {"values", values}};
}
