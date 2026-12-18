#include "keyedlistmodel.h"

#include <QHash>
#include <QJSEngine>
#include <QSet>

#include <algorithm>

KeyedListModel::KeyedListModel(QObject *parent) : QAbstractListModel(parent) {}

int KeyedListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant KeyedListModel::data(const QModelIndex &index, int role) const
{
    if (role != ModelDataRole || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    return QVariant::fromValue(m_rows[index.row()].value);
}

QHash<int, QByteArray> KeyedListModel::roleNames() const
{
    return {{ModelDataRole, "modelData"}};
}

QJSValue KeyedListModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows[row].value : QJSValue();
}

void KeyedListModel::setKeyProperty(const QString &key)
{
    const QStringList path = key.isEmpty() ? QStringList() : key.split('.');
    if (path == m_keyPath)
        return;
    m_keyPath = path;
    emit keyPropertyChanged();
    if (!m_values.isUndefined())
        setValues(m_values);
}

QString KeyedListModel::keyOf(const QJSValue &value) const
{
    QJSValue v = value;
    for (const QString &part : m_keyPath)
        v = v.property(part);
    return v.toString();
}

void KeyedListModel::setValues(const QJSValue &values)
{
    const bool sameArray = values.strictlyEquals(m_values);
    m_values = values;
    QVector<Row> next;
    // A JS array, or a list from C++ (a QVariantList property reads as a
    // sequence, which isn't an Array but has a length and indexes).
    const QJSValue lengthValue = values.isObject() ? values.property("length") : QJSValue();
    QJSEngine *engine = values.isArray() ? nullptr : qjsEngine(this);
    if (engine && lengthValue.isNumber()) {
        // A QVariantList property read from QML is a sequence that reads
        // the property again for each index: n rows built the whole list
        // n times (the History panel's 400 steps took 96 ms on every edit,
        // shown or not). Read once, then hand each row to script.
        const QVariantList list = values.toVariant().toList();
        next.reserve(list.size());
        for (const QVariant &item : list) {
            const QJSValue v = engine->toScriptValue(item);
            next.append({keyOf(v), v, {}, false});
        }
    } else if (values.isArray() || lengthValue.isNumber()) {
        const int length = lengthValue.toInt();
        next.reserve(length);
        for (int i = 0; i < length; ++i) {
            const QJSValue v = values.property(quint32(i));
            next.append({keyOf(v), v, {}, false});
        }
    }
    apply(std::move(next));
    // The array itself is new (readers of `values` need to know) even when
    // no row changed; apply() has already told them when one did.
    if (!sameArray && m_inserted + m_removed + m_updated == 0)
        emit valuesChanged();
}

bool KeyedListModel::sameValue(Row &a, Row &b)
{
    if (a.value.strictlyEquals(b.value))
        return true;
    if (!a.converted) {
        a.variant = a.value.toVariant(QJSValue::ConvertJSObjects);
        a.converted = true;
    }
    if (!b.converted) {
        b.variant = b.value.toVariant(QJSValue::ConvertJSObjects);
        b.converted = true;
    }
    return a.variant == b.variant;
}

void KeyedListModel::reset(QVector<Row> next)
{
    beginResetModel();
    m_removed = int(m_rows.size());
    m_inserted = int(next.size());
    m_rows = std::move(next);
    endResetModel();
}

void KeyedListModel::apply(QVector<Row> next)
{
    m_inserted = m_removed = m_updated = 0;
    const int before = int(m_rows.size());
    // A key that repeats gets its occurrence appended ("k#2"), so rows still
    // match one to one instead of resetting the whole list.
    QHash<QString, int> nextIndex;
    nextIndex.reserve(next.size());
    for (int i = 0; i < next.size(); ++i) {
        if (nextIndex.contains(next[i].key)) {
            int n = 2;
            while (nextIndex.contains(next[i].key + QLatin1Char('#') + QString::number(n)))
                ++n;
            next[i].key += QLatin1Char('#') + QString::number(n);
        }
        nextIndex.insert(next[i].key, i);
    }

    // Many scattered changes cost each view a pass over all its items per
    // removed run or move; past a point one reset is cheaper.
    int runs = 0, removed = 0;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (nextIndex.contains(m_rows[i].key))
            continue;
        ++removed;
        if (i == 0 || nextIndex.contains(m_rows[i - 1].key))
            ++runs;
    }
    int outOfOrder = 0, last = -1;
    for (const Row &row : std::as_const(m_rows)) {
        const int at = nextIndex.value(row.key, -1);
        if (at < 0)
            continue;
        if (at < last)
            ++outOfOrder;
        else
            last = at;
    }
    const int limit = std::max(32, int(m_rows.size()) / 8);
    if (before > 0 && runs + outOfOrder > limit) {
        reset(std::move(next));
        if (m_rows.size() != before)
            emit countChanged();
        emit valuesChanged();
        return;
    }

    // Rows that went, in contiguous runs from the end.
    if (removed > 0) {
        for (int i = int(m_rows.size()) - 1; i >= 0;) {
            if (nextIndex.contains(m_rows[i].key)) {
                --i;
                continue;
            }
            int first = i;
            while (first > 0 && !nextIndex.contains(m_rows[first - 1].key))
                --first;
            beginRemoveRows({}, first, i);
            m_rows.remove(first, i - first + 1);
            endRemoveRows();
            m_removed += i - first + 1;
            i = first - 1;
        }
    }
    QSet<QString> present;
    present.reserve(m_rows.size());
    for (const Row &row : std::as_const(m_rows))
        present.insert(row.key);
    // Walk the new order: matching rows stay (updated if changed), rows
    // further down move up (few, or we'd have reset), new keys insert.
    for (int i = 0; i < next.size(); ++i) {
        if (i < m_rows.size() && m_rows[i].key == next[i].key) {
            if (!sameValue(m_rows[i], next[i])) {
                m_rows[i] = next[i];
                ++m_updated;
                emit dataChanged(index(i), index(i), {ModelDataRole});
            } else {
                m_rows[i].value = next[i].value;
            }
            continue;
        }
        if (present.contains(next[i].key)) {
            int from = i + 1;
            while (from < m_rows.size() && m_rows[from].key != next[i].key)
                ++from;
            beginMoveRows({}, from, from, {}, i);
            m_rows.move(from, i);
            endMoveRows();
            if (!sameValue(m_rows[i], next[i])) {
                m_rows[i] = next[i];
                ++m_updated;
                emit dataChanged(index(i), index(i), {ModelDataRole});
            } else {
                m_rows[i].value = next[i].value;
            }
            continue;
        }
        int end = i;
        while (end + 1 < next.size() && !present.contains(next[end + 1].key))
            ++end;
        beginInsertRows({}, i, end);
        // One shift for the whole run, not one per row.
        m_rows.insert(i, end - i + 1, Row());
        for (int k = i; k <= end; ++k)
            m_rows[k] = next[k];
        endInsertRows();
        m_inserted += end - i + 1;
        i = end;
    }
    if (m_rows.size() != before)
        emit countChanged();
    if (m_inserted + m_removed + m_updated > 0)
        emit valuesChanged();
}
