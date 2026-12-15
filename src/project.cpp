#include "project.h"
#include "gpuguard.h"
#include "apppaths.h"
#include "imageseq.h"
#include "parallel.h"
#include "mediainfo.h"
#include "compositor.h"
#include "mediapool.h"
#include "timeline.h"
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QMutex>
#include <QMouseEvent>
#include <QPointer>
#include <QSaveFile>
#include <QSet>
#include <QElapsedTimer>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUrl>
#include <QRegularExpression>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <optional>
namespace {
constexpr int kFormatVersion = 2;
}

Project::Project(MediaPool *pool, Timeline *timeline, const QString &stateDirectory, QObject *parent)
    : QObject(parent), m_pool(pool), m_timeline(timeline), m_stateDirectory(!stateDirectory.isEmpty() ? stateDirectory
                       : apppaths::writable(QStandardPaths::GenericStateLocation) + "/a1edit") {
    connect(m_pool, &MediaPool::edited, this, [this] {
        const bool was = dirty();
        m_mediaDirty = true; ++m_mediaEdits;
        if (!was) emit dirtyChanged();
    });
    connect(m_timeline->undoStack(), &QUndoStack::cleanChanged, this, &Project::dirtyChanged);
    connect(m_timeline, &Timeline::viewEdited, this, [this] {
        if (!m_mediaDirty) { m_mediaDirty = true; ++m_mediaEdits; emit dirtyChanged(); }
    });
    QDir().mkpath(m_stateDirectory);
    const QDir directory(m_stateDirectory);
    const qint64 pid = QCoreApplication::applicationPid();
    m_lock = std::make_unique<QLockFile>(directory.filePath(QString("session-%1.lock").arg(pid))); m_lock->setStaleLockTime(0);
    const bool locked = m_lock->tryLock(0);
    QDateTime newest;
    for (const QFileInfo &file : directory.entryInfoList({"autosave-*.a1edit"}, QDir::Files)) {
        const QString other = file.completeBaseName().section('-', 1);
        if (other.toLongLong() == pid) continue;
        QLockFile probe(directory.filePath(QString("session-%1.lock").arg(other)));
        probe.setStaleLockTime(0);
        if (!probe.tryLock(0)) continue;
        probe.unlock();
#ifdef Q_OS_LINUX
        if (QFileInfo::exists("/proc/" + other)) continue;
#endif
        if (!newest.isValid() || file.lastModified() > newest) {
            newest = file.lastModified(); m_recoveryFile = file.absoluteFilePath(); m_recoveryModified = newest;
        }
    }
    m_autosaveFile = directory.filePath(QString(locked ? "autosave-%1.a1edit" : "unlocked-session-%1.a1edit").arg(pid));
    m_retryTimer.setInterval(2000); m_retryTimer.setSingleShot(true); connect(&m_retryTimer, &QTimer::timeout, this, &Project::saveVersion);
    m_autosaveTimer.setInterval(30'000);
    connect(&m_autosaveTimer, &QTimer::timeout, this, &Project::autosave); m_autosaveTimer.start();
}

Project::~Project() { m_background.waitForFinished(); QFile::remove(m_autosaveFile); }

void Project::runInBackground(std::function<void()> work) { m_background = QtConcurrent::run(std::move(work)); }

QString Project::title() const {
    if (m_titleFor != m_path || m_title.isEmpty()) {
        m_titleFor = m_path; m_title = m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).completeBaseName();
    }
    return m_title;
}

bool Project::dirty() const { return m_mediaDirty || !m_timeline->undoStack()->isClean(); }

QString Project::recoveryTime() const {
    if (m_recoveryFile.isEmpty()) return {};
    return QLocale().toString(m_recoveryModified, QLocale::ShortFormat);
}

bool Project::isProjectFile(const QString &path) { return path.endsWith(".a1edit", Qt::CaseInsensitive); }

TimelineState Project::Document::state() const {
    for (const SequenceEntry &entry : sequences)
        if (entry.id == active) return entry.state;
    return sequences.isEmpty() ? TimelineState::makeDefault() : sequences.first().state;
}

Project::Document Project::document() const {
    Document document; document.media = m_pool->paths(); document.marks = m_pool->marks(); document.sequences = m_timeline->library();
    document.active = m_timeline->activeSequence(); document.open = m_timeline->openIds();
    document.organization = m_pool->organization(); document.history = m_history;
    document.settings = QJsonObject::fromVariantMap(m_settings); document.extra = m_unknownExtra;
    for (const Section &section : m_sections)
        if (const QJsonValue value = section.save(); !value.isUndefined() && !value.isNull()) document.extra.insert(section.key, value);
    return document;
}

void Project::addSection(const QString &key, std::function<QJsonValue()> save, std::function<void(const QJsonValue &)> load) {
    m_sections.append({key, std::move(save), std::move(load)});
}

void Project::loadSections(const QJsonObject &extra) {
    for (const Section &section : m_sections) section.load(extra.value(section.key));
    m_unknownExtra = extra;
    for (const Section &section : m_sections) m_unknownExtra.remove(section.key);
}

void Project::markChanged() {
    const bool was = dirty();
    m_mediaDirty = true; ++m_mediaEdits;
    if (!was) emit dirtyChanged();
}

bool Project::writeFile(const QString &path, const QStringList &media,
                        const QHash<QString, QPair<qint64, qint64>> &marks, const TimelineState &state, QString *error) {
    Document document; document.media = media; document.marks = marks; document.sequences = {{1, QStringLiteral("Sequence 01"), state}};
    document.active = 1; document.open = {1};
    return writeFile(path, document, error);
}

QJsonObject Project::toJson(const QString &path, const Document &document) {
    const QDir base = QFileInfo(path).absoluteDir();
    QJsonArray mediaArray;
    for (const QString &file : document.media) {
        const auto mark = document.marks.value(file, {-1, -1});
        QJsonObject entry{{"path", file}, {"relative", base.relativeFilePath(file)},
                          {"in", double(mark.first)}, {"out", double(mark.second)}};
        if (const QStringList earlier = document.history.value(file); !earlier.isEmpty()) entry.insert("history", QJsonArray::fromStringList(earlier));
        mediaArray.append(entry);
    }
    QJsonArray sequenceArray;
    for (const SequenceEntry &entry : document.sequences)
        sequenceArray.append(QJsonObject{{"id", entry.id}, {"name", entry.name}, {"sequence", entry.state.toJson()}});
    QJsonArray openArray;
    for (const int id : document.open) openArray.append(id);
    QJsonObject root{{"app", "a1edit"},
                     {"version", kFormatVersion}, {"media", mediaArray}, {"sequences", sequenceArray}, {"activeSequence", document.active},
                     {"openSequences", openArray}, {"organization", document.organization}, {"settings", document.settings}};
    for (auto it = document.extra.begin(); it != document.extra.end(); ++it)
        if (!root.contains(it.key())) root.insert(it.key(), it.value());
    return root;
}

bool Project::writeFile(const QString &path, const Document &document, QString *error, bool compact) {
    const QJsonObject root = toJson(path, document);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    file.write(QJsonDocument(root).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

static QStringList defaultMountRoots();
bool Project::readFile(const QString &path, Document *document, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    if (file.size() > 256 * 1024 * 1024) {
        if (error) *error = QCoreApplication::translate("Project", "The file is too large to be a project.");
        return false;
    }
    QJsonParseError parse{};
    const QJsonObject root = QJsonDocument::fromJson(file.readAll(), &parse).object();
    if (parse.error != QJsonParseError::NoError || root.value("app").toString() != "a1edit") {
        if (error) *error = QCoreApplication::translate("Project", "This isn't a A1Edit project.");
        return false;
    }
    if (root.value("version").toInt() > kFormatVersion) {
        if (error) *error = QCoreApplication::translate("Project", "This project was saved by a newer A1Edit.");
        return false;
    }
    *document = Document{};
    const QDir base = QFileInfo(path).absoluteDir();
    const QStringList mountRoots = defaultMountRoots();
    std::optional<QStringList> mounted;
    auto volumes = [&]() -> const QStringList & {
        if (!mounted) {
            mounted = QStringList();
            for (const QString &root : mountRoots)
                for (const QString &name : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) mounted->append(root + "/" + name);
        }
        return *mounted;
    };
    QHash<QString, QString> layeredMoves;
    {
        const QString cache = Compositor::cacheDirectoryPath();
        const QJsonObject layered = root.value("organization").toObject().value("layered").toObject();
        for (auto it = layered.begin(); it != layered.end(); ++it) {
            const QString still = it.key();
            if (still.startsWith(cache + "/") || QFileInfo::exists(still)) continue;
            const QFileInfo info(still);
            layeredMoves.insert(still, cache + "/Layered Files/" + info.dir().dirName() + "/" + info.fileName());
        }
        for (auto it = layeredMoves.cbegin(); it != layeredMoves.cend(); ++it) document->relocated.insert(it.key(), it.value());
    }
    QSet<QString> listed;
    QHash<QString, bool> folderThere;
    const auto inLiveFolder = [&folderThere](const QString &path) {
        const QString folder = QFileInfo(path).absolutePath();
        auto it = folderThere.constFind(folder);
        if (it == folderThere.constEnd()) it = folderThere.insert(folder, QFileInfo(folder).isDir());
        return *it;
    };
    for (const QJsonValue value : root.value("media").toArray()) {
        const QJsonObject object = value.toObject();
        QString media = object.value("path").toString();
        media = layeredMoves.value(media, media);
        const QString relative = object.value("relative").toString();
        QStringList earlier;
        for (const QJsonValue p : object.value("history").toArray())
            if (const QString e = p.toString(); !e.isEmpty() && e != media && earlier.size() < 2) earlier.append(e);
        const bool pattern = imageseq::isPattern(media);
        const auto present = [pattern, &inLiveFolder](const QString &path) {
            if (!inLiveFolder(path)) return false;
            return pattern ? !imageseq::scan(path)->files.isEmpty() : QFileInfo(path).isFile();
        };
        if (!media.isEmpty() && !(pattern ? present(media) : QFileInfo::exists(media))) {
            QStringList tries;
            if (!relative.isEmpty()) tries.append(base.filePath(relative));
            tries += earlier; tries += crossPlatformCandidates(media, base.absolutePath(), mountRoots, volumes());
            for (const QString &candidate : std::as_const(tries))
                if (present(candidate)) {
                    const QString found = QFileInfo(candidate).absoluteFilePath();
                    document->relocated.insert(media, found); earlier.removeAll(found); earlier.prepend(media); media = found; break;
                }
        }
        if (media.isEmpty() || listed.contains(media)) continue;
        if (!earlier.isEmpty()) document->history.insert(media, earlier.mid(0, 2));
        document->media.append(media); listed.insert(media);
        const qint64 in = qint64(object.value("in").toDouble(-1)), out = qint64(object.value("out").toDouble(-1));
        if (in >= 0 || out >= 0) document->marks.insert(media, {in, out});
    }
    QString sequenceError;
    if (root.contains("sequences")) {
        QSet<int> ids;
        for (const QJsonValue value : root.value("sequences").toArray()) {
            const QJsonObject object = value.toObject();
            SequenceEntry entry; entry.id = object.value("id").toInt(); entry.name = object.value("name").toString().left(80);
            QString entryError;
            entry.state = TimelineState::fromJson(object.value("sequence").toObject(), &entryError);
            if (!entryError.isEmpty() && sequenceError.isEmpty()) sequenceError = entryError;
            if (entry.id <= 0 || ids.contains(entry.id) || !entryError.isEmpty()) continue;
            ids.insert(entry.id); document->sequences.append(entry);
        }
        document->active = root.value("activeSequence").toInt();
        for (const QJsonValue value : root.value("openSequences").toArray()) document->open.append(value.toInt());
    } else {
        SequenceEntry entry{1, QStringLiteral("Sequence 01"), TimelineState::fromJson(root.value("sequence").toObject(), &sequenceError)};
        if (sequenceError.isEmpty()) document->sequences.append(entry);
        document->active = 1;
    }
    if (document->sequences.isEmpty()) {
        if (error) *error = sequenceError.isEmpty() ? QCoreApplication::translate("Project", "The project has no sequence.") : sequenceError;
        return false;
    }
    for (SequenceEntry &entry : document->sequences)
        for (Clip &clip : entry.state.clips) {
            if (clip.kind != "media") continue;
            if (document->relocated.contains(clip.path)) clip.path = document->relocated.value(clip.path);
            if (!listed.contains(clip.path)) { listed.insert(clip.path); document->media.append(clip.path); }
        }
    document->organization = MediaPool::remapOrganization(root.value("organization").toObject(), document->relocated);
    document->settings = root.value("settings").toObject();
    static const QSet<QString> known{"app", "version", "media", "sequences", "sequence", "activeSequence", "openSequences", "organization", "settings"};
    for (auto it = root.begin(); it != root.end(); ++it)
        if (!known.contains(it.key())) document->extra.insert(it.key(), it.value());
    return true;
}

QString Project::recordingsFolder() const {
    const QString choice = m_settings.value("scratchCapturedAudio").toString();
    if (choice == "project" && m_path.isEmpty()) return apppaths::writable(QStandardPaths::MusicLocation) + "/A1Edit Recordings";
    return scratchFolder("capturedAudio");
}

QVariantMap Project::defaultSettings() {
    return {
        {"videoDisplayFormat", "timecode"}, {"audioDisplayFormat", "samples"},
        {"titleSafeH", 20.0}, {"titleSafeV", 20.0}, {"actionSafeH", 10.0}, {"actionSafeV", 10.0}, {"previewCache", "none"}, {"hdrGraphicsWhite", 203},
        {"lutInterpolation", "tetrahedral"}, {"viewerGamma", 2.4}, {"colorManageLogRaw", false}, {"colorManagementOff", false},
        {"colorSpaceAwareEffects", false}, {"scratchCapturedVideo", "project"}, {"scratchCapturedAudio", "project"}, {"scratchVideoPreviews", "cache"},
        {"scratchAudioPreviews", "cache"}, {"scratchAutoSave", "project"}, {"scratchTemplates", "documents"}, {"ingestEnabled", false},
        {"ingestMode", "copy"}, {"ingestDestination", "project"}, {"ingestPreset", "prores422"}, {"speakerNames", QVariantMap()},
        {"transcriptVocabulary", QString()},
    };
}

void Project::applySettings(const QJsonObject &saved) {
    QVariantMap next = defaultSettings();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (next.contains(it.key())) next.insert(it.key(), it.value().toVariant());
    if (next == m_settings) return;
    m_settings = next; emit settingsChanged();
}

void Project::setSettings(const QVariantMap &values) {
    QVariantMap next = m_settings;
    for (auto it = values.begin(); it != values.end(); ++it)
        if (next.contains(it.key())) next.insert(it.key(), it.value());
    if (next == m_settings) return;
    m_settings = next; emit settingsChanged();
    const bool was = dirty();
    m_mediaDirty = true; ++m_mediaEdits;
    if (!was) emit dirtyChanged();
}

QVariantMap Project::pasteClipboard(int binId) {
    QClipboard *clip = QGuiApplication::clipboard();
    if (!clip) return {{"kind", QStringLiteral("none")}};
    const QMimeData *mime = clip->mimeData();
    if (!mime) return {{"kind", QStringLiteral("none")}};
    if (mime->hasUrls()) {
        QVariantList vpaths;
        QStringList paths;
        for (const QUrl &url : mime->urls()) {
            if (!url.isLocalFile()) continue;
            const QString local = url.toLocalFile();
            if (QFileInfo::exists(local)) { paths.append(local); vpaths.append(local); }
        }
        if (!vpaths.isEmpty()) {
            m_pool->importFiles(vpaths, binId);
            return {{"kind", QStringLiteral("files")}, {"paths", paths}, {"path", paths.first()}};
        }
    }
    if (mime->hasImage()) {
        const QImage img = qvariant_cast<QImage>(mime->imageData());
        if (!img.isNull()) {
            const QString baseDir = m_path.isEmpty() ? scratchFolder(QStringLiteral("capturedVideo"))
                                                     : QFileInfo(m_path).absolutePath();
            const QString dir = baseDir + QStringLiteral("/Pasted");
            QDir().mkpath(dir);
            const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm.ss"));
            QString outPath = dir + QLatin1Char('/') + stamp + QStringLiteral(".png");
            for (int n = 2; QFileInfo::exists(outPath); ++n) outPath = dir + QLatin1Char('/') + stamp + QStringLiteral(" (%1).png").arg(n);
            if (img.save(outPath, "PNG")) {
                m_pool->importFiles(QVariantList{outPath}, binId);
                return {{"kind", QStringLiteral("image")}, {"path", outPath}};
            }
        }
    }
    return {{"kind", QStringLiteral("none")}};
}

QString Project::scratchFolder(const QString &kind) const {
    static const QHash<QString, QString> keys{{"capturedVideo", "scratchCapturedVideo"}, {"capturedAudio", "scratchCapturedAudio"},
                                              {"videoPreviews", "scratchVideoPreviews"}, {"audioPreviews", "scratchAudioPreviews"},
                                              {"autoSave", "scratchAutoSave"}, {"templates", "scratchTemplates"}, {"ingest", "ingestDestination"}};
    static const QHash<QString, QString> names{{"capturedVideo", "Captured Video"}, {"capturedAudio", "Audio Recordings"},
                                               {"videoPreviews", "A1Edit Video Previews"}, {"audioPreviews", "A1Edit Audio Previews"},
                                               {"autoSave", "A1Edit Auto-Save"}, {"templates", "Motion Graphics Template Media"}, {"ingest", "Ingested Media"}};
    const QString choice = m_settings.value(keys.value(kind)).toString();
    const QString name = names.value(kind, kind);
    const QString cache = apppaths::writable(QStandardPaths::GenericCacheLocation) + "/a1edit";
    if (choice == "documents") return apppaths::writable(QStandardPaths::DocumentsLocation) + "/A1Edit/" + name;
    if (choice == "cache" || choice.isEmpty() || (choice == "project" && m_path.isEmpty())) {
        if (kind == "videoPreviews" || kind == "audioPreviews") return QString();
        return cache + "/" + name;
    }
    if (choice == "project") return QFileInfo(m_path).absoluteDir().filePath(name);
    return QDir(choice).filePath(name);
}

double Project::freeSpace(const QString &folder) {
    struct Known { qint64 at; double bytes; };
    static QHash<QString, Known> known;
    static QElapsedTimer clock;
    if (!clock.isValid()) clock.start();
    if (const auto it = known.constFind(folder); it != known.constEnd() && clock.elapsed() - it->at < 3000) return it->bytes;
    const double bytes = [&]() -> double {
    QString probe = folder;
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) probe = QFileInfo(probe).absolutePath() == probe ? QString() : QFileInfo(probe).absolutePath();
    if (probe.isEmpty()) return -1;
    const QStorageInfo storage(probe);
    return storage.isValid() ? double(storage.bytesAvailable()) : -1;
    }();
    if (known.size() > 64) known.clear();
    known.insert(folder, {clock.elapsed(), bytes});
    return bytes;
}

QString Project::versionsFolder() const {
    if (m_settings.value("scratchAutoSave").toString() == "project" && !m_path.isEmpty()) return QFileInfo(m_path).dir().filePath("A1Edit Auto-Save");
    return scratchFolder("autoSave");
}

bool Project::save(const QString &path) {
    const QString target = path.isEmpty() ? m_path : path;
    if (target.isEmpty()) { emit message(tr("Choose where to save the project.")); return false; }
    const QString finalPath = isProjectFile(target) ? target : target + ".a1edit";
    QString error;
    if (!writeFile(finalPath, document(), &error)) { emit message(tr("Couldn't save %1: %2").arg(QFileInfo(finalPath).fileName(), error)); return false; }
    if (m_path != finalPath) { m_path = finalPath; emit pathChanged(); }
    markClean(); emit opened(m_path); emit message(tr("Saved %1").arg(QFileInfo(finalPath).fileName()));
    return true;
}

void Project::saveInBackground(const QString &path) {
    const QString target = path.isEmpty() ? m_path : path;
    if (target.isEmpty() || m_background.isRunning()) { const bool ok = save(path); emit saveFinished(ok, m_path); return; }
    const QString finalPath = isProjectFile(target) ? target : target + ".a1edit";
    const int generation = m_cleanGeneration;
    const int undoIndex = m_timeline->undoStack()->index();
    const quint64 mediaEdits = m_mediaEdits;
    QPointer<Project> self(this);
    runInBackground([doc = document(), finalPath, generation, undoIndex, mediaEdits, self] {
        QString error;
        const bool ok = writeFile(finalPath, doc, &error);
        QMetaObject::invokeMethod(qApp, [self, ok, error, finalPath, generation, undoIndex, mediaEdits] {
            if (!self) return;
            if (!ok) {
                emit self->message(tr("Couldn't save %1: %2").arg(QFileInfo(finalPath).fileName(), error)); emit self->saveFinished(false, finalPath);
                return;
            }
            if (self->m_path != finalPath) { self->m_path = finalPath; emit self->pathChanged(); }
            if (self->m_cleanGeneration == generation && self->m_timeline->undoStack()->index() == undoIndex && self->m_mediaEdits == mediaEdits)
                self->markClean();
            emit self->opened(finalPath); emit self->message(tr("Saved %1").arg(QFileInfo(finalPath).fileName()));
            emit self->saveFinished(true, finalPath);
        }, Qt::QueuedConnection);
    });
}

bool Project::saveCopy(const QString &path) {
    const QString target = isProjectFile(path) ? path : path + ".a1edit";
    QString error;
    if (!writeFile(target, document(), &error)) { emit message(tr("Couldn't save a copy: %1").arg(error)); return false; }
    emit message(tr("Saved a copy as %1").arg(QFileInfo(target).fileName()));
    return true;
}

void Project::ensureTabSlot() {
    if (m_tabs.isEmpty()) { m_tabs.append(ProjectTab{m_path, dirty(), {}, 0, {}}); m_activeTab = 0; }
    m_activeTab = qBound(0, m_activeTab, int(m_tabs.size()) - 1);
}

void Project::snapshotActiveTab(qint64 currentPlayhead) {
    ensureTabSlot(); ProjectTab &cur = m_tabs[m_activeTab]; cur.path = m_path; cur.dirty = dirty();
    cur.doc = document(); cur.playhead = qMax<qint64>(0, currentPlayhead); cur.selection = m_timeline->selection();
}

QVariantList Project::openProjects() const {
    QVector<ProjectTab> list = m_tabs;
    if (list.isEmpty()) list.append(ProjectTab{m_path, dirty(), {}, 0, {}});
    const int active = qBound(0, m_activeTab, int(list.size()) - 1);
    list[active].path = m_path; list[active].dirty = dirty();
    QHash<QString, int> nameCounts;
    for (const ProjectTab &t : list) {
        const QString base = t.path.isEmpty() ? tr("Untitled") : QFileInfo(t.path).completeBaseName();
        nameCounts[base] += 1;
    }
    QVariantList out;
    out.reserve(list.size());
    for (int i = 0; i < list.size(); ++i) {
        const ProjectTab &t = list[i];
        const QString base = t.path.isEmpty() ? tr("Untitled") : QFileInfo(t.path).completeBaseName();
        QString label = base;
        if (nameCounts.value(base) > 1 && !t.path.isEmpty()) {
            const QString parentDir = QFileInfo(QFileInfo(t.path).absolutePath()).fileName();
            if (!parentDir.isEmpty()) label = QStringLiteral("%1 (%2)").arg(base, parentDir);
        }
        out.append(QVariantMap{
            {"index", i}, {"name", base}, {"displayName", label}, {"path", t.path}, {"dirty", t.dirty}, {"active", i == active}, {"playhead", t.playhead}
        });
    }
    return out;
}

bool Project::openInNewTab(const QString &path, qint64 currentPlayhead) {
    if (path.isEmpty()) return false;
    ensureTabSlot();
    const QString clean = QFileInfo(path).absoluteFilePath();
    for (int i = 0; i < m_tabs.size(); ++i) {
        const QString tp = (i == m_activeTab ? m_path : m_tabs[i].path);
        if (!tp.isEmpty() && QFileInfo(tp).absoluteFilePath() == clean) {
            switchProjectTab(i, currentPlayhead);
            return true;
        }
    }
    Document doc;
    QString error;
    if (!readFile(path, &doc, &error)) { emit message(tr("Couldn't open %1: %2").arg(QFileInfo(path).fileName(), error)); return false; }
    snapshotActiveTab(currentPlayhead); m_tabs.append(ProjectTab{path, false, doc, 0, {}}); m_activeTab = int(m_tabs.size()) - 1;
    const bool ok = applyOpened(path, doc, nullptr);
    emit tabsChanged();
    return ok;
}

bool Project::newProjectTab(qint64 currentPlayhead) {
    snapshotActiveTab(currentPlayhead); m_tabs.append(ProjectTab{{}, false, {}, 0, {}}); m_activeTab = int(m_tabs.size()) - 1; newProject();
    emit tabsChanged();
    return true;
}

qint64 Project::switchProjectTab(int index, qint64 currentPlayhead) {
    ensureTabSlot();
    if (index < 0 || index >= m_tabs.size() || index == m_activeTab) return currentPlayhead;
    snapshotActiveTab(currentPlayhead); m_activeTab = index;
    const ProjectTab target = m_tabs[m_activeTab];
    if (target.doc.sequences.isEmpty() && target.path.isEmpty()) {
        newProject();
    } else { applyOpened(target.path, target.doc, nullptr); }
    if (!target.selection.isEmpty()) m_timeline->selectIds(target.selection);
    m_mediaDirty = target.dirty; emit dirtyChanged(); emit tabsChanged();
    return target.playhead;
}

bool Project::closeProjectTab(int index, bool force) {
    ensureTabSlot();
    if (index < 0 || index >= m_tabs.size()) return false;
    const bool isDirty = (index == m_activeTab) ? dirty() : m_tabs[index].dirty;
    if (isDirty && !force) return false;
    if (m_tabs.size() == 1) { m_tabs[0] = ProjectTab{}; newProject(); emit tabsChanged(); return true; }
    const bool closingActive = (index == m_activeTab);
    m_tabs.removeAt(index);
    if (closingActive) {
        m_activeTab = qBound(0, index - 1, int(m_tabs.size()) - 1);
        const ProjectTab target = m_tabs[m_activeTab];
        if (target.doc.sequences.isEmpty() && target.path.isEmpty())
            newProject();
        else applyOpened(target.path, target.doc, nullptr);
        if (!target.selection.isEmpty()) m_timeline->selectIds(target.selection);
        m_mediaDirty = target.dirty; emit dirtyChanged();
    } else if (index < m_activeTab) { --m_activeTab; }
    emit tabsChanged();
    return true;
}

bool Project::open(const QString &path) {
    Document doc;
    QString error;
    if (!readFile(path, &doc, &error)) {
        emit message(tr("Couldn't open %1: %2").arg(QFileInfo(path).fileName(), error));
        emit loadProblems(tr("Couldn't open %1").arg(QFileInfo(path).fileName()), {error}, false);
        return false;
    }
    return applyOpened(path, doc, nullptr);
}

void Project::setOpenProgress(int done, int total) {
    if (m_openDone == done && m_openTotal == total) return;
    m_openDone = done; m_openTotal = total; emit openProgressChanged();
}

static QList<MediaInfo> probeWithProgress(const QPointer<Project> &self, const QStringList &paths) {
    auto done = std::make_shared<std::atomic<int>>(0);
    const int total = int(paths.size());
    const auto report = [self, done, total] {
        QMetaObject::invokeMethod(qApp, [self, done, total] {
            if (self && self->opening()) self->setOpenProgress(done->load(), total);
        }, Qt::QueuedConnection);
    };
    report();
    QElapsedTimer sinceReport;
    sinceReport.start();
    QMutex reportMutex;
    return MediaPool::probeAll(paths, [&] {
        ++*done;
        QMutexLocker locker(&reportMutex);
        if (sinceReport.elapsed() >= 150) { sinceReport.restart(); report(); }
    });
}

bool Project::openLater(const QString &path) {
    if (m_opening) return false;
    m_opening = true; emit openingChanged();
    QPointer<Project> self(this);
    ioPool()->start([self, path] {
        auto doc = std::make_shared<Document>();
        QString error;
        const bool ok = readFile(path, doc.get(), &error);
        const QList<MediaInfo> infos = ok ? probeWithProgress(self, doc->media) : QList<MediaInfo>();
        QMetaObject::invokeMethod(qApp, [self, path, doc, ok, error, infos] {
            if (!self) return;
            self->m_opening = false; self->setOpenProgress(0, 0); emit self->openingChanged();
            if (!ok) {
                emit self->message(tr("Couldn't open %1: %2").arg(QFileInfo(path).fileName(), error));
                emit self->loadProblems(tr("Couldn't open %1").arg(QFileInfo(path).fileName()), {error}, false); emit self->openFinished(false, path);
                return;
            }
            const bool applied = self->applyOpened(path, *doc, &infos);
            emit self->openFinished(applied, path);
        }, Qt::QueuedConnection);
    });
    return true;
}

bool Project::applyOpened(const QString &path, const Document &doc, const QList<MediaInfo> *probed) {
    const gpuguard::Busy busy;
    const QStringList media = doc.media;
    if (m_searchCancel) *m_searchCancel = true;
    m_pool->beginBatch(); m_pool->load(doc.media, doc.marks, probed);
    m_pool->setOrganization(doc.organization, probed != nullptr); m_pool->endBatch();
    m_timeline->reset(doc.sequences, doc.active, doc.open); m_history = doc.history;
    m_path = QFileInfo(path).absoluteFilePath(); applySettings(doc.settings); loadSections(doc.extra); emit pathChanged();
    markClean(); emit opened(m_path);
    if (!doc.relocated.isEmpty()) {
        m_mediaDirty = true; ++m_mediaEdits; emit dirtyChanged();
        int found = 0;
        for (auto it = doc.relocated.cbegin(); it != doc.relocated.cend(); ++it) found += it.value().contains(QStringLiteral("/Layered Files/")) ? 0 : 1;
        if (found) emit message(tr("Relinked %n file(s) found next to the project.", "", found));
    }
    QStringList offline;
    for (const QString &file : media)
        if (const MediaInfo *info = m_pool->info(file); !info || !info->valid) offline.append(file);
    if (!offline.isEmpty()) {
        emit message(tr("%n media file(s) are offline.", "", int(offline.size())));
        emit loadProblems(tr("%n media file(s) in this project are offline.", "", int(offline.size())), offline, true);
        if (m_autoRelink) searchOffline();
    }
    return true;
}

void Project::newProject() {
    if (m_searchCancel) *m_searchCancel = true;
    m_history.clear(); m_pool->clear(); m_timeline->reset(TimelineState::makeDefault()); m_path.clear();
    applySettings({}); loadSections({}); emit pathChanged(); markClean();
}

bool Project::restoreRecovery() {
    if (m_recoveryFile.isEmpty()) return false;
    const gpuguard::Busy busy;
    const QString file = m_recoveryFile;
    Document doc;
    QString error;
    const bool ok = readFile(file, &doc, &error);
    return applyRecovered(file, ok, doc, error, nullptr);
}

bool Project::restoreRecoveryLater() {
    if (m_recoveryFile.isEmpty() || m_opening) return false;
    m_opening = true; emit openingChanged();
    const QString file = m_recoveryFile;
    QPointer<Project> self(this);
    ioPool()->start([self, file] {
        auto doc = std::make_shared<Document>();
        QString error;
        const bool ok = readFile(file, doc.get(), &error);
        const QList<MediaInfo> infos = ok ? probeWithProgress(self, doc->media) : QList<MediaInfo>();
        QMetaObject::invokeMethod(qApp, [self, file, doc, ok, error, infos] {
            if (!self) return;
            self->m_opening = false; self->setOpenProgress(0, 0); emit self->openingChanged();
            const bool applied = self->applyRecovered(file, ok, *doc, error, &infos);
            emit self->openFinished(applied, QString());
        }, Qt::QueuedConnection);
    });
    return true;
}

bool Project::applyRecovered(const QString &file, bool ok, const Document &doc, const QString &error, const QList<MediaInfo> *probed) {
    const gpuguard::Busy busy;
    if (ok) {
        m_history = doc.history; m_pool->beginBatch();
        m_pool->load(doc.media, doc.marks, probed); m_pool->setOrganization(doc.organization, probed != nullptr);
        m_pool->endBatch(); m_timeline->reset(doc.sequences, doc.active, doc.open); m_path.clear(); applySettings(doc.settings);
        loadSections(doc.extra); emit pathChanged(); m_mediaDirty = true; ++m_mediaEdits;
        emit dirtyChanged(); emit message(tr("Recovered the unsaved project. Save it to keep it."));
        QFile::remove(file);
    } else {
        const QString kept = file + ".unreadable";
        QFile::remove(kept);
        if (QFile::rename(file, kept))
            emit message(tr("Couldn't recover the project: %1. The recovery file was kept as %2.").arg(error, kept));
        else emit message(tr("Couldn't recover the project: %1").arg(error));
    }
    m_recoveryFile.clear(); emit recoveryChanged();
    return ok;
}

void Project::discardRecovery() {
    if (m_recoveryFile.isEmpty()) return;
    QFile::remove(m_recoveryFile);
    m_recoveryFile.clear(); emit recoveryChanged();
}

void Project::openOrImport(const QVariantList &pathsOrUrls) {
    QVariantList media;
    QString projectFile;
    for (const QVariant &value : pathsOrUrls) {
        const QUrl url = value.toUrl();
        const QString path = url.isLocalFile() ? url.toLocalFile() : value.toString();
        if (isProjectFile(path))
            projectFile = path;
        else media.append(path);
    }
    if (projectFile.isEmpty()) {
        if (!media.isEmpty()) m_pool->importFiles(media);
        return;
    }
    if (!openLater(projectFile)) { emit message(tr("A project is still opening.")); return; }
    if (!media.isEmpty()) {
        auto once = std::make_shared<QMetaObject::Connection>();
        *once = connect(this, &Project::openFinished, this, [this, once, media](bool, const QString &) {
            disconnect(*once); m_pool->importFiles(media);
        });
    }
}

int Project::importProject(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent) {
    Document doc;
    QString error;
    if (!readFile(path, &doc, &error)) { emit message(tr("Couldn't import %1: %2").arg(QFileInfo(path).fileName(), error)); return -1; }
    return importDocument(path, doc, bin, folder, duplicates, hideDependent, nullptr);
}

bool Project::importProjectLater(const QString &path, int bin, bool folder, bool duplicates, bool hideDependent) {
    QPointer<Project> self(this);
    ioPool()->start([self, path, bin, folder, duplicates, hideDependent] {
        auto doc = std::make_shared<Document>();
        QString error;
        const bool ok = readFile(path, doc.get(), &error);
        auto probed = std::make_shared<QHash<QString, MediaInfo>>();
        if (ok) {
            const QList<MediaInfo> infos = MediaPool::probeAll(doc->media);
            for (int i = 0; i < infos.size(); ++i) probed->insert(doc->media[i], infos[i]);
        }
        QMetaObject::invokeMethod(qApp, [self, path, bin, folder, duplicates, hideDependent, doc, ok, error, probed] {
            if (!self) return;
            if (!ok) {
                emit self->message(tr("Couldn't import %1: %2").arg(QFileInfo(path).fileName(), error)); emit self->projectImported(-1, path); return;
            }
            emit self->projectImported(self->importDocument(path, *doc, bin, folder, duplicates, hideDependent, probed.get()), path);
        }, Qt::QueuedConnection);
    });
    return true;
}

int Project::importDocument(const QString &path, const Document &doc, int bin, bool folder, bool duplicates, bool hideDependent,
                            const QHash<QString, MediaInfo> *alreadyProbed) {
    const gpuguard::Busy busy;
    int count = 0;
    const int root = folder ? m_pool->newBin(QFileInfo(path).completeBaseName(), bin) : bin;
    QHash<int, int> bins;
    QHash<int, QList<QJsonObject>> children;
    for (const QJsonValue value : doc.organization.value("bins").toArray()) children[value.toObject().value("parent").toInt()].append(value.toObject());
    QList<int> parents{0};
    for (int at = 0; at < parents.size(); ++at) {
        const int parent = parents[at];
        for (const QJsonObject &b : children.value(parent)) {
            const int id = b.value("id").toInt();
            if (bins.contains(id) || id == 0) continue;
            bins.insert(id, m_pool->newBin(b.value("name").toString(), parent ? bins.value(parent) : root)); parents.append(id);
        }
    }
    const QJsonObject placement = doc.organization.value("placement").toObject();
    auto binFor = [&](const QString &key) { return bins.value(placement.value(key).toInt(), root); };
    QSet<QString> used;
    for (const SequenceEntry &entry : doc.sequences)
        for (const Clip &clip : entry.state.clips)
            if (!clip.path.isEmpty()) used.insert(clip.path);
    QStringList hide;
    QStringList fresh;
    for (const QString &file : doc.media)
        if (!m_pool->info(file)) fresh.append(file);
    QHash<QString, MediaInfo> probed;
    if (alreadyProbed) {
        probed = *alreadyProbed;
    } else {
        const QList<MediaInfo> probedList = QtConcurrent::blockingMapped<QList<MediaInfo>>(fresh, &MediaInfo::probe);
        for (int i = 0; i < fresh.size(); ++i) probed.insert(fresh[i], probedList[i]);
    }
    for (const QString &file : doc.media) {
        if (m_pool->info(file)) {
            if (duplicates) {
                const MediaInfo *info = m_pool->info(file);
                const QString key = m_pool->makeSubclip(file, QFileInfo(file).completeBaseName(), 0, info->durationUs > 0 ? info->durationUs : 1, binFor(file));
                if (!key.isEmpty()) ++count;
            }
            continue;
        }
        if (!m_pool->addProbed(probed.value(file), binFor(file))) continue;
        ++count;
        if (hideDependent && used.contains(file)) hide.append(file);
    }
    for (const QJsonValue value : doc.organization.value("subclips").toArray()) {
        const QJsonObject o = value.toObject();
        const QString key = QString("subclip://%1").arg(o.value("id").toInt());
        if (!m_pool->makeSubclip(o.value("path").toString(), o.value("name").toString(), qint64(o.value("in").toDouble()),
                                 qint64(o.value("out").toDouble()), binFor(key)).isEmpty())
            ++count;
    }
    const QHash<int, int> ids = m_timeline->addSequences(doc.sequences, tr("Import Project"));
    for (auto it = ids.cbegin(); it != ids.cend(); ++it) {
        m_pool->moveToBin({QString("sequence://%1").arg(it.value())}, binFor(QString("sequence://%1").arg(it.key())));
        ++count;
    }
    if (!hide.isEmpty()) m_pool->setHidden(hide, true);
    emit message(tr("Imported %n item(s) from %1.", "", count).arg(QFileInfo(path).fileName()));
    return count;
}

void Project::autosave() {
    if (!dirty()) return;
    if (m_background.isRunning()) { m_autosavePending = true; return; }
    m_autosavePending = false;
    const QString path = m_autosaveFile;
    const int generation = m_cleanGeneration;
    QPointer<Project> self(this);
    runInBackground([doc = document(), path, generation, self] {
        QString error;
        writeFile(path, doc, &error, true);
        QMetaObject::invokeMethod(qApp, [self, path, generation] {
            if (!self) return;
            if (self->m_cleanGeneration != generation) QFile::remove(path);
            if (self->m_autosavePending) self->autosave();
        }, Qt::QueuedConnection);
    });
}

void Project::markClean() {
    ++m_cleanGeneration; m_mediaDirty = false; m_timeline->undoStack()->setClean();
    QFile::remove(m_autosaveFile);
    emit dirtyChanged();
}

void Project::setAutosaveInterval(int seconds) {
    const int ms = qBound(10, seconds, 3600) * 1000;
    if (m_autosaveTimer.interval() != ms) m_autosaveTimer.setInterval(ms);
}

void Project::setVersions(bool enabled, int minutes, int keep) {
    m_keepVersions = qBound(1, keep, 500);
    const int ms = qBound(1, minutes, 240) * 60'000;
    if (enabled == m_versionTimer.isActive() && (!enabled || m_versionTimer.interval() == ms)) return;
    disconnect(&m_versionTimer, nullptr, this, nullptr); m_versionTimer.stop();
    if (!enabled) return;
    m_versionTimer.setInterval(ms); connect(&m_versionTimer, &QTimer::timeout, this, &Project::saveVersion); m_versionTimer.start();
}

bool Project::eventFilter(QObject *watched, QEvent *event) {
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        m_lastInput.start(); break;
    case QEvent::MouseMove:
        if (static_cast<QMouseEvent *>(event)->buttons() != Qt::NoButton) m_lastInput.start();
        break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

void Project::saveVersion() {
    if (!dirty() || m_path.isEmpty()) { m_pendingSince.invalidate(); return; }
    const bool busy = (m_busy && m_busy()) || (m_lastInput.isValid() && m_lastInput.elapsed() < 3000);
    if (!m_pendingSince.isValid()) m_pendingSince.start();
    const bool forced = m_pendingSince.elapsed() >= m_versionTimer.interval();
    if ((busy && !forced) || m_background.isRunning()) {
        if (!m_retryTimer.isActive()) m_retryTimer.start();
        return;
    }
    m_retryTimer.stop(); m_pendingSince.invalidate();
    const QFileInfo info(m_path);
    const QString name = QString("%1-%2.a1edit").arg(info.completeBaseName(), QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss"));
    const QString projectPath = m_autosaveProject ? m_path : QString();
    const int generation = m_cleanGeneration;
    const int undoIndex = m_timeline->undoStack()->index();
    const quint64 mediaEdits = m_mediaEdits;
    QPointer<Project> self(this);
    runInBackground([doc = document(), folderPath = versionsFolder(), backupFolder = m_backupFolder,
                     base = info.completeBaseName(), name, keep = m_keepVersions, projectPath, generation, undoIndex, mediaEdits, self] {
        if (!projectPath.isEmpty()) {
            QString error;
            const bool saved = writeFile(projectPath, doc, &error);
            QMetaObject::invokeMethod(qApp, [self, saved, error, projectPath, generation, undoIndex, mediaEdits] {
                if (!self) return;
                if (!saved) { emit self->message(tr("Couldn't save %1: %2").arg(QFileInfo(projectPath).fileName(), error)); return; }
                if (self->m_path == projectPath && self->m_cleanGeneration == generation
                    && self->m_timeline->undoStack()->index() == undoIndex && self->m_mediaEdits == mediaEdits) {
                    self->markClean(); emit self->opened(projectPath);
                }
            }, Qt::QueuedConnection);
        }
        QDir folder(folderPath);
        folder.mkpath(".");
        QString error;
        if (!writeFile(folder.filePath(name), doc, &error, true)) {
            QMetaObject::invokeMethod(qApp, [self, error] {
                if (self) emit self->message(tr("Couldn't save an auto-save version: %1").arg(error));
            }, Qt::QueuedConnection);
            return;
        }
        const QRegularExpression ours(QStringLiteral("^%1-\\d{4}-\\d{2}-\\d{2}_\\d{2}-\\d{2}-\\d{2}\\.a1edit$") .arg(QRegularExpression::escape(base)));
        const auto onlyOurs = [&](QFileInfoList list) {
            list.removeIf([&](const QFileInfo &f) { return !ours.match(f.fileName()).hasMatch(); });
            return list;
        };
        const QFileInfoList versions = onlyOurs(folder.entryInfoList({base + "-*.a1edit"}, QDir::Files, QDir::Time));
        for (int i = keep; i < versions.size(); ++i) QFile::remove(versions[i].absoluteFilePath());
        const auto tell = [self](const QString &text) {
            QMetaObject::invokeMethod(qApp, [self, text] {
                if (self) emit self->message(text);
            }, Qt::QueuedConnection);
        };
        if (!backupFolder.isEmpty() && !QDir().mkpath(backupFolder)) {
            tell(tr("Couldn't back up the version: %1 isn't reachable.").arg(backupFolder));
        } else if (!backupFolder.isEmpty()) {
            QDir backups(backupFolder);
            if (!writeFile(backups.filePath(name), doc, &error, true)) tell(tr("Couldn't back up the version to %1: %2").arg(backupFolder, error));
            const QFileInfoList old = onlyOurs(backups.entryInfoList({base + "-*.a1edit"}, QDir::Files, QDir::Time));
            for (int i = keep; i < old.size(); ++i) QFile::remove(old[i].absoluteFilePath());
        }
    });
}

static QStringList defaultMountRoots() {
    const QString user = qEnvironmentVariable("USER");
    QStringList roots{"/Volumes", "/mnt"};
    if (!user.isEmpty()) roots << "/media/" + user << "/run/media/" + user;
    roots << "/media";
    return roots;
}

static QString linkedPath(const QString &from, const QString &to) {
    if (imageseq::isPattern(from) && !imageseq::isPattern(to))
        if (const QString pattern = imageseq::patternFor(to); !pattern.isEmpty()) return pattern;
    return to;
}

namespace {
Project::FolderMatch findInFolder(const QString &folder, const QStringList &offline) {
    QHash<QString, QStringList> byName;
    QStringList all;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo file = it.nextFileInfo();
        byName[file.fileName().toLower()].append(file.absoluteFilePath()); all.append(file.absoluteFilePath());
    }
    QHash<QString, QStringList> runsByName;
    if (std::any_of(offline.cbegin(), offline.cend(), [](const QString &path) { return imageseq::isPattern(path); })) {
        all.sort();
        for (const QString &item : imageseq::group(all))
            if (imageseq::isPattern(item)) runsByName[QFileInfo(item).fileName().toLower()].append(item);
    }
    Project::FolderMatch result;
    for (const QString &path : offline) {
        const QString name = QFileInfo(path).fileName().toLower();
        QStringList raw = byName.value(name);
        if (imageseq::isPattern(path)) raw.append(runsByName.value(name));
        raw.sort(); raw.removeDuplicates();
        QList<MediaInfo> valid;
        for (const QString &cand : std::as_const(raw)) {
            MediaInfo info = MediaInfo::probe(linkedPath(path, cand));
            if (info.valid) valid.append(info);
        }
        if (valid.size() == 1) {
            result.unique.insert(path, valid.first());
        } else if (valid.size() > 1) {
            QVariantList candidates;
            candidates.reserve(valid.size());
            for (const MediaInfo &info : std::as_const(valid)) {
                candidates.append(QVariantMap{
                    {"path", info.path}, {"durationUs", info.durationUs}, {"timecode", info.startTimecode}, {"width", info.width},
                    {"height", info.height}, {"channels", info.hasAudio ? info.channels : 0}, {"hasVideo", info.hasVideo}, {"hasAudio", info.hasAudio}
                });
            }
            result.ambiguous.append(QVariantMap{
                {"offlinePath", path}, {"fileName", QFileInfo(path).fileName()}, {"candidates", candidates}
            });
        }
    }
    return result;
}
}

void Project::skipAmbiguousRelink(const QString &offlinePath) {
    const qsizetype before = m_ambiguousRelinks.size();
    m_ambiguousRelinks.removeIf([&](const QVariant &v) { return v.toMap().value("offlinePath").toString() == offlinePath; });
    if (m_ambiguousRelinks.size() != before) emit ambiguousRelinksChanged();
}

void Project::clearAmbiguousRelinks() {
    if (m_ambiguousRelinks.isEmpty()) return;
    m_ambiguousRelinks.clear(); emit ambiguousRelinksChanged();
}

int Project::relinkFromFolder(const QString &folder) {
    const QStringList offline = m_pool->offlinePaths();
    if (offline.isEmpty()) return 0;
    return applyRelinks(findInFolder(folder, offline), int(offline.size()));
}

bool Project::relinkFromFolderLater(const QString &folder) {
    const QStringList offline = m_pool->offlinePaths();
    if (offline.isEmpty()) return false;
    QPointer<Project> self(this);
    ioPool()->start([self, folder, offline] {
        const FolderMatch match = findInFolder(folder, offline);
        QMetaObject::invokeMethod(qApp, [self, match, total = int(offline.size())] {
            if (self) emit self->relinkedFromFolder(self->applyRelinks(match, total));
        }, Qt::QueuedConnection);
    });
    return true;
}

int Project::applyRelinks(const FolderMatch &match, int total) {
    m_ambiguousRelinks = match.ambiguous; emit ambiguousRelinksChanged();
    QHash<QString, QString> moves;
    struct ChannelWarning { QString from, to; int had = 0, has = 0, orphaned = 0; };
    QList<ChannelWarning> warnings;
    QStringList keys = match.unique.keys();
    keys.sort();
    for (const QString &from : std::as_const(keys)) {
        const MediaInfo &info = match.unique.value(from);
        if (!info.valid) continue;
        const MediaInfo *old = m_pool->info(from);
        if (old && old->hasAudio && !imageseq::isPattern(from)) {
            const int has = info.hasAudio ? info.channels : 0;
            if (has < old->channels) {
                const int orphaned = m_timeline->orphanedAudioClips(from, has);
                if (orphaned > 0) { warnings.append({from, info.path, old->channels, has, orphaned}); continue; }
            }
        }
        if (m_pool->relinkProbed(from, info)) { moves.insert(from, info.path); rememberMove(from, info.path); }
    }
    if (!moves.isEmpty()) m_timeline->remapMedia(moves, true);
    for (const ChannelWarning &w : std::as_const(warnings)) emit fewerAudioChannels(w.from, w.to, w.had, w.has, w.orphaned);
    if (!m_ambiguousRelinks.isEmpty() || !warnings.isEmpty()) {
        emit message(tr("Linked %1 of %2 offline files (%3 ambiguous, %4 need audio-channel confirmation).")
                         .arg(moves.size()).arg(total).arg(m_ambiguousRelinks.size()).arg(warnings.size()));
    } else { emit message(tr("Linked %1 of %2 offline files.").arg(moves.size()).arg(total)); }
    return int(moves.size());
}

bool Project::relinkFile(const QString &from, const QString &to, const QString &orphans) {
    const MediaInfo *old = m_pool->info(from);
    return relinkFileWith(from, to, orphans, old && old->hasAudio && !imageseq::isPattern(from) ? MediaInfo::probe(to) : MediaInfo());
}

bool Project::relinkFileLater(const QString &from, const QString &to, const QString &orphans) {
    const MediaInfo *old = m_pool->info(from);
    const bool probeFirst = old && old->hasAudio && !imageseq::isPattern(from);
    QPointer<Project> self(this);
    ioPool()->start([self, from, to, orphans, probeFirst] {
        const MediaInfo next = probeFirst ? MediaInfo::probe(to) : MediaInfo();
        QMetaObject::invokeMethod(qApp, [self, from, to, orphans, next] {
            if (self) emit self->fileRelinked(from, to, self->relinkFileWith(from, to, orphans, next));
        }, Qt::QueuedConnection);
    });
    return true;
}

bool Project::relinkFileWith(const QString &from, const QString &to, const QString &orphans, const MediaInfo &probed) {
    const MediaInfo *old = m_pool->info(from);
    MediaInfo next = probed;
    if (old && old->hasAudio && !imageseq::isPattern(from)) {
        const int has = next.hasAudio ? next.channels : 0;
        if (next.valid && has < old->channels) {
            const int orphaned = m_timeline->orphanedAudioClips(from, has);
            if (orphaned > 0 && orphans != "remove" && orphans != "disable") {
                emit fewerAudioChannels(from, to, old->channels, has, orphaned);
                return false;
            }
            if (!m_pool->relinkProbed(from, next)) return false;
            m_timeline->remapMediaChannels(from, linkedPath(from, to), has, orphans); rememberMove(from, linkedPath(from, to));
            skipAmbiguousRelink(from);
            return true;
        }
    }
    if (!(next.valid ? m_pool->relinkProbed(from, next) : m_pool->relink(from, to))) {
        emit message(tr("%1 can't be used: it isn't a readable media file.").arg(QFileInfo(to).fileName()));
        return false;
    }
    m_timeline->remapMedia({{from, linkedPath(from, to)}}, true); rememberMove(from, linkedPath(from, to)); skipAmbiguousRelink(from);
    return true;
}

void Project::rememberMove(const QString &from, const QString &to) {
    if (from == to) return;
    QStringList earlier = m_history.take(from);
    earlier.prepend(from); earlier.removeAll(to); earlier.removeDuplicates(); m_history.insert(to, earlier.mid(0, 2));
}

void Project::resetOffline(const QString &path) {
    if (!m_pool->isForcedOffline(path)) return;
    if (!m_pool->relink(path, path)) emit message(tr("%1 is still missing.").arg(QFileInfo(path).fileName()));
}

QStringList Project::crossPlatformCandidates(const QString &path, const QString &projectFolder, const QStringList &mountRoots, const QStringList &volumes) {
    QString p = path;
    p.replace('\\', '/');
    QString volume;
    QStringList rest;
    static const QRegularExpression drive("^[A-Za-z]:/");
    if (drive.match(p).hasMatch()) {
        rest = p.mid(3).split('/', Qt::SkipEmptyParts);
    } else if (p.startsWith("//")) {
        rest = p.mid(2).split('/', Qt::SkipEmptyParts).mid(2);
    } else {
        const QStringList parts = p.split('/', Qt::SkipEmptyParts);
        int skip = 0;
        if (parts.value(0) == "Volumes" || parts.value(0) == "mnt")
            skip = 2;
        else if (parts.value(0) == "media")
            skip = parts.size() > 3 ? 3 : 2;
        else if (parts.value(0) == "run" && parts.value(1) == "media") skip = 4;
        if (skip > 0 && parts.size() > skip) {
            volume = parts[skip - 1]; rest = parts.mid(skip);
        } else { rest = parts; }
    }
    if (rest.isEmpty()) return {};
    const QString tail = rest.join('/');
    QStringList out;
    auto add = [&](const QString &candidate) {
        if (candidate != p && !out.contains(candidate) && out.size() < 24) out.append(candidate);
    };
    if (!volume.isEmpty())
        for (const QString &root : mountRoots) add(root + "/" + volume + "/" + tail);
    if (volume.isEmpty() && (drive.match(p).hasMatch() || p.startsWith("//")))
        for (const QString &mounted : volumes) add(mounted + "/" + tail);
    if (!projectFolder.isEmpty())
        for (int i = 0; i < rest.size(); ++i) add(projectFolder + "/" + rest.mid(i).join('/'));
    return out;
}

QHash<QString, QString> Project::searchFolders(const QStringList &offline, const QStringList &folders, int budget, const std::atomic<bool> *cancel) {
    QHash<QString, QStringList> wanted;
    for (const QString &path : offline)
        if (!imageseq::isPattern(path)) wanted[QFileInfo(QString(path).replace('\\', '/')).fileName().toLower()].append(path);
    QHash<QString, QString> found;
    QSet<QString> searched;
    for (const QString &top : folders) {
        const QString start = QDir(top).absolutePath();
        if (top.isEmpty() || searched.contains(start)) continue;
        QStringList stack{start};
        while (!stack.isEmpty() && budget > 0 && !wanted.isEmpty()) {
            if (cancel && *cancel) return found;
            const QString folder = stack.takeLast();
            if (searched.contains(folder)) continue;
            searched.insert(folder);
            const QFileInfoList entries = QDir(folder).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable, QDir::Name | QDir::DirsLast);
            for (const QFileInfo &entry : entries) {
                if (--budget <= 0) break;
                if (entry.isDir()) {
                    if (!entry.isSymLink()) stack.prepend(entry.absoluteFilePath());
                    continue;
                }
                const auto it = wanted.find(entry.fileName().toLower());
                if (it == wanted.end()) continue;
                for (const QString &path : it.value()) found.insert(path, entry.absoluteFilePath());
                wanted.erase(it);
            }
        }
    }
    return found;
}

void Project::searchOffline() {
    if (m_path.isEmpty()) return;
    QStringList offline;
    for (const QString &path : m_pool->offlinePaths())
        if (!m_pool->isForcedOffline(path)) offline.append(path);
    if (offline.isEmpty()) return;
    if (m_searchCancel) *m_searchCancel = true;
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_searchCancel = cancel;
    const QString folder = QFileInfo(m_path).absolutePath();
    const QString parent = QFileInfo(folder).absolutePath();
    QPointer<Project> self(this);
    QThreadPool::globalInstance()->start([self, cancel, offline, folder, parent] {
        const QHash<QString, QString> found = searchFolders(offline, {folder, parent}, 200'000, cancel.get());
        QHash<QString, MediaInfo> probed;
        for (auto it = found.cbegin(); it != found.cend() && !*cancel; ++it)
            if (const MediaInfo info = MediaInfo::probe(it.value()); info.valid) probed.insert(it.key(), info);
        if (*cancel) return;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, cancel, probed, total = int(offline.size())] {
            if (!self || *cancel) return;
            QHash<QString, QString> moves;
            for (auto it = probed.cbegin(); it != probed.cend(); ++it)
                if (self->m_pool->isOffline(it.key()) && !self->m_pool->isForcedOffline(it.key()) && self->m_pool->relinkProbed(it.key(), it.value())) {
                    moves.insert(it.key(), it.value().path); self->rememberMove(it.key(), it.value().path);
                }
            if (!moves.isEmpty()) {
                self->m_timeline->remapMedia(moves, true);
                emit self->message(tr("Found and linked %1 of %2 offline files.").arg(moves.size()).arg(total));
            }
            emit self->autoRelinked(int(moves.size()), total);
        }, Qt::QueuedConnection);
    });
}

namespace {
QHash<QString, QString> canonicalPaths(const QStringList &paths) {
    const QList<QString> reals = QtConcurrent::blockingMapped<QList<QString>>(paths, [](const QString &path) {
        return QFileInfo(path).canonicalFilePath();
    });
    QHash<QString, QString> out;
    for (int i = 0; i < paths.size(); ++i) out.insert(paths[i], reals[i]);
    return out;
}
}

int Project::consolidateDuplicates() { return consolidateWith(canonicalPaths(m_pool->paths())); }

bool Project::consolidateDuplicatesLater() {
    QPointer<Project> self(this);
    ioPool()->start([self, paths = m_pool->paths()] {
        const QHash<QString, QString> canonical = canonicalPaths(paths);
        QMetaObject::invokeMethod(qApp, [self, canonical] {
            if (self) emit self->duplicatesConsolidated(self->consolidateWith(canonical));
        }, Qt::QueuedConnection);
    });
    return true;
}

int Project::consolidateWith(const QHash<QString, QString> &canonical) {
    int removed = 0;
    QHash<QString, QString> keepFor, moves;
    for (const QString &path : m_pool->paths()) {
        const QString real = canonical.value(path);
        if (real.isEmpty()) continue;
        if (!keepFor.contains(real))
            keepFor.insert(real, path);
        else moves.insert(path, keepFor.value(real));
    }
    if (!moves.isEmpty()) {
        m_timeline->remapMedia(moves, true);
        for (auto it = moves.cbegin(); it != moves.cend(); ++it) {
            if (const int bin = m_pool->binOf(it.key()); bin && !m_pool->binOf(it.value())) m_pool->moveToBin({it.value()}, bin);
            m_pool->repointSubclips(it.key(), it.value()); m_pool->remove(it.key()); ++removed;
        }
    }
    QSet<QString> seen;
    for (const QVariant &value : m_pool->subclips()) {
        const QVariantMap sub = value.toMap();
        QString path = sub.value("path").toString();
        path = moves.value(path, path);
        const qint64 in = sub.value("inUs").toLongLong(), out = sub.value("outUs").toLongLong();
        const MediaInfo *info = m_pool->info(path);
        const bool whole = info && in <= 0 && (out >= info->durationUs || info->durationUs <= 0);
        const QString key = QString("%1|%2|%3").arg(path).arg(in).arg(out);
        if (whole || seen.contains(key)) {
            if (m_pool->removeSubclip(sub.value("key").toString())) ++removed;
            continue;
        }
        seen.insert(key);
    }
    emit message(removed ? tr("Consolidated %n duplicate item(s).", "", removed) : tr("No duplicates found."));
    return removed;
}

QString Project::collectFiles(const QString &folder) {
    const QString report = collectInto(folder, document(), title());
    emit message(report);
    return report;
}

bool Project::collectFilesLater(const QString &folder) {
    QPointer<Project> self(this);
    ioPool()->start([self, folder, doc = document(), name = title()] {
        const QString report = collectInto(folder, doc, name);
        QMetaObject::invokeMethod(qApp, [self, report] {
            if (!self) return;
            emit self->message(report); emit self->filesCollected(report);
        }, Qt::QueuedConnection);
    });
    return true;
}

QString Project::collectInto(const QString &folder, Document doc, const QString &name) {
    QDir target(folder);
    if (!target.mkpath("Media")) return tr("Couldn't create %1.").arg(folder);
    QHash<QString, QString> copies;
    QStringList failed;
    QSet<QString> claimed;
    auto freeName = [&](const QString &stem, const QString &suffix, auto &&usable) {
        QString destination = target.filePath("Media/" + stem + (suffix.isEmpty() ? QString() : "." + suffix));
        for (int i = 2; claimed.contains(destination) || !usable(destination); ++i)
            destination = target.filePath(QString("Media/%1 %2").arg(stem).arg(i) + (suffix.isEmpty() ? QString() : "." + suffix));
        claimed.insert(destination);
        return destination;
    };
    for (const QString &file : doc.media) {
        if (imageseq::isPattern(file)) {
            const auto run = imageseq::scan(file);
            const QString folderName = QFileInfo(QFileInfo(file).absolutePath()).fileName();
            const QString sub = freeName(folderName.isEmpty() ? QStringLiteral("Sequence") : folderName, {},
                                         [](const QString &path) { return !QFileInfo::exists(path) || QDir(path).isEmpty(); });
            bool copied = !run->files.isEmpty() && QDir().mkpath(sub);
            for (const QString &still : run->files) {
                const QString to = sub + "/" + QFileInfo(still).fileName();
                copied = copied && (QFileInfo::exists(to) || QFile::copy(still, to));
            }
            if (copied)
                copies.insert(file, sub + "/" + QFileInfo(file).fileName());
            else failed.append(QFileInfo(file).fileName());
            continue;
        }
        if (!QFileInfo::exists(file)) { failed.append(QFileInfo(file).fileName()); continue; }
        const qint64 size = QFileInfo(file).size();
        const QString destination = freeName(QFileInfo(file).completeBaseName(), QFileInfo(file).suffix(),
                                             [size](const QString &path) { return !QFileInfo::exists(path) || QFileInfo(path).size() == size; });
        if (!QFileInfo::exists(destination) && !QFile::copy(file, destination)) { failed.append(QFileInfo(file).fileName()); continue; }
        copies.insert(file, destination);
    }
    for (QString &file : doc.media) file = copies.value(file, file);
    QHash<QString, QPair<qint64, qint64>> marks;
    for (auto it = doc.marks.begin(); it != doc.marks.end(); ++it) marks.insert(copies.value(it.key(), it.key()), it.value());
    doc.marks = marks; doc.organization = MediaPool::remapOrganization(doc.organization, copies);
    for (SequenceEntry &entry : doc.sequences)
        for (Clip &clip : entry.state.clips)
            if (clip.kind == "media") clip.path = copies.value(clip.path, clip.path);
    const QString projectPath = target.filePath(name + ".a1edit");
    QString error;
    if (!writeFile(projectPath, doc, &error)) return tr("Couldn't write the project: %1").arg(error);
    QString report = tr("Collected %n file(s) into %1.", "", int(copies.size())).arg(folder);
    if (!failed.isEmpty()) report += " " + tr("Missing or unreadable: %1.").arg(failed.join(", "));
    return report;
}
