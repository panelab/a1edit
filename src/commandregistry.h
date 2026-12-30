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

// The one command registry. Every command an agent, the command line or
// the app can run by name lives here with a typed argument list, so the
// MCP server's tool list, `a1edit run`'s flags and their JSON Schemas all
// come from the same place and a new command shows up everywhere at once.
//
// Registering a command is one call (see agentcommands.cpp for many):
//
//   agent::Registry::instance().add({
//       "clip.split", QObject::tr("Split clip"), "Splits a clip at a frame.",
//       {agent::arg("clip", "integer", "Clip id"), agent::arg("frame", "integer", "Sequence frame")},
//       agent::Edits, [](agent::Call &call) { ... return QJsonObject{...}; }});
//
// or, from a .cpp the app links anyway, A1EDIT_COMMAND({...}) at file scope.
// Q_INVOKABLE methods of the app's objects (timeline, mediaPool...) are also
// reflected in as "timeline.splitClip" and so on, typed from their C++
// signatures, so features that only add an invokable are reachable too.
namespace agent {

struct Arg {
    QString name;
    QString type;        // integer, number, string, boolean, array, object, any
    QString description;
    bool required = true;
    QJsonValue defaultValue;
    QStringList choices; // an enum, for strings
    QString items;       // element type, for arrays
};

// A required argument, or an optional one with its default.
Arg arg(const QString &name, const QString &type, const QString &description, const QStringList &choices = {});
Arg opt(const QString &name, const QString &type, const QString &description, const QJsonValue &defaultValue = {},
        const QStringList &choices = {});
Arg list(const QString &name, const QString &items, const QString &description, bool required = true);

// What a command does to the project, for read-only mode, undo grouping,
// dry runs and the confirm prompt.
enum Flags {
    Reads = 0,
    Edits = 1,        // changes the project: undoable, saved headless, dry-run capable
    Destructive = 2,  // deletes media or overwrites files: confirmed first
    NeedsWindow = 4,  // only in the running app (attach mode)
    Hidden = 8,       // reachable by name, left out of the MCP tool list
    LongRunning = 16, // reports progress
};

// Everything a command can reach. Headless sessions fill what they have;
// the running app fills all of it.
struct Context {
    QPointer<Timeline> timeline;
    QPointer<MediaPool> pool;
    QPointer<Project> project;
    QPointer<Transcriber> transcriber;
    QPointer<PresetLibrary> presets;
    QPointer<QObject> player; // Program monitor Player (playhead position/seek)
    // Objects reflected as "<name>.<method>" commands.
    QHash<QString, QPointer<QObject>> objects;
    // The app window's command list (Main.qml), run by id.
    std::function<bool(const QString &id)> runUiCommand;
    std::function<QJsonArray()> uiCommands;
    // Centers/reveals the playhead in the open Timeline panel.
    std::function<void()> revealPlayhead;
    // Asks me in the app before a destructive command; headless it is the
    // call's own "confirm": true.
    std::function<bool(const QString &question)> confirm;
    // The same question asked without waiting (the app's dialog): the
    // answer comes to `answered` later, on the main thread. Asynchronous
    // calls use it when it is set, synchronous ones use confirm.
    std::function<void(const QString &question, const std::function<void(bool yes)> &answered)> ask;
    bool headless = true;
    bool readOnly = false;
};

struct Call;
// Wakes a waiting command (called once, on the main thread).
using Wake = std::function<void()>;
// What a command does once its wait is over; its value is the command's.
using Then = std::function<QJsonValue(Call &)>;

struct Call {
    Context &context;
    QJsonObject args;
    // progress(0..1, message); returns false when the request was cancelled.
    std::function<bool(double, const QString &)> progress;
    QString error;
    bool dryRun = false; // commands with side effects off the undo stack check this
    // Set by Registry::call: waits happen in place (block) instead of the
    // command finishing later.
    bool synchronous = false;
    // A command that has to wait (a worker thread, a job, a question in the
    // app) returns call.await(...): `start` begins the wait and calls the
    // wake function when it is over, then `then` runs and its value is the
    // command's. Nothing blocks: the registry finishes the call (and the
    // MCP server sends the response) when it wakes. A synchronous call runs
    // `block` in place instead of `start`, then `then`.
    QJsonValue await(const std::function<void(const Wake &)> &start, const std::function<void()> &block, const Then &then);
    struct Pending {
        Then then;
        bool woken = false;
        Wake resume;
    };
    std::shared_ptr<Pending> pending; // the registry's: set while a command waits
    // Extra MCP content (images) to send with the result.
    QJsonArray content;
    bool fail(const QString &message)
    {
        error = message;
        return false;
    }
    // Typed reads with the declared defaults already filled in.
    qint64 integer(const QString &name) const { return qint64(args.value(name).toDouble()); }
    double number(const QString &name) const { return args.value(name).toDouble(); }
    QString string(const QString &name) const { return args.value(name).toString(); }
    bool boolean(const QString &name) const { return args.value(name).toBool(); }
    QJsonArray array(const QString &name) const { return args.value(name).toArray(); }
    QVariantList ids(const QString &name) const;
};

using Run = std::function<QJsonValue(Call &)>;

struct Command {
    QString id;          // "clip.split"; the MCP tool and `a1edit run` name is "clip_split"
    QString title;
    QString description;
    QVector<Arg> args;
    int flags = Reads;
    Run run;
    QString category;    // filled from the id's prefix when empty
};

struct Options {
    bool dryRun = false;
    QString undoLabel;   // "Agent: remove silences"; defaults to the title
    bool synchronous = false; // callAsync finishes before returning (as call)
    bool skipDiff = false;    // omit per-field JSON diff (still sets `changed`)
};

struct Outcome {
    bool ok = false;
    QJsonValue value;
    QString error;
    QJsonArray content;  // images
    QJsonArray diff;     // what changed (or would, on a dry run)
    bool changed = false;
};

class Registry {
public:
    static Registry &instance();

    void add(const Command &command);
    const Command *find(const QString &idOrName) const;
    QVector<const Command *> all() const;

    // The commands one context can run: its own registered commands plus
    // the reflected invokables of its objects. Reflected ones are Hidden.
    QVector<Command> commandsFor(const Context &context) const;
    const Command *findFor(const Context &context, const QString &idOrName, Command *storage) const;

    // JSON Schema of a command's arguments, and the MCP tool entry.
    static QJsonObject inputSchema(const Command &command);
    static QJsonObject toolEntry(const Command &command);
    static QString toolName(const QString &id);

    // Checks arguments against the schema, fills defaults, applies the
    // read-only and confirm rules, groups the edits as one undo step and
    // computes the diff; with dryRun the edits are undone again.
    //
    // call() finishes before it returns, waiting in place (for tests, the
    // panels' own commands and nested calls of synchronous ones);
    // callAsync() returns at once when the command waits and calls `done`
    // on the main thread when it completes (possibly before returning).
    // `context` must outlive the call.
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

// The reflected commands of one QObject's Q_INVOKABLE methods.
QVector<Command> reflect(const QString &name, QObject *object);

// A structural diff of two JSON values: [{path, op: add|remove|change, before, after}],
// arrays of objects with "id" matched by id.
QJsonArray diff(const QJsonValue &before, const QJsonValue &after, const QString &path = {});

// The project as JSON for diffs and the read tools.
QJsonObject snapshot(const Context &context);

// Registers the built-in command sets (agentcommands.cpp, transcriptedit.cpp...).
void registerBuiltIns(Registry &registry);

} // namespace agent

#define A1EDIT_CMD_CAT2(a, b) a##b
#define A1EDIT_CMD_CAT(a, b) A1EDIT_CMD_CAT2(a, b)
#define A1EDIT_COMMAND(...) static const agent::Registrar A1EDIT_CMD_CAT(a1editCommand_, __LINE__)(agent::Command __VA_ARGS__)
