#pragma once

#include <QJsonArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <functional>
#include <QQuickAsyncImageProvider>
#include <QVariantList>

class Timeline;

// Effect presets and graphics templates on disk (JSON, in the user's data
// folder), plus the built-in templates compiled into the app, and an
// importer for Premiere Pro's .prfpst effect presets.
class PresetLibrary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList presets READ presets NOTIFY changed)
    // The built-in audio chains (Enhance Speech, Podcast Cleanup...), listed
    // like presets, with "builtin:<key>" paths applyPreset() knows.
    Q_PROPERTY(QVariantList builtInPresets READ builtInPresets CONSTANT)
    Q_PROPERTY(QVariantList templates READ templates NOTIFY changed)
    // Lumetri looks: the built-in .cube files and the ones I've imported.
    Q_PROPERTY(QVariantList looks READ looks NOTIFY changed)
    // The Effects panel's custom bins: [{name, items: [keys]}], an item key
    // being "e:type" (effect), "t:type" (transition) or "p:path" (preset).
    Q_PROPERTY(QVariantList customBins READ customBins NOTIFY changed)
    // Local template folders (Graphics Studio' Browse > Local Templates
    // Folder): templates read in place from folders of my choosing.
    Q_PROPERTY(QStringList templateFolders READ templateFolders NOTIFY changed)
    // Color Mode's Style Presets I saved: [{name, category, path, modules,
    // values, lookPath}], each a JSON file in stylePresetFolder.
    Q_PROPERTY(QVariantList stylePresets READ stylePresets NOTIFY changed)
    Q_PROPERTY(QString stylePresetFolder READ stylePresetDir CONSTANT)
    // Local Styles (Premiere 26): text styles kept outside any project, for
    // use in every project: [{name}], in the order saved.
    Q_PROPERTY(QVariantList localStyles READ localStyles NOTIFY localStylesChanged)

public:
    explicit PresetLibrary(Timeline *timeline, const QString &directory = {}, QObject *parent = nullptr);

    QVariantList presets() const;   // [{name, path, video, effects: [names], type, description}]
    QVariantList builtInPresets() const;
    QVariantList templates() const; // [{name, path, builtIn, description, seconds, folder}]
    QStringList templateFolders() const;
    Q_INVOKABLE bool addTemplateFolder(const QString &folder);
    Q_INVOKABLE bool removeTemplateFolder(const QString &folder);
    QVariantList looks() const;     // [{name, path, builtIn, folder}]
    // Copies a .cube into the looks folder after checking it reads; returns
    // the new path, or empty with a message.
    Q_INVOKABLE QString importLook(const QString &path);
    // Lumetri's Save .cube: the grade in `values` and `strings` (a Lumetri
    // effect's numbers and curves, as the panel holds them) as a 3D LUT.
    Q_INVOKABLE bool saveLumetriCube(const QString &path, const QVariantMap &values, const QVariantMap &strings);

    // type is Premiere's preset type: "scale", "in" or "out" (anchor to the
    // In or Out Point), with an optional description.
    Q_INVOKABLE bool savePreset(const QString &name, int clipId, const QVariantList &indexes,
                                const QString &type = "scale", const QString &description = {});
    Q_INVOKABLE bool saveTrackPreset(const QString &name, int track, const QString &description = {});
    // Effects panel > Preset Properties: a saved preset's name, type and
    // description changed in place (its effects kept).
    Q_INVOKABLE bool setPresetProperties(const QString &path, const QString &name, const QString &type,
                                         const QString &description);
    Q_INVOKABLE bool applyPreset(const QString &path, const QVariantList &clipIds);
    // Color Studio Presets: a Color Studio using the look, added to each clip.
    Q_INVOKABLE bool applyLook(const QString &path, const QVariantList &clipIds);
    Q_INVOKABLE bool deletePreset(const QString &path);
    Q_INVOKABLE bool saveTemplate(const QString &name, int clipId);
    Q_INVOKABLE int insertTemplate(const QString &path, qint64 frame);
    Q_INVOKABLE bool deleteTemplate(const QString &path);
    // Graphics Templates panel: a still of the template partway through, at
    // the sequence's shape, as a file URL (cached by the template's path and
    // date). Empty when it can't be drawn.
    // `at` (0..1) picks another point in it: the panel's hover animation.
    Q_INVOKABLE QString templateThumbnail(const QString &path, double at = -1);
    // A template's keywords (searched with its name), written into the file;
    // built-in templates can't be changed.
    Q_INVOKABLE bool setTemplateKeywords(const QString &path, const QStringList &keywords);
    // Copies (or moves) a template into My Templates ("") or a local
    // templates folder; returns the new path, empty on failure. Built-in
    // templates copy but don't move.
    Q_INVOKABLE QString copyTemplate(const QString &path, const QString &folder, bool move);
    // Export As Motion Graphics Template: a graphic in A1Edit's own
    // template format (.pgt, JSON: layers with keyframes in seconds, the
    // fonts it needs), and Install Motion Graphics Template, which checks
    // one and copies it in among the templates. Adobe's .mogrt holds After
    // Effects projects, which I can't play.
    Q_INVOKABLE bool exportTemplate(const QString &path, int clipId);
    Q_INVOKABLE QString installTemplate(const QString &path);
    QVariantList customBins() const;
    Q_INVOKABLE int newCustomBin(const QString &name); // returns its index
    Q_INVOKABLE bool renameCustomBin(int bin, const QString &name);
    Q_INVOKABLE bool deleteCustomBin(int bin);
    Q_INVOKABLE bool addToCustomBin(int bin, const QString &key);
    Q_INVOKABLE bool removeFromCustomBin(int bin, const QString &key);
    // Imports every preset in a Premiere .prfpst file; returns a short report.
    Q_INVOKABLE QString importPremierePresets(const QString &path);
    // Preset packs: the effect presets at `presetPaths` (all of them when
    // empty) in one .a1presets file (JSON), which Import Presets reads back
    // beside Premiere's .prfpst.
    Q_INVOKABLE bool exportPresetPack(const QString &path, const QStringList &presetPaths = {});
    Q_INVOKABLE QString importPresetPack(const QString &path);
    QVariantList stylePresets() const;
    // Saves a Style operation's modules and values ({modules, values,
    // lookPath}) as a preset; returns its file.
    Q_INVOKABLE QString saveStylePreset(const QString &name, const QString &category, const QVariantMap &style);
    Q_INVOKABLE bool deleteStylePreset(const QString &path);
    Q_INVOKABLE bool renameStylePreset(const QString &path, const QString &name);
    // Opens the folder in the file manager (Manage Style Presets).
    Q_INVOKABLE void revealStylePresets() const;

    // The parsing half of the importer, without saving: for tests.
    struct Imported {
        QString name;
        QJsonArray effects;
        QStringList skipped;
    };
    static QList<Imported> parsePremierePresets(const QByteArray &xml, double fps);

    QVariantList localStyles() const;
    // Saves this project's text style to Local Styles (one of that name is
    // replaced).
    Q_INVOKABLE bool saveLocalStyle(int styleId);
    // Brings Local Style `index` into the project (Timeline::importTextStyle)
    // and links the text layers `indexes` of graphic `clipId` to it (none:
    // just adds it). Returns the project style's id, 0 on failure.
    Q_INVOKABLE int useLocalStyle(int index, int clipId = 0, const QVariantList &indexes = {});
    Q_INVOKABLE bool deleteLocalStyle(int index);
    // A small picture of a text style ("Aa" in its font, fill, stroke and
    // shadow) for the style dropdown, as a file URL, cached on disk by the
    // look. `styleId` is a project style; empty when it can't be drawn.
    Q_INVOKABLE QString textStyleThumbnail(int styleId);

signals:
    void localStylesChanged();
    void changed();
    void message(const QString &text);

private:
    void announceChanged();
    void announceLocalStyles();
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
    // templates(): the last list and when it was made, and each file's
    // entry while its size and time hold (empty: not a template).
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
    mutable QHash<QString, Cached> m_lists;
    quint64 m_epoch = 0; // bumped by every change made here
    mutable QVariantList m_templates;
    mutable QElapsedTimer m_templatesRead;
    struct TemplateEntry {
        qint64 size = -1;
        qint64 modified = 0;
        QVariantMap entry;
    };
    mutable QHash<QString, TemplateEntry> m_templateEntries;
};

// image://templthumb/…: a graphics template's thumbnail drawn on a worker
// (PresetLibrary::templateThumbnail hands these out until it's saved).
class TemplateThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};

// image://stylethumb/: a text style's swatch, drawn on a worker and kept as
// a PNG in the cache (PresetLibrary::textStyleThumbnail hands these out).
class StyleThumbProvider : public QQuickAsyncImageProvider {
public:
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;
};
