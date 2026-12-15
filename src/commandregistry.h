#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
class MediaPool;
class Project;
class Timeline;
class Transcriber;
class PresetLibrary;
namespace agent {
struct Arg {
    QString name;
    QString type;
    QString description;
    bool required = true;
    QJsonValue defaultValue;
    QStringList choices;
    QString items;
};
Arg arg(const QString &name, const QString &type, const QString &description, const QStringList &choices = {});
Arg opt(const QString &name, const QString &type, const QString &description, const QJsonValue &defaultValue = {}, const QStringList &choices = {});
Arg list(const QString &name, const QString &items, const QString &description, bool required = true);
enum Flags {
    Reads = 0,
    Edits = 1,
    Destructive = 2,
    NeedsWindow = 4,
    Hidden = 8,
    LongRunning = 16,
};
struct Context {
    QPointer<Timeline> timeline;
    QPointer<MediaPool> pool;
    QPointer<Project> project;
    QPointer<Transcriber> transcriber;
    QPointer<PresetLibrary> presets;
    QHash<QString, QPointer<QObject>> objects;
    std::function<bool(const QString &id)> runUiCommand;
    std::function<QJsonArray()> uiCommands;
    std::function<bool(const QString &question)> confirm;
    std::function<void(const QString &question, const std::function<void(bool yes)> &answered)> ask;
    bool headless = true;
    bool readOnly = false;
};
struct Call;
using Wake = std::function<void()>;
using Then = std::function<QJsonValue(Call &)>;
struct Call {
    Context &context;
    QJsonObject args;
    std::function<bool(double, const QString &)> progress;
    QString error;
    bool dryRun = false;
    bool synchronous = false;
    QJsonValue await(const std::function<void(const Wake &)> &start, const std::function<void()> &block, const Then &then);
    struct Pending {
        Then then;
        bool woken = false;
        Wake resume;
    };
    std::shared_ptr<Pending> pending;
    QJsonArray content;
    bool fail(const QString &message) { error = message; return false; }
    qint64 integer(const QString &name) const { return qint64(args.value(name).toDouble()); }
    double number(const QString &name) const { return args.value(name).toDouble(); }
    QString string(const QString &name) const { return args.value(name).toString(); }
    bool boolean(const QString &name) const { return args.value(name).toBool(); }
    QJsonArray array(const QString &name) const { return args.value(name).toArray(); }
    QVariantList ids(const QString &name) const;
};
using Run = std::function<QJsonValue(Call &)>;
struct Command {
    QString id;
    QString title;
    QString description;
    QVector<Arg> args;
    int flags = Reads;
    Run run;
    QString category;
};
struct Options {
    bool dryRun = false;
    QString undoLabel;
    bool synchronous = false;
};
struct Outcome {
    bool ok = false;
    QJsonValue value;
    QString error;
    QJsonArray content;
    QJsonArray diff;
    bool changed = false;
};
class Registry {
public:
    static Registry &instance();
    void add(const Command &command);
    const Command *find(const QString &idOrName) const;
    QVector<const Command *> all() const;
    QVector<Command> commandsFor(const Context &context) const;
    const Command *findFor(const Context &context, const QString &idOrName, Command *storage) const;
    static QJsonObject inputSchema(const Command &command);
    static QJsonObject toolEntry(const Command &command);
    static QString toolName(const QString &id);
    Outcome call(Context &context, const QString &idOrName, const QJsonObject &args, const Options &options = {},
                 const std::function<bool(double, const QString &)> &progress = {}) const;
    using Done = std::function<void(const Outcome &)>;
    void callAsync(Context &context, const QString &idOrName, const QJsonObject &args, const Options &options,
                   const std::function<bool(double, const QString &)> &progress, const Done &done) const;
    static bool validate(const Command &command, QJsonObject *args, QString *error);
private:
    Registry();
    QVector<Command> m_commands;
    QHash<QString, int> m_index;
    bool m_builtIns = false;
};
struct Registrar {
    explicit Registrar(const Command &command) { Registry::instance().add(command); }
};
QVector<Command> reflect(const QString &name, QObject *object);
QJsonArray diff(const QJsonValue &before, const QJsonValue &after, const QString &path = {});
QJsonObject snapshot(const Context &context);
void registerBuiltIns(Registry &registry);
}

#define A1EDIT_CMD_CAT2(a, b) a##b
#define A1EDIT_CMD_CAT(a, b) A1EDIT_CMD_CAT2(a, b)
#define A1EDIT_COMMAND(...) static const agent::Registrar A1EDIT_CMD_CAT(a1editCommand_, __LINE__)(agent::Command __VA_ARGS__)
