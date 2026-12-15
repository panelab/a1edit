#pragma once
#include <QAbstractListModel>
#include <QJSValue>
#include <QStringList>
#include <QVector>
class KeyedListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QJSValue values READ values WRITE setValues NOTIFY valuesChanged)
    Q_PROPERTY(QString keyProperty READ keyProperty WRITE setKeyProperty NOTIFY keyPropertyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int lastInserted READ lastInserted NOTIFY valuesChanged)
    Q_PROPERTY(int lastRemoved READ lastRemoved NOTIFY valuesChanged)
    Q_PROPERTY(int lastUpdated READ lastUpdated NOTIFY valuesChanged)
public:
    enum Role { ModelDataRole = Qt::UserRole + 1 };
    explicit KeyedListModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    QJSValue values() const { return m_values; }
    void setValues(const QJSValue &values);
    QString keyProperty() const { return m_keyPath.join('.'); }
    void setKeyProperty(const QString &key);
    int count() const { return int(m_rows.size()); }
    int lastInserted() const { return m_inserted; }
    int lastRemoved() const { return m_removed; }
    int lastUpdated() const { return m_updated; }
    Q_INVOKABLE QJSValue get(int row) const;
    struct Row {
        QString key;
        QJSValue value;
        QVariant variant;
        bool converted = false;
    };
    void apply(QVector<Row> next);
signals:
    void valuesChanged(); void keyPropertyChanged(); void countChanged();
private:
    QString keyOf(const QJSValue &value) const;
    static bool sameValue(Row &a, Row &b);
    void reset(QVector<Row> next);
    QJSValue m_values;
    QStringList m_keyPath;
    QVector<Row> m_rows;
    int m_inserted = 0;
    int m_removed = 0;
    int m_updated = 0;
};
