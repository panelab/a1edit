#include "agentjobs.h"

#include <QTimer>

#include "bgremove.h"
#include "captionanim.h"
#include "compositor.h"
#include "facefind.h"
#include "exporter.h"
#include "mediajobs.h"
#include "formattemplates.h"
#include "motiontools.h"
#include "screentools.h"
#include "silence.h"
#include "timeline.h"
#include "transcriber.h"
#include "transcriptedit.h"
#include "screenfx.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QMap>
#include <QPointer>
#include <QThread>
#include <cmath>

namespace jobs {

namespace {

QMap<int, Job> &table()
{
    static QMap<int, Job> jobs;
    return jobs;
}

QMap<QString, Starter> &starters()
{
    static QMap<QString, Starter> map;
    return map;
}

int &serial()
{
    static int n = 0;
    return n;
}

QJsonObject toJson(const Job &job)
{
    QJsonObject o{{"id", job.id}, {"kind", job.kind}, {"state", job.state},
                  {"progress", std::round(job.progress->load() * 1000) / 1000}};
    if (!job.message.isEmpty())
        o.insert("message", job.message);
    if (job.state == "done")
        o.insert("result", job.result);
    if (!job.error.isEmpty())
        o.insert("error", job.error);
    return o;
}

void pollAll()
{
    for (Job &job : table())
        if (job.state == "running" && job.poll)
            job.poll(job);
}

// The app's own tool when the context has it (so its panels show the
// work), else one made for the timeline (headless sessions), kept as the
// timeline's child for later jobs.
template <class T> T *tool(agent::Context &context, const char *name)
{
    if (auto *own = qobject_cast<T *>(context.objects.value(QString::fromLatin1(name)).data()))
        return own;
    if (!context.timeline)
        return nullptr;
    T *made = context.timeline->template findChild<T *>(QString(), Qt::FindDirectChildrenOnly);
    return made ? made : new T(context.timeline, context.timeline);
}

// The clip a job works on: "clip", which must be a media clip.
const Clip *mediaClip(agent::Context &context, const QJsonObject &args, const char *key, QString *error)
{
    if (!context.timeline) {
        *error = "no timeline here";
        return nullptr;
    }
    if (context.readOnly) {
        *error = "read-only mode: this job changes the sequence";
        return nullptr;
    }
    const int id = args.value(QLatin1String(key)).toInt();
    const Clip *clip = context.timeline->state().find(id);
    if (!clip || clip->kind != "media") {
        *error = QStringLiteral("\"%1\" must be a media clip's id (got %2)").arg(QLatin1String(key)).arg(id);
        return nullptr;
    }
    return clip;
}

void builtIns()
{
    static bool done = false;
    if (done)
        return;
    done = true;

    addKind("transcribe", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        Transcriber *transcriber = context.transcriber;
        if (!transcriber) {
            *error = "no transcriber here";
            return false;
        }
        if (transcriber->engine().isEmpty()) {
            *error = "whisper isn't installed (whisper.cpp's whisper-cli, or OpenAI Whisper)";
            return false;
        }
        const QString scope = args.value("scope").toString("sequence");
        const QStringList before = transcriber->pending();
        int queued = 0;
        if (args.contains("paths")) {
            QStringList paths;
            for (const QJsonValue v : args.value("paths").toArray())
                paths.append(QFileInfo(v.toString()).absoluteFilePath());
            transcriber->transcribe(paths);
            queued = int(paths.size());
        } else if (auto *tools = qobject_cast<TranscriptTools *>(context.objects.value("transcriptTools").data())) {
            queued = tools->transcribeScope(scope, args.value("bin").toInt());
        } else {
            queued = transcriber->transcribeSequence();
        }
        job.message = QStringLiteral("%1 file(s) to transcribe").arg(queued);
        // What this job added, so Cancel drops only those (not files the
        // user queued from the app).
        QStringList mine = transcriber->pending();
        mine.removeIf([&](const QString &p) { return before.contains(p); });
        QPointer<Transcriber> watched(transcriber);
        if (queued == 0 || mine.isEmpty()) {
            // Nothing to do (all transcribed already): done, whatever error
            // the transcriber kept from an earlier file.
            job.poll = [watched](Job &j) {
                j.state = "done";
                j.result = QJsonObject{{"lines", watched ? int(watched->sequenceTranscript().size()) : 0}};
            };
            return true;
        }
        job.poll = [watched](Job &j) {
            if (!watched) {
                j.state = "failed";
                j.error = "the transcriber went away";
                return;
            }
            *j.progress = watched->busy() ? watched->progress() : 1.0;
            if (watched->busy() || watched->queued() > 0)
                return;
            j.state = watched->lastError().isEmpty() ? "done" : "failed";
            j.error = watched->lastError();
            j.result = QJsonObject{{"lines", int(watched->sequenceTranscript().size())}};
        };
        job.onCancel = [watched, mine] {
            if (watched)
                watched->cancelPaths(mine);
        };
        return true;
    });

    addKind("silences", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        const SequenceSet scene = context.timeline->scene();
        const TimelineState &state = context.timeline->state();
        const double fps = std::max(1.0, state.fps());
        const qint64 to = state.duration();
        const double threshold = args.value("threshold").toDouble(-45);
        const qint64 minFrames = std::llround(args.value("minSeconds").toDouble(0.5) * fps);
        const qint64 pad = std::llround(args.value("padSeconds").toDouble(0.1) * fps);
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *) -> QJsonValue {
            const silence::Levels levels = silence::measure(scene, 0, to, [&](double p) {
                progress = p;
                return !cancel.load();
            });
            return silence::summary(levels, threshold, minFrames, pad, 60);
        });
        return true;
    });

    // Move Off Faces from the Caption Style panel: composing a frame and
    // finding faces under every caption takes seconds on a long track, so
    // it runs on a worker and the move lands as one edit when it's done.
    addKind("dodgeFaces", [](agent::Context &context, const QJsonObject &, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        if (context.readOnly) {
            *error = "read-only mode: this job changes the captions";
            return false;
        }
        const TimelineState &state = context.timeline->state();
        // Faces from the picture without its captions.
        TimelineState bare = state;
        bare.showCaptions = false;
        SequenceSet scene = context.timeline->scene();
        scene.sequences[scene.root] = bare;
        struct Item {
            Caption caption;
            CaptionStyle style;
        };
        QVector<Item> items;
        for (const Caption &c : state.captions)
            if (c.track == state.activeCaptionTrack)
                items.append({c, state.captionStyleFor(c)});
        const QSize frameSize(state.width, state.height);
        const double scale = std::min(1.0, 480.0 / std::max(1, state.width));
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *) -> QJsonValue {
            Compositor compositor;
            QJsonObject places;
            int i = 0;
            for (const Item &item : items) {
                if (cancel.load())
                    break;
                const Caption &c = item.caption;
                const QImage picture = Compositor::flatten(compositor.layers(scene, c.start + c.duration / 2, scale),
                                                           (QSizeF(frameSize) * scale).toSize());
                places.insert(QString::number(c.id), captionanim::dodge(c, item.style, frameSize, facefind::faces(picture)));
                progress = double(++i) / std::max<qsizetype>(1, items.size());
            }
            return places;
        });
        // When the worker is done, apply its places here on the main thread.
        QPointer<Timeline> timeline(context.timeline);
        const auto finish = job.poll;
        job.poll = [finish, timeline](Job &j) {
            finish(j);
            if (j.state != "done")
                return;
            const QJsonObject places = j.result.toObject();
            int moved = 0;
            if (timeline) {
                timeline->editWith(QObject::tr("Move Captions off Faces"), [&](TimelineState &next) {
                    for (Caption &c : next.captions) {
                        const QJsonValue place = places.value(QString::number(c.id));
                        if (place.isUndefined())
                            continue;
                        c.place = place.toString();
                        if (!c.place.isEmpty())
                            ++moved;
                    }
                });
            }
            j.result = QJsonObject{{"moved", moved}, {"checked", int(places.size())}};
        };
        return true;
    });

    // The background renders a range plays from (Warp Stabilizer, Pixel
    // Motion Blur, Optical Flow, Morph Cut), made now rather than when the
    // monitors reach them; export makes them too, so this is for previews.
    addKind("renders", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        qint64 from = 0, to = 0;
        Exporter::range(context.timeline->state(), args.value("inOut").toBool(), {}, &from, &to);
        const SequenceSet scene = context.timeline->scene();
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *err) -> QJsonValue {
            QJsonArray made, failed;
            // Each kind reads the one before it, so a later round finds
            // what the earlier one made possible.
            for (int round = 0; round < 3; ++round) {
                const QVector<MediaJob> missing = Compositor::missingJobs(scene, from, to);
                if (missing.isEmpty())
                    break;
                for (qsizetype i = 0; i < missing.size(); ++i) {
                    QString why;
                    const bool ok = MediaJobs::runNow(missing[i], [&](double p) {
                        progress = std::min(0.99, (round + (i + std::max(0.0, p)) / missing.size()) / 3.0);
                        return !cancel.load();
                    }, &why);
                    if (cancel.load())
                        return QJsonObject{{"made", made}, {"failed", failed}};
                    (ok ? made : failed).append(QJsonObject{{"label", missing[i].label()}, {"file", missing[i].output},
                                                            {"error", why}});
                }
            }
            if (!failed.isEmpty())
                *err = QStringLiteral("%1 render(s) failed").arg(failed.size());
            return QJsonObject{{"made", made}, {"failed", failed}};
        });
        return true;
    });

    addKind("export", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        if (!context.timeline) {
            *error = "no timeline here";
            return false;
        }
        if (context.readOnly) {
            *error = "read-only mode: export writes a file";
            return false;
        }
        const QString output = QFileInfo(args.value("output").toString()).absoluteFilePath();
        if (args.value("output").toString().isEmpty()) {
            *error = "export needs \"output\"";
            return false;
        }
        if (QFileInfo::exists(output) && !args.value("overwrite").toBool()) {
            *error = output + " exists: pass \"overwrite\": true";
            return false;
        }
        // The same in-app question export_run asks before replacing a file.
        if (QFileInfo::exists(output) && context.confirm && !context.confirm("An agent wants to overwrite " + output + ".")) {
            *error = "declined in the app";
            return false;
        }
        QString preset = args.value("preset").toString();
        const QVariantMap overrides = formats::exportDefaults(context.timeline->state(), &preset);
        if (preset.isEmpty() && !Exporter::availablePresets().isEmpty())
            preset = Exporter::availablePresets().first().id;
        qint64 from = 0, to = 0;
        Exporter::range(context.timeline->state(), args.value("inOut").toBool(), {}, &from, &to);
        const SequenceSet scene = context.timeline->scene();
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *err) -> QJsonValue {
            QString renderer;
            const bool ok = Exporter::run(scene, from, to, output, preset, [&](double p) {
                progress = p;
                return !cancel.load();
            }, err, true, {}, &renderer, Exporter::Settings::fromMap(overrides));
            if (!ok && err->isEmpty())
                *err = "the export stopped";
            return QJsonObject{{"output", output}, {"preset", preset}, {"renderer", renderer}};
        });
        return true;
    });

    // Remove Background: seeds the cut (clicks, a clean plate or a smart
    // key) and runs the analysis through the clip.
    addKind("matte", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        const Clip *clip = mediaClip(context, args, "clip", error);
        if (!clip)
            return false;
        auto *matte = tool<bgremove::MatteTool>(context, "matteTool");
        const int id = clip->id;
        const QString mode = args.value("mode").toString("subject");
        const qint64 frame = std::clamp(qint64(args.value("frame").toDouble(double(clip->start))), clip->start, clip->end() - 1);
        if (mode == "key") {
            const QVariantMap keyed = matte->smartKey(id, frame);
            if (keyed.isEmpty()) {
                *error = "no even backdrop to key on that frame";
                return false;
            }
            job.state = "done";
            *job.progress = 1.0;
            job.result = QJsonObject::fromVariantMap(keyed);
            return true;
        }
        if (mode == "plate") {
            if (!matte->setCleanPlate(id, frame)) {
                *error = "couldn't set the clean plate";
                return false;
            }
        } else if (mode == "subject") {
            // Clicks in fractions of the sequence frame; by default one in
            // the middle, where the subject usually is.
            QJsonArray points = args.value("points").toArray();
            if (points.isEmpty())
                points.append(QJsonObject{{"x", 0.5}, {"y", 0.5}});
            for (const QJsonValue v : points) {
                const QJsonObject p = v.toObject();
                const QVariantList one{QVariantMap{{"x", p.value("x").toDouble(0.5)}, {"y", p.value("y").toDouble(0.5)}}};
                if (matte->stroke(id, frame, one, p.value("include").toBool(true), args.value("radius").toDouble(0.02)) < 0) {
                    *error = "the click is off the clip's picture on that frame";
                    return false;
                }
            }
        } else {
            *error = "mode is subject, plate or key";
            return false;
        }
        const int index = matte->effectIndex(id);
        const Clip *now = context.timeline->state().find(id);
        const bgremove::Request request = bgremove::request(now->effects[index], *now, context.timeline->state().fps());
        const qint64 frames = request.last - request.first + 1;
        runThreaded(job, [=](std::atomic<double> &progress, std::atomic<bool> &cancel, QString *err) -> QJsonValue {
            if (!bgremove::analyze(request, [&](double p) {
                    progress = p;
                    return !cancel.load();
                }) && !cancel.load())
                *err = "the analysis failed (is the media readable?)";
            return QJsonObject{{"clip", id}, {"effect", index}, {"frames", frames}};
        });
        return true;
    });

    // Auto Zoom on a screen recording: from its recorded clicks when it has
    // them (or "from": "clicks"), else from where the picture changes.
    addKind("autozoom", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        const Clip *clip = mediaClip(context, args, "clip", error);
        if (!clip)
            return false;
        auto *screen = tool<ScreenTools>(context, "screenTools");
        const int id = clip->id;
        const QString from = args.value("from").toString(screen->hasSidecar(id) ? "clicks" : "motion");
        if (from == "clicks") {
            const int made = screen->autoZoomFromClicks(id, args.value("scale").toDouble(2));
            if (made <= 0) {
                *error = "the clip has no recorded clicks or keys";
                return false;
            }
            job.state = "done";
            *job.progress = 1.0;
            job.result = QJsonObject{{"clip", id}, {"from", from}, {"zooms", made}};
            return true;
        }
        if (from != "motion") {
            *error = "from is clicks or motion";
            return false;
        }
        auto outcome = std::make_shared<int>(-1);
        QPointer<ScreenTools> watched(screen);
        auto connection = std::make_shared<QMetaObject::Connection>(
            QObject::connect(screen, &ScreenTools::autoZoomDone, screen, [outcome, id](int clipId, int count) {
                if (clipId == id)
                    *outcome = count;
            }));
        if (!screen->autoZoomFromMotion(id)) {
            QObject::disconnect(*connection);
            *error = "an auto zoom analysis is already running";
            return false;
        }
        // ScreenTools applies the zooms when its analysis ends; it has no
        // way to stop, so this job can't be cancelled.
        job.cancellable = false;
        job.poll = [outcome, connection, watched, id, from](Job &j) {
            if (!watched) {
                j.state = "failed";
                j.error = "the screen tools went away";
                return;
            }
            if (*outcome < 0)
                return;
            QObject::disconnect(*connection);
            *j.progress = 1.0;
            j.state = "done";
            j.result = QJsonObject{{"clip", id}, {"from", from}, {"zooms", *outcome}};
        };
        return true;
    });

    // Point tracking (a point on "clip" moves "target" along) or the auto
    // face blur ("face": true).
    addKind("track", [](agent::Context &context, const QJsonObject &args, Job &job, QString *error) {
        const Clip *clip = mediaClip(context, args, "clip", error);
        if (!clip)
            return false;
        auto *motion = tool<MotionTools>(context, "motionTools");
        if (motion->tracking()) {
            *error = "a track is already running";
            return false;
        }
        const int id = clip->id;
        const bool face = args.value("face").toBool();
        auto message = std::make_shared<QString>();
        auto finished = std::make_shared<bool>(false);
        auto connection = std::make_shared<QMetaObject::Connection>(
            QObject::connect(motion, &MotionTools::tracked, motion, [message, finished](const QString &m) {
                *message = m;
                *finished = true;
            }));
        bool started = false;
        if (face) {
            started = motion->faceBlur(id);
        } else {
            const int target = args.value("target").toInt();
            const TimelineState &state = context.timeline->state();
            started = state.find(target)
                && motion->trackPoint(id, args.value("frame").toDouble(double(clip->start)),
                                      args.value("x").toDouble(state.width / 2.0), args.value("y").toDouble(state.height / 2.0), target);
            if (!started && !state.find(target))
                *error = "\"target\" must be the id of the clip to move with the point";
        }
        if (!started) {
            QObject::disconnect(*connection);
            if (error->isEmpty())
                *error = face ? "the clip can't be tracked (a video media clip, two frames or more)"
                              : "the point is off the clip's picture, or the clip can't be tracked";
            return false;
        }
        QPointer<MotionTools> watched(motion);
        job.poll = [watched, message, finished, connection, id, face](Job &j) {
            if (!watched) {
                j.state = "failed";
                j.error = "the motion tools went away";
                return;
            }
            *j.progress = watched->tracking() ? watched->trackProgress() : 1.0;
            if (!*finished)
                return;
            QObject::disconnect(*connection);
            const QStringList failures{MotionTools::tr("The point could not be tracked."),
                                       MotionTools::tr("The tracked frames don't overlap the attached clip."),
                                       MotionTools::tr("No face found in the clip."), MotionTools::tr("The clip can't be changed.")};
            const bool ok = !failures.contains(*message);
            j.state = ok ? "done" : "failed";
            if (ok)
                j.result = QJsonObject{{"clip", id}, {"face", face}, {"message", *message}};
            else
                j.error = *message;
        };
        job.onCancel = [watched] {
            if (watched)
                watched->cancelTrack();
        };
        return true;
    });
}

} // namespace

void addKind(const QString &kind, const Starter &starter)
{
    starters().insert(kind, starter);
}

QStringList kinds()
{
    builtIns();
    return starters().keys();
}

void runThreaded(Job &job, const std::function<QJsonValue(std::atomic<double> &, std::atomic<bool> &, QString *)> &work)
{
    auto progress = job.progress;
    auto cancelled = job.cancelled;
    auto result = std::make_shared<QJsonValue>();
    auto error = std::make_shared<QString>();
    auto finished = std::make_shared<std::atomic<bool>>(false);
    QThread *thread = QThread::create([=] {
        *result = work(*progress, *cancelled, error.get());
        *finished = true;
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    // Quitting while a job runs: it's told to stop and waited for (a few
    // seconds at most) before the app's statics and caches go from under it.
    struct Live { QPointer<QThread> thread; std::shared_ptr<std::atomic<bool>> cancelled; };
    static QList<Live> live;
    static bool hooked = false;
    if (!hooked && qApp) {
        hooked = true;
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] {
            for (const Live &l : std::as_const(live))
                if (l.thread) {
                    *l.cancelled = true;
                    l.thread->wait(5000);
                }
            live.clear();
        });
    }
    live.removeIf([](const Live &l) { return !l.thread; });
    live.append({thread, cancelled});
    thread->start();
    job.poll = [=](Job &j) {
        if (!finished->load())
            return;
        j.result = *result;
        j.error = *error;
        j.state = cancelled->load() ? "cancelled" : error->isEmpty() ? "done" : "failed";
        *j.progress = 1.0;
    };
}

int start(agent::Context &context, const QString &kind, const QJsonObject &args, QString *error)
{
    builtIns();
    const auto it = starters().constFind(kind);
    if (it == starters().constEnd()) {
        *error = QStringLiteral("no job kind \"%1\" (%2)").arg(kind, kinds().join(", "));
        return 0;
    }
    Job job;
    job.id = ++serial();
    job.kind = kind;
    if (!(*it)(context, args, job, error))
        return 0;
    table().insert(job.id, job);
    return job.id;
}

QJsonObject status(int id)
{
    pollAll();
    const auto it = table().constFind(id);
    return it == table().constEnd() ? QJsonObject() : toJson(*it);
}

QJsonArray all()
{
    pollAll();
    QJsonArray list;
    for (const Job &job : table())
        list.append(toJson(job));
    return list;
}

bool cancel(int id)
{
    auto it = table().find(id);
    if (it == table().end() || it->state != "running")
        return false;
    if (!it->cancellable)
        return false;
    *it->cancelled = true;
    if (it->onCancel)
        it->onCancel();
    if (!it->poll || it->onCancel)
        it->state = "cancelled";
    return true;
}

QJsonObject wait(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress)
{
    // Negative or NaN meant "never expires": capped to an hour.
    const double seconds = std::isfinite(timeoutSeconds) ? std::clamp(timeoutSeconds, 0.0, 3600.0) : 0.0;
    QDeadlineTimer deadline(qint64(seconds * 1000));
    for (;;) {
        const QJsonObject o = status(id);
        if (o.isEmpty() || o.value("state").toString() != "running" || deadline.hasExpired())
            return o;
        if (progress && !progress(o.value("progress").toDouble(), o.value("kind").toString()))
            return o;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
        QThread::msleep(20);
    }
}

void waitAsync(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress,
               const std::function<void(const QJsonObject &)> &done)
{
    const double seconds = std::isfinite(timeoutSeconds) ? std::clamp(timeoutSeconds, 0.0, 3600.0) : 0.0;
    const QDeadlineTimer deadline(qint64(seconds * 1000));
    // True when the wait is over (and `done` has been called).
    auto check = [id, deadline, progress, done] {
        const QJsonObject o = status(id);
        if (o.isEmpty() || o.value("state").toString() != "running" || deadline.hasExpired()
            || (progress && !progress(o.value("progress").toDouble(), o.value("kind").toString()))) {
            done(o);
            return true;
        }
        return false;
    };
    if (check())
        return;
    auto *timer = new QTimer;
    timer->setInterval(50);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, check] {
        if (!check())
            return;
        timer->stop();
        timer->deleteLater();
    });
    // Quitting ends the wait unanswered (the timer goes with the app).
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, timer, &QObject::deleteLater);
    timer->start();
}

} // namespace jobs
