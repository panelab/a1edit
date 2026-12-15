#pragma once
#include <QHash>
#include <QObject>
#include <QTimer>
#include <QStringList>
#include <QVariantList>
#include <QJsonObject>
class Keymap : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList bindings READ bindings NOTIFY changed)
    Q_PROPERTY(QVariantList commands READ commands NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QStringList presets READ presets NOTIFY presetsChanged)
    Q_PROPERTY(QString currentPreset READ currentPreset NOTIFY changed)
    Q_PROPERTY(bool mouseShortcutsEnabled MEMBER m_mouseEnabled NOTIFY mouseShortcutsEnabledChanged)
public:
    explicit Keymap(const QString &file = {}, QObject *parent = nullptr);
    QVariantList bindings() const;
    QVariantList commands() const;
    int revision() const { return m_revision; }
    ~Keymap() override;
    Q_INVOKABLE void define(const QString &id, const QString &label, const QString &category, const QStringList &defaults);
    Q_INVOKABLE void defineAll(const QVariantList &list);
    Q_INVOKABLE QVariantList commandList() const { return commands(); }
    Q_INVOKABLE QStringList keys(const QString &id) const;
    Q_INVOKABLE QString shortcutText(const QString &id) const;
    Q_INVOKABLE void setKeys(const QString &id, const QStringList &keys);
    Q_INVOKABLE void addKey(const QString &id, const QString &sequence);
    Q_INVOKABLE void removeKey(const QString &id, const QString &sequence);
    Q_INVOKABLE QString commandFor(const QString &sequence) const;
    Q_INVOKABLE QVariantMap prefixMap(const QString &prefix) const;
    Q_INVOKABLE static QString scopeOf(const QString &id);
    Q_INVOKABLE QString conflictFor(const QString &id, const QString &sequence) const;
    Q_INVOKABLE QString listText() const;
    Q_INVOKABLE static void copyText(const QString &text);
    Q_INVOKABLE static int keyboardModifiers();
    Q_INVOKABLE QString labelFor(const QString &id) const;
    Q_INVOKABLE void resetCommand(const QString &id);
    Q_INVOKABLE void resetAll();
    Q_INVOKABLE static QString sequenceFor(int key, int modifiers);
    Q_INVOKABLE static QString nativeText(const QString &sequence);
    Q_INVOKABLE static QString mouseSequenceFor(int button, int modifiers);
    static bool isMouseSequence(const QString &sequence);
    QStringList presets() const;
    QString currentPreset() const { return m_preset; }
    static QString defaultPresetName();
    Q_INVOKABLE bool savePreset(const QString &name);
    Q_INVOKABLE bool loadPreset(const QString &name);
    Q_INVOKABLE bool deletePreset(const QString &name);
    Q_INVOKABLE bool exportTo(const QString &path, const QString &name = {}) const;
    Q_INVOKABLE QString importFrom(const QString &path);
    QJsonObject snapshot() const;
    QString presetFolder() const { return presetDirectory(); }
    static QByteArray toKys(const QJsonObject &keys, const QString &name);
    static QJsonObject fromKys(const QByteArray &xml, QString *name = nullptr);
signals:
    void changed(); void mouseShortcutsEnabledChanged(); void mouseShortcut(const QString &id, const QString &sequence);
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
    void load(); void save(); void apply(const QJsonObject &keys);
    QString presetDirectory() const;
    QString presetFile(const QString &name) const;
    QString legacyPresetDirectory() const;
    QString legacyPresetFile(const QString &name) const;
    QJsonObject presetKeys(const QString &name) const;
    int indexOf(const QString &id) const;
    void invalidate(); void ensureCache() const; void scheduleSave(); mutable bool m_cacheValid = false;
    mutable QVariantList m_bindingsCache; mutable QVariantList m_commandsCache; mutable QHash<QString, QString> m_bySequence;
    QHash<QString, int> m_index;
    int m_revision = 0;
    QTimer m_saveTimer;
    mutable QStringList m_presetsCache; mutable bool m_presetsValid = false;
    QString m_file;
    bool m_profile = false;
    QList<Command> m_commands;
    QHash<QString, QStringList> m_overrides;
    QString m_preset;
};
