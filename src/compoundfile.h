#pragma once
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>
class CompoundFile {
public:
    CompoundFile();
    int addStorage(int parent, const QString &name, const QByteArray &clsid = {});
    void addStream(int parent, const QString &name, const QByteArray &data); void setClassId(int storage, const QByteArray &clsid);
    QByteArray save(const QByteArray &headerClsid = {}) const;
private:
    struct Entry {
        QString name;
        int type = 0;
        int parent = -1;
        QByteArray clsid;
        QByteArray data;
        QVector<int> children;
    };
    QVector<Entry> m_entries;
};
class CompoundReader {
public:
    bool open(const QByteArray &bytes);
    int child(int storage, const QString &name) const;
    QByteArray classId(int entry) const;
    QByteArray stream(int entry) const;
    int count() const { return int(m_entries.size()); }
private:
    struct Entry {
        QString name;
        int type = 0;
        quint32 left = 0, right = 0, child = 0, start = 0; quint64 size = 0;
        QByteArray clsid;
        QHash<QString, int> children;
    };
    QByteArray chain(quint32 start, quint64 size, bool mini) const;
    QByteArray m_bytes;
    int m_sector = 512;
    quint32 m_miniCutoff = 4096;
    QVector<quint32> m_fat, m_miniFat;
    QByteArray m_mini;
    QVector<Entry> m_entries;
};
