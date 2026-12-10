#include "keymap.h"
#include "apppaths.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QMouseEvent>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

Keymap::Keymap(const QString &file, QObject *parent)
    : QObject(parent),
      m_file(file.isEmpty() ? apppaths::writable(QStandardPaths::GenericConfigLocation)
                                  + "/a1edit/keyboard.json"
                            : file),
      m_profile(file.isEmpty())
{
    load();
    // Runs before any QML connection, so caches are stale-marked before
    // anyone re-reads them.
    connect(this, &Keymap::changed, this, &Keymap::invalidate);
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, &Keymap::save);
    // Installed on each window by main (WindowFilters), not on the app.
}

Keymap::~Keymap()
{
    if (m_saveTimer.isActive())
        save();
}

void Keymap::invalidate()
{
    m_cacheValid = false;
    ++m_revision;
}

void Keymap::scheduleSave()
{
    m_saveTimer.start();
}

// "Mouse<n>" after the modifiers, n the button's number (3 middle, 4 back,
// 5 forward, 6 and up the extras). The modifiers are written in the order
// Qt writes a key's, so "Shift+Ctrl+Mouse4" and "Ctrl+Shift+Mouse4" match.
static const QRegularExpression &mouseToken()
{
    static const QRegularExpression re(QStringLiteral("^Mouse([3-9]|[12][0-9])$"));
    return re;
}

bool Keymap::isMouseSequence(const QString &sequence)
{
    return mouseToken().match(sequence.section(QLatin1Char('+'), -1)).hasMatch();
}

static Qt::KeyboardModifiers mouseModifiers(const QString &sequence)
{
    const QString mods = sequence.section(QLatin1Char('+'), 0, -2);
    if (mods.isEmpty())
        return {};
    const QKeySequence parsed = QKeySequence::fromString(mods + QStringLiteral("+A"), QKeySequence::PortableText);
    return parsed.isEmpty() ? Qt::KeyboardModifiers() : parsed[0].keyboardModifiers();
}

static QString mouseText(Qt::KeyboardModifiers mods, int number, QKeySequence::SequenceFormat format)
{
    QString prefix = QKeySequence(QKeyCombination(mods, Qt::Key_A)).toString(format);
    prefix.chop(1); // the placeholder A
    if (format == QKeySequence::PortableText)
        return prefix + QStringLiteral("Mouse") + QString::number(number);
    const QString name = number == 3 ? Keymap::tr("Middle Button") : number == 4 ? Keymap::tr("Back Button")
                       : number == 5 ? Keymap::tr("Forward Button") : Keymap::tr("Mouse Button %1").arg(number);
    return prefix + name;
}

static QString normalize(const QString &sequence)
{
    if (Keymap::isMouseSequence(sequence))
        return mouseText(mouseModifiers(sequence), sequence.section(QLatin1Char('+'), -1).mid(5).toInt(), QKeySequence::PortableText);
    return QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::PortableText);
}

QString Keymap::mouseSequenceFor(int button, int modifiers)
{
    if (button <= int(Qt::RightButton) || (button & (button - 1)) != 0)
        return {};
    int number = 1;
    for (int b = button; b > 1; b >>= 1)
        ++number;
    const auto mods = Qt::KeyboardModifiers(modifiers) & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    return mouseText(mods, number, QKeySequence::PortableText);
}

bool Keymap::eventFilter(QObject *watched, QEvent *event)
{
    if (m_mouseEnabled && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)
        && watched && watched->isWindowType()) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        const QString sequence = mouseSequenceFor(int(mouse->button()), int(mouse->modifiers()));
        if (!sequence.isEmpty()) {
            const QString id = commandFor(sequence);
            // A panel's own keys stay with the panel; unbound buttons go on
            // to whatever they do (the middle button pans).
            if (!id.isEmpty() && !id.startsWith(QLatin1String("panel."))) {
                emit mouseShortcut(id, sequence);
                return true;
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

void Keymap::load()
{
    m_preset = defaultPresetName();
    QFile file(m_file);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    m_preset = object.contains("__preset") ? object.value("__preset").toString()
                                           : object.isEmpty() ? defaultPresetName() : QString();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.key().startsWith("__"))
            continue;
        QStringList keys;
        for (const QJsonValue value : it.value().toArray())
            keys.append(normalize(value.toString()));
        m_overrides.insert(it.key(), keys);
    }
}

void Keymap::save()
{
    m_saveTimer.stop();
    QJsonObject object;
    for (const Command &command : m_commands)
        if (command.keys != command.defaults)
            object.insert(command.id, QJsonArray::fromStringList(command.keys));
    if (!m_preset.isEmpty())
        object.insert("__preset", m_preset);
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson());
        file.commit();
    }
}

int Keymap::indexOf(const QString &id) const
{
    return m_index.value(id, -1);
}

void Keymap::defineAll(const QVariantList &list)
{
    QSignalBlocker blocker(this);
    for (const QVariant &entry : list) {
        const QVariantMap map = entry.toMap();
        define(map.value("id").toString(), map.value("label").toString(), map.value("category").toString(),
               map.value("keys").toStringList());
    }
    blocker.unblock();
    emit changed();
}

void Keymap::define(const QString &id, const QString &label, const QString &category, const QStringList &defaults)
{
    QStringList normalized;
    for (const QString &key : defaults)
        normalized.append(normalize(key));
    Command command{id, label, category, normalized, m_overrides.value(id, normalized)};
    const int index = indexOf(id);
    if (index >= 0) {
        m_commands[index] = command;
    } else {
        m_commands.append(command);
        m_index.insert(id, int(m_commands.size()) - 1);
    }
    // defineAll blocks `changed`, so drop the derived lists here as well.
    m_cacheValid = false;
    emit changed();
}

// A Mac keyboard's delete key sends Backspace; forward delete is fn+delete.
// Premiere's Mac shortcuts written with Delete (Shift+Delete for Ripple
// Delete) mean that key, so each binding ending in Delete also answers to
// Backspace there, unless that combination is bound to something else.
// Without it Shift+delete did nothing on a Mac.
static QString macDeleteTwin(const QString &key)
{
#ifdef Q_OS_MACOS
    const QKeySequence sequence(key, QKeySequence::PortableText);
    if (sequence.count() != 1 || sequence[0].key() != Qt::Key_Delete)
        return {};
    return QKeySequence(QKeyCombination(sequence[0].keyboardModifiers(), Qt::Key_Backspace)).toString(QKeySequence::PortableText);
#else
    Q_UNUSED(key)
    return {};
#endif
}

void Keymap::ensureCache() const
{
    if (m_cacheValid)
        return;
    m_cacheValid = true;
    m_bindingsCache.clear();
    m_commandsCache.clear();
    m_bySequence.clear();
    QSet<QString> bound;
    for (int i = 0; i < m_commands.size(); ++i) {
        for (const QString &key : m_commands[i].keys)
            if (!key.isEmpty())
                bound.insert(key);
    }
    for (const Command &command : m_commands) {
        QStringList shown;
        for (const QString &key : command.keys) {
            shown.append(nativeText(key));
            if (key.isEmpty())
                continue;
            m_bindingsCache.append(QVariantMap{{"id", command.id}, {"sequence", key}});
            if (!m_bySequence.contains(key))
                m_bySequence.insert(key, command.id);
            const QString twin = macDeleteTwin(key);
            if (!twin.isEmpty() && !bound.contains(twin)) {
                m_bindingsCache.append(QVariantMap{{"id", command.id}, {"sequence", twin}});
                m_bySequence.insert(twin, command.id);
                bound.insert(twin);
            }
        }
        m_commandsCache.append(QVariantMap{{"id", command.id}, {"label", command.label}, {"category", command.category},
                                           {"keys", command.keys}, {"display", shown}, {"defaults", command.defaults},
                                           {"modified", command.keys != command.defaults}});
    }
}

QVariantList Keymap::bindings() const
{
    ensureCache();
    return m_bindingsCache;
}

QVariantList Keymap::commands() const
{
    ensureCache();
    return m_commandsCache;
}

QVariantMap Keymap::prefixMap(const QString &prefix) const
{
    ensureCache();
    QVariantMap map;
    for (const QVariant &binding : std::as_const(m_bindingsCache)) {
        const QVariantMap b = binding.toMap();
        const QString id = b.value("id").toString();
        if (id.startsWith(prefix))
            map.insert(b.value("sequence").toString(), id);
    }
    return map;
}

QStringList Keymap::keys(const QString &id) const
{
    const int index = indexOf(id);
    return index >= 0 ? m_commands[index].keys : QStringList();
}

QString Keymap::shortcutText(const QString &id) const
{
    const QStringList list = keys(id);
    return list.isEmpty() ? QString() : nativeText(list.first());
}

QString Keymap::labelFor(const QString &id) const
{
    const int index = indexOf(id);
    return index >= 0 ? m_commands[index].label : QString();
}

QString Keymap::commandFor(const QString &sequence) const
{
    ensureCache();
    return m_bySequence.value(normalize(sequence));
}

void Keymap::setKeys(const QString &id, const QStringList &keys)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    QStringList normalized;
    for (const QString &key : keys)
        if (!key.isEmpty() && !normalized.contains(normalize(key)))
            normalized.append(normalize(key));
    m_commands[index].keys = normalized;
    m_preset.clear();
    scheduleSave();
    emit changed();
}

QString Keymap::scopeOf(const QString &id)
{
    return id.startsWith(QLatin1String("panel.")) ? id.section('.', 1, 1) : QString();
}

QString Keymap::conflictFor(const QString &id, const QString &sequence) const
{
    const QString key = normalize(sequence), scope = scopeOf(id);
    for (const Command &command : m_commands)
        // The key test first: few commands hold it, so the scope's string
        // work runs for those only.
        if (command.keys.contains(key) && command.id != id && scopeOf(command.id) == scope)
            return command.id;
    return {};
}

QString Keymap::listText() const
{
    QString text;
    for (const Command &command : m_commands) {
        QStringList shown;
        for (const QString &key : command.keys)
            shown.append(nativeText(key));
        text += command.category + '\t' + command.label + '\t' + shown.join(QLatin1String(", ")) + '\n';
    }
    return text;
}

void Keymap::copyText(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

int Keymap::keyboardModifiers()
{
    return int(QGuiApplication::queryKeyboardModifiers());
}

void Keymap::addKey(const QString &id, const QString &sequence)
{
    const QString key = normalize(sequence);
    if (key.isEmpty() || indexOf(id) < 0)
        return;
    // A key does one thing in its scope: take it from whatever had it there.
    const QString scope = scopeOf(id);
    for (Command &command : m_commands)
        if (scopeOf(command.id) == scope)
            command.keys.removeAll(key);
    m_commands[indexOf(id)].keys.append(key);
    m_preset.clear();
    scheduleSave();
    emit changed();
}

void Keymap::removeKey(const QString &id, const QString &sequence)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys.removeAll(normalize(sequence));
    m_preset.clear();
    scheduleSave();
    emit changed();
}

void Keymap::resetCommand(const QString &id)
{
    const int index = indexOf(id);
    if (index < 0)
        return;
    m_commands[index].keys = m_commands[index].defaults;
    m_preset.clear();
    scheduleSave();
    emit changed();
}

void Keymap::resetAll()
{
    for (Command &command : m_commands)
        command.keys = command.defaults;
    m_preset = defaultPresetName();
    save();
    emit changed();
}

QString Keymap::sequenceFor(int key, int modifiers)
{
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta
        || key == Qt::Key_unknown || key == 0)
        return {};
    // Shift is part of the character for symbols like "?" and "+".
    Qt::KeyboardModifiers mods = Qt::KeyboardModifiers(modifiers) & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    if (key >= Qt::Key_Exclam && key <= Qt::Key_AsciiTilde && !(key >= Qt::Key_A && key <= Qt::Key_Z)
        && !(key >= Qt::Key_0 && key <= Qt::Key_9))
        mods &= ~Qt::ShiftModifier;
    return QKeySequence(QKeyCombination(mods, Qt::Key(key))).toString(QKeySequence::PortableText);
}

QString Keymap::nativeText(const QString &sequence)
{
    // Each menu row and palette row asks; parsing and formatting a
    // QKeySequence every time showed up. A sequence's text never changes.
    thread_local QHash<QString, QString> cache;
    const auto it = cache.constFind(sequence);
    if (it != cache.constEnd())
        return *it;
    const QString text = isMouseSequence(sequence)
        ? mouseText(mouseModifiers(sequence), sequence.section(QLatin1Char('+'), -1).mid(5).toInt(), QKeySequence::NativeText)
        : QKeySequence::fromString(sequence, QKeySequence::PortableText).toString(QKeySequence::NativeText);
    if (cache.size() > 4096)
        cache.clear();
    cache.insert(sequence, text);
    return text;
}

QString Keymap::defaultPresetName()
{
    return tr("Classic Editing Shortcuts");
}

QString Keymap::presetDirectory() const
{
    if (!m_profile)
        return QFileInfo(m_file).absolutePath() + "/keyboard-presets";
    // Premiere's place: Documents/Adobe/Premiere Pro/<version>/Profile-<user>/Win.
    QString user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME"));
    user.replace(QRegularExpression(R"([/\\:*?"<>|])"), "_");
    if (user.isEmpty())
        user = "User";
    const QStringList version = QCoreApplication::applicationVersion().split('.');
    const QString folder = version.size() >= 2 ? version[0] + "." + version[1] : QStringLiteral("1.0");
#if defined(Q_OS_WIN)
    const QString system = "Win";
#elif defined(Q_OS_MACOS)
    const QString system = "Mac";
#else
    const QString system = "Linux";
#endif
    return apppaths::writable(QStandardPaths::DocumentsLocation) + "/A1Edit/" + folder
         + "/Profile-" + user + "/" + system;
}

// Names become file names; anything a file system could trip on goes.
QString Keymap::presetFile(const QString &name) const
{
    QString safe = name.trimmed();
    safe.replace(QRegularExpression(R"([/\\:*?"<>|])"), "_");
    return presetDirectory() + "/" + safe + ".kys";
}

// ---- .kys -------------------------------------------------------------------

namespace {
// Windows virtual-key codes, which .kys files store.
const QList<QPair<int, int>> &virtualKeys()
{
    static const QList<QPair<int, int>> list = [] {
        QList<QPair<int, int>> l;
        for (int c = 0; c < 26; ++c)
            l.append({Qt::Key_A + c, 0x41 + c});
        for (int c = 0; c < 10; ++c)
            l.append({Qt::Key_0 + c, 0x30 + c});
        for (int c = 0; c < 24; ++c)
            l.append({Qt::Key_F1 + c, 0x70 + c});
        l += {{Qt::Key_Space, 0x20}, {Qt::Key_Return, 0x0D}, {Qt::Key_Enter, 0x0D}, {Qt::Key_Backspace, 0x08},
              {Qt::Key_Tab, 0x09}, {Qt::Key_Escape, 0x1B}, {Qt::Key_Delete, 0x2E}, {Qt::Key_Insert, 0x2D},
              {Qt::Key_Home, 0x24}, {Qt::Key_End, 0x23}, {Qt::Key_PageUp, 0x21}, {Qt::Key_PageDown, 0x22},
              {Qt::Key_Left, 0x25}, {Qt::Key_Up, 0x26}, {Qt::Key_Right, 0x27}, {Qt::Key_Down, 0x28},
              {Qt::Key_Asterisk, 0x6A}, {Qt::Key_Plus, 0x6B}, {Qt::Key_Semicolon, 0xBA}, {Qt::Key_Equal, 0xBB},
              {Qt::Key_Comma, 0xBC}, {Qt::Key_Minus, 0xBD}, {Qt::Key_Period, 0xBE}, {Qt::Key_Slash, 0xBF},
              {Qt::Key_QuoteLeft, 0xC0}, {Qt::Key_BracketLeft, 0xDB}, {Qt::Key_Backslash, 0xDC},
              {Qt::Key_BracketRight, 0xDD}, {Qt::Key_Apostrophe, 0xDE}};
        return l;
    }();
    return list;
}

// Premiere's own command names for the commands that have the same job;
// everything else is written as cmd.<my id> and read back the same way.
const QList<QPair<QString, QString>> &premiereNames()
{
    static const QList<QPair<QString, QString>> list{
        {"edit.undo", "cmd.edit.undo"}, {"edit.redo", "cmd.edit.redo"}, {"edit.cut", "cmd.edit.cut"},
        {"edit.copy", "cmd.edit.copy"}, {"edit.paste", "cmd.edit.paste"}, {"edit.selectAll", "cmd.edit.selectall"},
        {"file.save", "cmd.file.save"}, {"file.saveAs", "cmd.file.saveas"}, {"file.import", "cmd.file.import"},
        {"file.newProject", "cmd.file.new.project"}, {"file.newSequence", "cmd.file.new.sequence"},
        {"file.exportMedia", "cmd.file.export.media"}, {"play.toggle", "cmd.transport.playstop"}};
    return list;
}
}

QByteArray Keymap::toKys(const QJsonObject &keys, const QString &name)
{
    QByteArray out;
    QXmlStreamWriter xml(&out);
    xml.setAutoFormatting(true);
    xml.setAutoFormattingIndent(-1);
    xml.writeStartDocument();
    xml.writeStartElement("PremiereData");
    xml.writeAttribute("Version", "3");
    xml.writeStartElement("KeyboardShortcuts");
    xml.writeAttribute("Name", name);
    xml.writeAttribute("Application", "A1Edit");
    // Commands in panel scopes go under that panel's context, as Premiere's do.
    QMap<QString, QStringList> contexts;
    for (auto it = keys.begin(); it != keys.end(); ++it)
        contexts[scopeOf(it.key()).isEmpty() ? QStringLiteral("global") : scopeOf(it.key())].append(it.key());
    for (auto context = contexts.begin(); context != contexts.end(); ++context) {
        xml.writeStartElement("context." + context.key());
        for (const QString &id : std::as_const(context.value())) {
            QString command = "cmd." + id;
            for (const auto &pair : premiereNames())
                if (pair.first == id)
                    command = pair.second;
            const QJsonArray list = keys.value(id).toArray();
            if (list.isEmpty()) { // a command with no key, kept so loading it clears the default
                xml.writeStartElement("item");
                xml.writeTextElement("commandname", command);
                xml.writeTextElement("virtualkey", "0");
                xml.writeEndElement();
            }
            for (const QJsonValue value : list) {
                const QKeySequence sequence = QKeySequence::fromString(value.toString(), QKeySequence::PortableText);
                if (sequence.isEmpty())
                    continue;
                const QKeyCombination combination = sequence[0];
                int code = 0;
                for (const auto &[qt, vk] : virtualKeys())
                    if (qt == int(combination.key()))
                        code = vk;
                const Qt::KeyboardModifiers mods = combination.keyboardModifiers();
                xml.writeStartElement("item");
                xml.writeTextElement("commandname", command);
                if (code) {
                    xml.writeTextElement("virtualkey", QString::number(code));
                } else { // a key with no virtual code: its character
                    xml.writeTextElement("virtualkey", "0");
                    xml.writeTextElement("character", QKeySequence(combination.key()).toString(QKeySequence::PortableText));
                }
                xml.writeTextElement("modifier.ctrl", (mods & Qt::ControlModifier) ? "true" : "false");
                xml.writeTextElement("modifier.shift", (mods & Qt::ShiftModifier) ? "true" : "false");
                xml.writeTextElement("modifier.alt", (mods & Qt::AltModifier) ? "true" : "false");
                xml.writeTextElement("modifier.meta", (mods & Qt::MetaModifier) ? "true" : "false");
                xml.writeEndElement();
            }
        }
        xml.writeEndElement();
    }
    xml.writeEndElement();
    xml.writeEndElement();
    xml.writeEndDocument();
    return out;
}

QJsonObject Keymap::fromKys(const QByteArray &data, QString *name)
{
    QXmlStreamReader xml(data);
    QHash<QString, QStringList> keys;
    QStringList order;
    bool premiere = false;
    QHash<QString, QString> item;
    bool inItem = false;
    QString field;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement) {
            const QString tag = xml.name().toString();
            if (tag == "PremiereData")
                premiere = true;
            else if (tag == "KeyboardShortcuts" && name && xml.attributes().hasAttribute("Name"))
                *name = xml.attributes().value("Name").toString();
            if (tag == "item" || tag.startsWith("item.")) {
                inItem = true;
                item.clear();
            }
            field = tag.toLower();
        } else if (token == QXmlStreamReader::Characters && inItem && !xml.isWhitespace()) {
            item[field] += xml.text().toString().trimmed();
        } else if (token == QXmlStreamReader::EndElement) {
            const QString tag = xml.name().toString();
            field.clear();
            if (!inItem || !(tag == "item" || tag.startsWith("item.")))
                continue;
            inItem = false;
            QString command = item.value("commandname");
            if (command.isEmpty())
                continue;
            QString id;
            for (const auto &pair : premiereNames())
                if (pair.second.compare(command, Qt::CaseInsensitive) == 0)
                    id = pair.first;
            if (id.isEmpty())
                id = command.startsWith("cmd.") ? command.mid(4) : command;
            if (!keys.contains(id)) {
                keys.insert(id, {});
                order.append(id);
            }
            // Virtual keys in decimal or hex; Premiere sets flag bits above the code.
            const QString text = item.value("virtualkey");
            bool ok = false;
            const qint64 raw = text.startsWith("0x", Qt::CaseInsensitive) ? text.mid(2).toLongLong(&ok, 16) : text.toLongLong(&ok);
            const int vk = int(raw & 0xFF);
            QString key;
            for (const auto &[qt, code] : virtualKeys())
                if (ok && code == vk && key.isEmpty())
                    key = QKeySequence(qt).toString(QKeySequence::PortableText);
            if (key.isEmpty())
                key = item.value("character");
            if (key.isEmpty())
                continue;
            const auto on = [&](const char *flag) { return item.value(flag).compare("true", Qt::CaseInsensitive) == 0 || item.value(flag) == "1"; };
            QString sequence;
            if (on("modifier.meta"))
                sequence += "Meta+";
            if (on("modifier.ctrl"))
                sequence += "Ctrl+";
            if (on("modifier.alt"))
                sequence += "Alt+";
            if (on("modifier.shift"))
                sequence += "Shift+";
            sequence = normalize(sequence + key);
            if (!sequence.isEmpty() && !keys[id].contains(sequence))
                keys[id].append(sequence);
        }
    }
    QJsonObject out;
    if (!premiere || xml.hasError())
        return out;
    for (const QString &id : std::as_const(order))
        out.insert(id, QJsonArray::fromStringList(keys.value(id)));
    return out;
}

// The other built-in layouts Premiere ships: Avid Media Composer and Final
// Cut Pro 7, as changes from Premiere's own keys (apply() starts from those
// and takes each key away from whatever else held it).
static const QList<QPair<QString, QJsonObject>> &builtinPresets()
{
    static const QList<QPair<QString, QJsonObject>> list = [] {
        auto keys = [](std::initializer_list<std::pair<const char *, QStringList>> pairs) {
            QJsonObject object;
            for (const auto &[id, list] : pairs)
                object.insert(QString::fromLatin1(id), QJsonArray::fromStringList(list));
            return object;
        };
        return QList<QPair<QString, QJsonObject>>{
            {QStringLiteral("Avid Media Composer"),
             keys({{"markers.in", {"I", "E"}},
                   {"markers.out", {"O", "R"}},
                   {"markers.clip", {"T"}},
                   {"markers.clearIn", {"D"}},
                   {"markers.clearOut", {"F"}},
                   {"markers.clearInOut", {"G"}},
                   {"markers.goIn", {"Q"}},
                   {"markers.goOut", {"W"}},
                   {"clip.insert", {"V"}},
                   {"clip.overwrite", {"B"}},
                   {"sequence.lift", {"Z"}},
                   {"sequence.extract", {"X"}},
                   {"sequence.addEdit", {"H"}},
                   {"play.toggle", {"Space", "5"}},
                   {"play.stepBack", {"Left", "3"}},
                   {"play.stepForward", {"Right", "4"}},
                   {"sequence.matchFrame", {"N"}},
                   {"tool.select", {"Shift+V"}},
                   {"tool.razor", {"Shift+C"}},
                   {"tool.ripple", {"Shift+B"}},
                   {"tool.roll", {"Shift+N"}},
                   {"tool.slip", {"Shift+Y"}},
                   {"tool.trackForward", {"Shift+A"}},
                   {"tool.trackBackward", {}},
                   {"tool.zoom", {"Shift+Z"}},
                   {"edit.undo", {"Ctrl+Z"}}})},
            {QStringLiteral("DaVinci Resolve"),
             keys({{"tool.select", {"A"}},
                   {"tool.ripple", {"T"}},
                   {"tool.razor", {"B"}},
                   {"tool.trackForward", {"Y"}},
                   {"tool.trackBackward", {"Ctrl+Y"}},
                   {"sequence.trimMode", {"W"}},
                   {"clip.insert", {"F9"}},
                   {"clip.overwrite", {"F10"}},
                   {"markers.clearIn", {"Alt+I"}},
                   {"markers.clearOut", {"Alt+O"}},
                   {"markers.clearInOut", {"Alt+X"}},
                   {"sequence.addEdit", {"Ctrl+B", "Ctrl+\\"}},
                   {"edit.clear", {"Backspace"}},
                   {"edit.rippleDelete", {"Del", "Shift+Backspace"}},
                   {"sequence.snap", {"N"}},
                   {"sequence.linkedSelection", {"Ctrl+Shift+L"}},
                   {"sequence.zoomIn", {"Ctrl+="}},
                   {"sequence.zoomOut", {"Ctrl+-"}},
                   {"sequence.zoomFit", {"Shift+Z"}},
                   {"clip.speed", {"R"}},
                   {"clip.enable", {"D"}},
                   {"sequence.nudgeLeft", {","}},
                   {"sequence.nudgeRight", {"."}},
                   {"sequence.nudgeLeftMany", {"Shift+,"}},
                   {"sequence.nudgeRightMany", {"Shift+."}},
                   {"sequence.trimPrevious", {"Shift+["}},
                   {"sequence.trimNext", {"Shift+]"}},
                   {"sequence.rippleTrimPrevious", {"Ctrl+Shift+["}},
                   {"sequence.rippleTrimNext", {"Ctrl+Shift+]"}},
                   {"markers.previous", {"Shift+Up"}},
                   {"markers.next", {"Shift+Down"}},
                   {"play.around", {"/"}},
                   {"play.inToOut", {"Alt+/"}},
                   {"edit.redo", {"Ctrl+Shift+Z"}}})},
            {QStringLiteral("Final Cut Pro 7"),
             keys({{"tool.select", {"A"}},
                   {"tool.trackForward", {"T"}},
                   {"tool.trackBackward", {"Shift+T"}},
                   {"tool.roll", {"R"}},
                   {"tool.ripple", {"Shift+R"}},
                   {"tool.razor", {"B"}},
                   {"tool.slip", {"S"}},
                   {"tool.slide", {"Shift+S"}},
                   {"tool.pen", {"P"}},
                   {"tool.hand", {"H"}},
                   {"tool.zoom", {"Z"}},
                   {"tool.rateStretch", {}},
                   {"clip.insert", {"F9"}},
                   {"clip.overwrite", {"F10"}},
                   {"sequence.addEdit", {"Ctrl+V"}},
                   {"sequence.snap", {"N"}},
                   {"sequence.linkedSelection", {"Shift+L"}},
                   {"sequence.matchFrame", {"F"}},
                   {"sequence.renderEffectsInOut", {"Ctrl+R"}},
                   {"clip.speed", {"Ctrl+J"}},
                   {"sequence.lift", {"Delete"}},
                   {"edit.rippleDelete", {"Shift+Delete"}},
                   {"markers.clip", {"X"}},
                   {"markers.clearInOut", {"Alt+X"}},
                   {"markers.clearIn", {"Alt+I"}},
                   {"markers.clearOut", {"Alt+O"}}})}};
    }();
    return list;
}

static const QJsonObject *builtinPreset(const QString &name)
{
    for (const auto &preset : builtinPresets())
        if (preset.first == name)
            return &preset.second;
    return nullptr;
}

QStringList Keymap::presets() const
{
    // Reading every preset file (an XML parse each) on every read of the
    // property made the dialog slower with each saved preset: the names
    // are kept until a preset is saved, imported or deleted.
    if (m_presetsValid)
        return m_presetsCache;
    QStringList list{defaultPresetName()};
    for (const auto &preset : builtinPresets())
        list.append(preset.first);
    QDir dir(presetDirectory());
    QFileInfoList files = dir.entryInfoList({"*.kys"}, QDir::Files, QDir::Name);
    files += QDir(legacyPresetDirectory()).entryInfoList({"*.json"}, QDir::Files, QDir::Name);
    for (const QFileInfo &info : std::as_const(files)) {
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        QString name = info.completeBaseName();
        if (info.suffix() == "kys")
            fromKys(file.readAll(), &name);
        else
            name = QJsonDocument::fromJson(file.readAll()).object().value("name").toString(name);
        if (!list.contains(name))
            list.append(name);
    }
    m_presetsCache = list;
    m_presetsValid = true;
    return list;
}

QJsonObject Keymap::snapshot() const
{
    QJsonObject keys;
    for (const Command &command : m_commands)
        keys.insert(command.id, QJsonArray::fromStringList(command.keys));
    return keys;
}

bool Keymap::exportTo(const QString &path, const QString &name) const
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QString title = name.isEmpty() ? (m_preset.isEmpty() ? tr("Custom") : m_preset) : name;
    if (path.endsWith(".kys", Qt::CaseInsensitive))
        file.write(toKys(snapshot(), title));
    else
        file.write(QJsonDocument(QJsonObject{{"a1editKeyboard", 1}, {"name", title}, {"keys", snapshot()}}).toJson());
    return file.commit();
}

bool Keymap::savePreset(const QString &name)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed == defaultPresetName() || builtinPreset(trimmed))
        return false;
    if (!exportTo(presetFile(trimmed), trimmed))
        return false;
    m_preset = trimmed;
    save();
    m_presetsValid = false;
    emit presetsChanged();
    emit changed();
    return true;
}

// Commands the file names take its keys; the rest keep their defaults, as a
// preset describes a whole keyboard. A key claimed twice goes to the last.
void Keymap::apply(const QJsonObject &keys)
{
    for (Command &command : m_commands)
        command.keys = command.defaults;
    for (auto it = keys.begin(); it != keys.end(); ++it) {
        const int index = indexOf(it.key());
        if (index < 0 || !it.value().isArray())
            continue;
        QStringList list;
        for (const QJsonValue value : it.value().toArray()) {
            const QString key = normalize(value.toString());
            if (!key.isEmpty() && !list.contains(key))
                list.append(key);
        }
        for (Command &other : m_commands)
            if (other.id != it.key())
                for (const QString &key : list)
                    other.keys.removeAll(key);
        m_commands[index].keys = list;
    }
}

bool Keymap::loadPreset(const QString &name)
{
    if (name == defaultPresetName()) {
        resetAll();
        return true;
    }
    if (const QJsonObject *builtin = builtinPreset(name)) {
        apply(*builtin);
        m_preset = name;
        save();
        emit changed();
        return true;
    }
    const QJsonObject keys = presetKeys(name);
    if (keys.isEmpty())
        return false;
    apply(keys);
    m_preset = name;
    save();
    emit changed();
    return true;
}

bool Keymap::deletePreset(const QString &name)
{
    if (name == defaultPresetName() || builtinPreset(name))
        return false;
    const bool removed = QFile::remove(presetFile(name));
    if (!QFile::remove(legacyPresetFile(name)) && !removed)
        return false;
    if (m_preset == name)
        m_preset.clear();
    save();
    m_presetsValid = false;
    emit presetsChanged();
    emit changed();
    return true;
}

QString Keymap::importFrom(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = file.readAll();
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    QJsonObject object;
    if (error.error == QJsonParseError::NoError && document.isObject()) {
        object = document.object();
    } else {
        // Premiere's .kys XML.
        QString title;
        const QJsonObject keys = fromKys(data, &title);
        if (keys.isEmpty())
            return {};
        object = QJsonObject{{"keys", keys}};
        if (!title.isEmpty())
            object.insert("name", title);
    }
    // My own export, or the bare overrides keyboard.json holds.
    QJsonObject keys = object.value("keys").isObject() ? object.value("keys").toObject() : object;
    bool known = false;
    for (auto it = keys.begin(); it != keys.end(); ++it)
        known |= indexOf(it.key()) >= 0 && it.value().isArray();
    if (!known)
        return {};
    QString name = object.value("name").toString(QFileInfo(path).completeBaseName()).trimmed();
    if (name.isEmpty() || name == defaultPresetName())
        name = QFileInfo(path).completeBaseName();
    apply(keys);
    exportTo(presetFile(name), name);
    m_preset = name;
    save();
    m_presetsValid = false;
    emit presetsChanged();
    emit changed();
    return name;
}

QString Keymap::legacyPresetDirectory() const
{
    return QFileInfo(m_file).absolutePath() + "/keyboard-presets";
}

QString Keymap::legacyPresetFile(const QString &name) const
{
    QString safe = name.trimmed();
    safe.replace(QRegularExpression(R"([/\\:*?"<>|])"), "_");
    return legacyPresetDirectory() + "/" + safe + ".json";
}

// A saved preset's keys: its .kys, or the .json earlier versions saved.
QJsonObject Keymap::presetKeys(const QString &name) const
{
    QFile kys(presetFile(name));
    if (kys.open(QIODevice::ReadOnly))
        return fromKys(kys.readAll());
    QFile json(legacyPresetFile(name));
    if (json.open(QIODevice::ReadOnly))
        return QJsonDocument::fromJson(json.readAll()).object().value("keys").toObject();
    return {};
}
