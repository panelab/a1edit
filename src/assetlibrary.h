#pragma once
#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
class MediaPool;
class Timeline;
class AssetLibrary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    Q_PROPERTY(QString defaultFolder READ defaultFolder CONSTANT)
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY folderChanged)
public:
    AssetLibrary(Timeline *timeline, MediaPool *pool, QObject *parent = nullptr);
    QString folder() const { return m_folder; }
    void setFolder(const QString &folder);
    static QString defaultFolder();
    QVariantList items() const { return m_items; }
    QString author() const;
    void setAuthor(const QString &author);
    Q_INVOKABLE QString addFile(const QString &path, const QString &name = {});
    Q_INVOKABLE bool addFileLater(const QString &path, const QString &name = {});
    Q_INVOKABLE QString addPalette(const QString &name, const QStringList &colors);
    Q_INVOKABLE bool setPaletteColors(const QString &id, const QStringList &colors);
    Q_INVOKABLE QString addClip(int clipId);
    Q_INVOKABLE QString addTextStyle(int styleId);
    Q_INVOKABLE bool rename(const QString &id, const QString &name);
    Q_INVOKABLE bool remove(const QString &id);
    Q_INVOKABLE QVariantMap item(const QString &id) const;
    Q_INVOKABLE int insert(const QString &id, qint64 frame, int track = -1);
    Q_INVOKABLE int importTextStyle(const QString &id);
    Q_INVOKABLE bool applyTextStyle(const QString &id, int clipId, const QVariantList &layers);
    Q_INVOKABLE bool applyColor(const QString &color, int clipId, int layer);
    Q_INVOKABLE void refresh();
signals:
    void folderChanged(); void itemsChanged(); void message(const QString &text); void fileAdded(const QString &id);
private:
    struct Scan {
        QHash<QString, qint64> stamps;
        QHash<QString, QVariantMap> items;
        bool unchanged = false;
    };
    static Scan scan(const QString &itemsDir, const QString &assetsDir, const QHash<QString, qint64> &known, const QHash<QString, QVariantMap> &cached);
    void applyScan(const Scan &found); void refreshLater();
    QHash<QString, QVariantMap> m_byId;
    QHash<QString, int> m_index;
    bool m_scanning = false;
    QString saveItem(QVariantMap item);
    QString itemsDir() const;
    QString assetsDir() const;
    Timeline *m_timeline; MediaPool *m_pool;
    QString m_folder;
    QString m_author;
    QVariantList m_items;
    QHash<QString, qint64> m_stamps;
    QFileSystemWatcher m_watcher;
    QTimer m_poll;
};
