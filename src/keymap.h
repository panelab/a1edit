#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVariantList>
#include <QJsonObject>

// Keyboard shortcuts, remappable like Premiere's Keyboard Shortcuts dialog.
// QML defines each command with its default keys at startup; changes are
// saved to ~/.config/a1edit/keyboard.json as overrides of the defaults.
class Keymap : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList bindings READ bindings NOTIFY changed)
    Q_PROPERTY(QVariantList commands READ commands NOTIFY changed)
    // Bumps on every change. QML that only needs to re-run when keys change
    // depends on this instead of reading (and copying) the whole `bindings`.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // Keyboard layout presets: the built-in default first, then the ones I
    // saved, and the one in use ("" once I've changed a key since loading one).
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString currentPreset READ currentPreset NOTIFY changed)
    // Mouse buttons past left and right (middle, back, forward, extras) can
    // be shortcuts too, written "Shift+Mouse4". Off while a dialog or menu
    // has the input, so the Keyboard Shortcuts dialog can record them.
    Q_PROPERTY(bool mouseShortcutsEnabled MEMBER m_mouseEnabled NOTIFY mouseShortcutsEnabledChanged)

public:
    explicit Keymap(const QString &file = {}, QObject *parent = nullptr);

    QVariantList bindings() const; // [{id, sequence}] for every active key
    QVariantList commands() const; // [{id, label, category, keys, defaults, modified}]
    int revision() const { return m_revision; }
    ~Keymap() override;

    Q_INVOKABLE void define(const QString &id, const QString &label, const QString &category,
                            const QStringList &defaults);
    // Every command at once ([{id, label, category, keys}]), telling QML
    // once rather than per command.
    Q_INVOKABLE void defineAll(const QVariantList &list);
    // The same list as `commands`, as a plain copy: QML loops over the
    // property re-read it for every element.
    Q_INVOKABLE QVariantList commandList() const { return commands(); }
    Q_INVOKABLE QStringList keys(const QString &id) const;
    Q_INVOKABLE QString shortcutText(const QString &id) const; // for menus
    Q_INVOKABLE void setKeys(const QString &id, const QStringList &keys);
    Q_INVOKABLE void addKey(const QString &id, const QString &sequence);
    Q_INVOKABLE void removeKey(const QString &id, const QString &sequence);
    Q_INVOKABLE QString commandFor(const QString &sequence) const;
    // {sequence: id} for the active keys of commands whose id starts with
    // `prefix` (a panel's panel.<name>. commands), for PanelKeys.
    Q_INVOKABLE QVariantMap prefixMap(const QString &prefix) const;
    // Panel commands (panel.<name>.*) only work while their panel has the
    // keyboard, so a key clashes only within the same scope: the panel's
    // name, or "" for the application. conflictFor gives the other command
    // in `id`'s scope that has `sequence`, or "".
    Q_INVOKABLE static QString scopeOf(const QString &id);
    Q_INVOKABLE QString conflictFor(const QString &id, const QString &sequence) const;
    // Every command with its keys as tab-separated text, for the Clipboard button.
    Q_INVOKABLE QString listText() const;
    Q_INVOKABLE static void copyText(const QString &text);
    Q_INVOKABLE static int keyboardModifiers();
    Q_INVOKABLE QString labelFor(const QString &id) const;
    Q_INVOKABLE void resetCommand(const QString &id);
    Q_INVOKABLE void resetAll();
    // Turns a key press from QML into a portable sequence, or "" for a lone modifier.
    Q_INVOKABLE static QString sequenceFor(int key, int modifiers);
    Q_INVOKABLE static QString nativeText(const QString &sequence);
    // A mouse button (Qt::MouseButton flag, not left or right) with the
    // modifiers held, as a sequence ("Ctrl+Mouse4"); "" for left and right.
    Q_INVOKABLE static QString mouseSequenceFor(int button, int modifiers);
    static bool isMouseSequence(const QString &sequence);

    QStringList presets() const;
    QString currentPreset() const { return m_preset; }
    static QString defaultPresetName();
    // Saves the keys in use under a name (Save As), replacing one of that name.
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool loadPreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    // A preset file: {"a1editKeyboard": 1, "name", "keys": {id: [keys]}}
    // with every command's keys, so it reads the same on any version; a
    // path ending in .kys writes Premiere's XML layout instead (commands as
    // cmd.<id>, keys as Windows virtual keys with modifier flags).
    // Saved presets are .kys files in Documents/A1Edit/<version>/
    // Profile-<user>/<Win|Mac|Linux>/, as Premiere keeps them.
    Q_INVOKABLE bool exportTo(const QString &path, const QString &name = {}) const;
    // Applies a preset file (or a bare {id: [keys]} object), keeps it as a
    // named preset, and returns its name, or "" when the file isn't one.
    Q_INVOKABLE QString importFrom(const QString &path);
    QJsonObject snapshot() const; // every command's keys
    QString presetFolder() const { return presetDirectory(); }
    // Premiere's .kys XML for these keys, and back ({id: [keys]}, empty
    // when it isn't one). Commands known by Premiere's names map to mine.
    static QByteArray toKys(const QJsonObject &keys, const QString &name);
    static QJsonObject fromKys(const QByteArray &xml, QString *name = nullptr);

signals:
    void changed();
    void mouseShortcutsEnabledChanged();
    // A bound mouse button was pressed: run `id` as its key would.
    void mouseShortcut(const QString &id, const QString &sequence);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_mouseEnabled = true;

signals:
    void presetsChanged();

private:
    struct Command {
        QString id;
        QString label;
        QString category;
        QStringList defaults;
        QStringList keys;
    };
    void load();
    void save();
    void apply(const QJsonObject &keys);
    QString presetDirectory() const;
    QString presetFile(const QString &name) const;
    QString legacyPresetDirectory() const; // where .json presets used to go
    QString legacyPresetFile(const QString &name) const;
    QJsonObject presetKeys(const QString &name) const;
    int indexOf(const QString &id) const;
    void invalidate();
    void ensureCache() const;
    void scheduleSave();

    // Built on first read after a change: QML reads `bindings` from many
    // places (every menu item) and mouse presses look sequences up here.
    mutable bool m_cacheValid = false;
    mutable QVariantList m_bindingsCache;
    mutable QVariantList m_commandsCache;
    mutable QHash<QString, QString> m_bySequence; // first command per sequence
    QHash<QString, int> m_index;                  // id -> m_commands index, kept as commands are defined
    int m_revision = 0;
    QTimer m_saveTimer; // keyboard.json writes are batched
    mutable QStringList m_presetsCache;
    mutable bool m_presetsValid = false;

    QString m_file;
    bool m_profile = false; // presets in Documents, as Premiere keeps them
    QList<Command> m_commands;
    QHash<QString, QStringList> m_overrides;
    QString m_preset;
};
