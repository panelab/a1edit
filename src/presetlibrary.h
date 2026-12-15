#pragma once
#include <QJsonArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <functional>
#include <QQuickAsyncImageProvider>
#include <QVariantList>
class Timeline;
class PresetLibrary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList presets READ presets NOTIFY changed)
    Q_PROPERTY(QVariantList builtInPresets READ builtInPresets CONSTANT)
    Q_PROPERTY(QVariantList templates READ templates NOTIFY changed)
    Q_PROPERTY(QVariantList looks READ looks NOTIFY changed)
    Q_PROPERTY(QVariantList customBins READ customBins NOTIFY changed)
    Q_PROPERTY(QStringList templateFolders READ templateFolders NOTIFY changed)
    Q_PROPERTY(QVariantList stylePresets READ stylePresets NOTIFY changed)
    Q_PROPERTY(QString stylePresetFolder READ stylePresetDir CONSTANT)
    Q_PROPERTY(QVariantList localStyles READ localStyles NOTIFY localStylesChanged)
public:
    explicit PresetLibrary(Timeline *timeline, const QString &directory = {}, QObject *parent = nullptr);
    QVariantList presets() const;
    QVariantList builtInPresets() const;
    QVariantList templates() const;
    QStringList templateFolders() const;
    Q_INVOKABLE bool addTemplateFolder(const QString &folder);
    Q_INVOKABLE bool removeTemplateFolder(const QString &folder);
    QVariantList looks() const;
    Q_INVOKABLE QString importLook(const QString &path);
    Q_INVOKABLE bool saveLumetriCube(const QString &path, const QVariantMap &values, const QVariantMap &strings);
    Q_INVOKABLE bool savePreset(const QString &name, int clipId, const QVariantList &indexes, const QString &type = "scale", const QString &description = {});
    Q_INVOKABLE bool setPresetProperties(const QString &path, const QString &name, const QString &type, const QString &description);
    Q_INVOKABLE bool applyPreset(const QString &path, const QVariantList &clipIds);
    Q_INVOKABLE bool applyLook(const QString &path, const QVariantList &clipIds);
    Q_INVOKABLE bool deletePreset(const QString &path);
    Q_INVOKABLE bool saveTemplate(const QString &name, int clipId);
    Q_INVOKABLE int insertTemplate(const QString &path, qint64 frame);
    Q_INVOKABLE bool deleteTemplate(const QString &path);
    Q_INVOKABLE QString templateThumbnail(const QString &path, double at = -1);
    Q_INVOKABLE bool setTemplateKeywords(const QString &path, const QStringList &keywords);
    Q_INVOKABLE QString copyTemplate(const QString &path, const QString &folder, bool move);
    Q_INVOKABLE bool exportTemplate(const QString &path, int clipId);
    Q_INVOKABLE QString installTemplate(const QString &path);
    QVariantList customBins() const;
    Q_INVOKABLE int newCustomBin(const QString &name);
    Q_INVOKABLE bool renameCustomBin(int bin, const QString &name);
    Q_INVOKABLE bool deleteCustomBin(int bin);
    Q_INVOKABLE bool addToCustomBin(int bin, const QString &key);
    Q_INVOKABLE bool removeFromCustomBin(int bin, const QString &key);
    Q_INVOKABLE QString importPremierePresets(const QString &path);
    Q_INVOKABLE bool exportPresetPack(const QString &path, const QStringList &presetPaths = {});
    Q_INVOKABLE QString importPresetPack(const QString &path);
    QVariantList stylePresets() const;
    Q_INVOKABLE QString saveStylePreset(const QString &name, const QString &category, const QVariantMap &style);
    Q_INVOKABLE bool deleteStylePreset(const QString &path);
    Q_INVOKABLE bool renameStylePreset(const QString &path, const QString &name);
    Q_INVOKABLE void revealStylePresets() const;
    struct Imported {
        QString name;
        QJsonArray effects;
        QStringList skipped;
    };
    static QList<Imported> parsePremierePresets(const QByteArray &xml, double fps);
    QVariantList localStyles() const;
    Q_INVOKABLE bool saveLocalStyle(int styleId);
    Q_INVOKABLE int useLocalStyle(int index, int clipId = 0, const QVariantList &indexes = {});
    Q_INVOKABLE bool deleteLocalStyle(int index);
    Q_INVOKABLE QString textStyleThumbnail(int styleId);
signals:
    void localStylesChanged(); void changed(); void message(const QString &text);
private:
    void announceChanged(); void announceLocalStyles();
    QString presetDir() const;
    QString templateDir() const;
    QString lookDir() const;
    QString stylePresetDir() const;
    QString customBinsFile() const;
    QString templateFoldersFile() const;
    QString localStylesFile() const;
    QJsonArray readLocalStyles() const;
    bool writeCustomBins(const QJsonArray &bins);
    static QJsonObject readJson(const QString &path);
    static bool writeJson(const QString &path, const QJsonObject &json);
    static QString fileNameFor(const QString &directory, const QString &name);
    Timeline *m_timeline;
    QString m_directory;
    QVariantList presetsNow() const;
    QVariantList stylePresetsNow() const;
    QVariantList looksNow() const;
    QVariantList customBinsNow() const;
    QVariantList localStylesNow() const;
    QVariantList cachedList(const char *key, const std::function<QVariantList()> &make) const;
    struct Cached {
        QVariantList list;
        quint64 epoch = 0;
        QElapsedTimer read;
    };
    mutable QHash<QString, Cached> m_lists; quint64 m_epoch = 0; mutable QVariantList m_templates; mutable QElapsedTimer m_templatesRead;
    struct TemplateEntry {
        qint64 size = -1;
        qint64 modified = 0;
        QVariantMap entry;
    };
    mutable QHash<QString, TemplateEntry> m_templateEntries;
};
class TemplateThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
class StyleThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
