// The built-in commands of the registry: what an agent reads and edits.
// Each is a thin, typed wrapper over the same Timeline, MediaPool and
// Transcriber calls the panels make, so an agent's edit is exactly the edit
// I would make by hand (and undoes the same way).

#include "agentjobs.h"
#include "audiopresets.h"
#include "captionanim.h"
#include "commandregistry.h"
#include "compositor.h"
#include "effects.h"
#include "fx_puppet.h"
#include "exporter.h"
#include "facefind.h"
#include "mediainfo.h"
#include "mediapool.h"
#include "presetlibrary.h"
#include "project.h"
#include "silence.h"
#include "formattemplates.h"
#include "timeline.h"
#include "transcriber.h"
#include "transcriptedit.h"

#include <QBuffer>
#include <QDir>
#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QPainter>
#include <QThread>
#include <QTimer>
#include <QUndoStack>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace agent {

namespace {

QJsonValue failed(Call &call, const QString &message)
{
    call.fail(message);
    return {};
}

bool need(Call &call, bool ok, const QString &what)
{
    if (!ok)
        call.fail(what + " is not available here");
    return ok;
}

Timeline *tl(Call &call)
{
    return need(call, call.context.timeline, "the timeline") ? call.context.timeline.data() : nullptr;
}

QJsonObject trackJson(const TimelineState &state, int index)
{
    const Track &t = state.tracks[index];
    return {{"index", index}, {"name", state.trackName(index)}, {"video", t.video}, {"hidden", t.hidden},
            {"muted", t.muted}, {"solo", t.solo}, {"locked", t.locked}, {"syncLock", t.syncLock}};
}

// A clip's effects with every parameter's value at `frame` and its keys in
// sequence frames, from the same map Effect Controls shows.
QJsonArray effectsJson(Timeline *timeline, int id, qint64 frame)
{
    QJsonArray out;
    const QVariantMap clip = timeline->clip(id, frame);
    for (const QVariant &e : clip.value("effects").toList()) {
        const QVariantMap effect = e.toMap();
        QJsonObject params;
        for (const QVariant &p : effect.value("params").toList()) {
            const QVariantMap param = p.toMap();
            QJsonObject o{{"value", param.value("value").toDouble()}, {"default", param.value("defaultValue").toDouble()},
                          {"min", param.value("min").toDouble()}, {"max", param.value("max").toDouble()}};
            if (!param.value("choices").toStringList().isEmpty())
                o.insert("choices", QJsonArray::fromStringList(param.value("choices").toStringList()));
            if (param.value("animated").toBool()) {
                QJsonArray keys;
                for (const QVariant &k : param.value("keys").toList())
                    keys.append(QJsonObject{{"frame", k.toMap().value("frame").toDouble()}, {"value", k.toMap().value("value").toDouble()}});
                o.insert("keys", keys);
            }
            params.insert(param.value("key").toString(), o);
        }
        QJsonObject strings;
        for (const QVariant &s : effect.value("strings").toList())
            strings.insert(s.toMap().value("key").toString(), QJsonValue::fromVariant(s.toMap().value("value")));
        QJsonObject o{{"index", effect.value("index").toInt()}, {"type", effect.value("type").toString()},
                      {"name", effect.value("name").toString()}, {"enabled", effect.value("enabled").toBool()},
                      {"intrinsic", effect.value("intrinsic").toBool()}, {"params", params}};
        if (!strings.isEmpty())
            o.insert("strings", strings);
        out.append(o);
    }
    return out;
}

QJsonObject clipJson(Timeline *timeline, const TimelineState &state, const Clip &c, bool withEffects)
{
    QJsonObject o{{"id", c.id}, {"name", c.name}, {"kind", c.kind}, {"track", c.track}, {"trackName", state.trackName(c.track)},
                  {"video", c.video}, {"start", double(c.start)}, {"duration", double(c.duration)}, {"end", double(c.end())},
                  {"in", double(c.in)}, {"enabled", c.enabled}, {"speed", c.speed}, {"reverse", c.reverse},
                  {"startTimecode", state.timecode(c.start)}};
    if (!c.path.isEmpty())
        o.insert("path", c.path);
    if (withEffects)
        o.insert("effects", effectsJson(timeline, c.id, c.start));
    return o;
}

QJsonObject sequenceJson(Timeline *timeline, bool effects)
{
    const TimelineState &state = timeline->state();
    QJsonArray tracks, clips, markers, captions;
    for (int i = 0; i < state.tracks.size(); ++i)
        tracks.append(trackJson(state, i));
    for (const Clip &c : state.clips)
        clips.append(clipJson(timeline, state, c, effects));
    for (const Marker &m : state.markers)
        markers.append(QJsonObject{{"frame", double(m.frame)}, {"duration", double(m.duration)}, {"name", m.name},
                                   {"comment", m.comment}, {"color", m.color}, {"type", m.type}});
    for (const Caption &c : state.captions) {
        QJsonObject o{{"id", c.id}, {"start", double(c.start)}, {"duration", double(c.duration)}, {"text", c.text}, {"track", c.track}};
        if (!c.words.isEmpty())
            o.insert("words", c.words);
        captions.append(o);
    }
    return {{"id", timeline->activeSequence()}, {"name", timeline->activeName()}, {"width", state.width}, {"height", state.height},
            {"fps", state.fps()}, {"durationFrames", double(state.duration())}, {"duration", state.timecode(state.duration())},
            {"inPoint", double(state.inPoint)}, {"outPoint", double(state.outPoint)}, {"tracks", tracks}, {"clips", clips},
            {"markers", markers}, {"captions", captions}, {"sampleRate", state.sampleRate()}};
}

QString pngBase64(const QImage &image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

using Work = std::function<bool(std::atomic<double> &progress, std::atomic<bool> &cancel)>;
using After = std::function<QJsonValue(Call &, bool ok)>;

// Runs `work` on a worker thread, reporting its progress (0..1, written by
// the worker) every 250 ms, and finishes the command with `after` once it
// is done: nothing waits, the app keeps running (and taking input) and the
// response goes out when the worker ends. `work` owns what it touches (it
// is copied to the thread). A synchronous call runs it in place.
QJsonValue inThread(Call &call, const Work &work, const QString &label, const After &after)
{
    auto progress = std::make_shared<std::atomic<double>>(0.0);
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    auto ok = std::make_shared<bool>(false);
    Call *running = &call; // alive while the registry waits on it
    return call.await(
        [=](const Wake &wake) {
            QThread *thread = QThread::create([=] { *ok = work(*progress, *cancel); });
            auto *tick = new QTimer(thread);
            QObject::connect(tick, &QTimer::timeout, thread, [=] {
                if (!running->progress(progress->load(), label))
                    *cancel = true;
            });
            // The app quitting (stdin closed, the window shut) tells the
            // work to stop rather than waiting it out.
            QObject::connect(qApp, &QCoreApplication::aboutToQuit, thread, [=] {
                *cancel = true;
                thread->wait();
            });
            QObject::connect(thread, &QThread::finished, thread, [=] {
                tick->stop();
                // Where it ended, also for work quicker than one tick.
                running->progress(progress->load(), label);
                thread->deleteLater();
                wake();
            });
            tick->start(250);
            thread->start();
        },
        [=] { *ok = work(*progress, *cancel); }, [=](Call &c) { return after(c, *ok); });
}

// The app's question (or the context's synchronous confirm) before
// `after` goes on with the answer; no confirm at all counts as yes.
QJsonValue askFirst(Call &call, const QString &question, const std::function<QJsonValue(Call &, bool yes)> &after)
{
    auto yes = std::make_shared<bool>(true);
    Context *context = &call.context;
    return call.await(
        [=](const Wake &wake) {
            if (context->ask) {
                context->ask(question, [=](bool answer) {
                    *yes = answer;
                    wake();
                });
                return;
            }
            *yes = !context->confirm || context->confirm(question);
            wake();
        },
        [=] { *yes = !context->confirm || context->confirm(question); }, [=](Call &c) { return after(c, *yes); });
}

QVariantList transcriptWords(Call &call)
{
    if (!call.context.transcriber)
        return {};
    return transcript::words(call.context.transcriber->sequenceTranscript());
}

QJsonArray rangesJson(const QVariantList &ranges, double fps)
{
    QJsonArray out;
    for (const QVariant &r : ranges) {
        QJsonObject o = QJsonObject::fromVariantMap(r.toMap());
        o.insert("seconds", std::round((o.value("end").toDouble() - o.value("start").toDouble()) / std::max(1.0, fps) * 100) / 100);
        out.append(o);
    }
    return out;
}

int rippleDelete(Call &call, const QVariantList &ranges, const QString &label)
{
    if (!call.context.transcriber)
        return 0;
    return call.context.transcriber->deleteRanges(ranges, label);
}

void registerReads(Registry &r)
{
    r.add({"project.info", "Project info",
           "The open project: file, sequences (id, name, format, duration), active sequence, media count and bins.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QJsonArray sequences;
               for (const SequenceEntry &e : timeline->library())
                   sequences.append(QJsonObject{{"id", e.id}, {"name", e.name}, {"width", e.state.width}, {"height", e.state.height},
                                                {"fps", e.state.fps()}, {"durationFrames", double(e.state.duration())},
                                                {"clips", int(e.state.clips.size())}});
               QJsonObject o{{"sequences", sequences}, {"activeSequence", timeline->activeSequence()},
                             {"canUndo", timeline->undoStack()->canUndo()}, {"undoText", timeline->undoStack()->undoText()}};
               if (call.context.project) {
                   o.insert("path", call.context.project->path());
                   o.insert("dirty", call.context.project->dirty());
               }
               if (call.context.pool)
                   o.insert("mediaCount", int(call.context.pool->paths().size()));
               o.insert("headless", call.context.headless);
               o.insert("readOnly", call.context.readOnly);
               return o;
           }});

    r.add({"media.list", "List media and bins",
           "Every item in the Project panel with its bin, duration, size, frame rate and audio, plus the bin tree.",
           {opt("bin", "integer", "Only this bin (and below); 0 is the root", 0)}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               MediaPool *pool = call.context.pool;
               const int bin = int(call.integer("bin"));
               QJsonArray items;
               QSet<int> bins;
               for (const QVariant &v : pool->items()) {
                   QVariantMap item = v.toMap();
                   const QString key = item.value("path").toString();
                   const int itemBin = pool->binOf(key);
                   if (bin && !pool->isInside(itemBin, bin))
                       continue;
                   bins.insert(itemBin);
                   QJsonObject o;
                   for (const char *k : {"path", "name", "durationUs", "mediaWidth", "mediaHeight", "fps", "hasAudio", "hasVideo", "still", "offline"})
                       if (item.contains(k))
                           o.insert(k, QJsonValue::fromVariant(item.value(k)));
                   o.insert("bin", itemBin);
                   items.append(o);
               }
               QJsonArray binList;
               for (int id : bins)
                   if (id)
                       binList.append(QJsonObject{{"id", id}, {"name", pool->binName(id)}, {"parent", pool->binParent(id)}});
               return QJsonObject{{"media", items}, {"bins", binList}};
           }});

    r.add({"sequence.get", "Read the sequence",
           "The active sequence as JSON: format, tracks, clips (id, track, start, duration, in, path), markers, captions and "
           "In/Out. Frames are sequence frames. With effects, each clip's effects and every parameter's value and keyframes.",
           {opt("effects", "boolean", "Include each clip's effects and parameters", false)}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               return timeline ? sequenceJson(timeline, call.boolean("effects")) : QJsonValue();
           }});

    r.add({"sequence.activate", "Open a sequence", "Makes another sequence the active one (the open Timeline tab).",
           {arg("sequence", "integer", "Sequence id from project_info")}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->sequenceState(int(call.integer("sequence"))))
                   return failed(call, "no such sequence");
               timeline->openSequence(int(call.integer("sequence")));
               return QJsonObject{{"activeSequence", timeline->activeSequence()}};
           }});

    r.add({"sequence.applyTemplate", "Apply a format template",
           "Sets the sequence up for one kind of video: youtubeTutorial (1920x1080, webcam picture-in-picture over the screen "
           "recording, two-line subtitles), short (1080x1920, Smart Reframe, pop captions in the safe zone) or podcastClip "
           "(1080x1080, Smart Reframe, karaoke captions, -16 LUFS). Builds captions from the transcript when there is one; "
           "export_run then defaults to the template's preset settings. With newSequence, works on a copy.",
           {arg("template", "string", "Template", [] {
                QStringList ids;
                for (const formats::Template &t : formats::all())
                    ids.append(t.id);
                return ids;
            }()),
            opt("newSequence", "boolean", "Apply to a new copy of the sequence", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               formats::FormatTemplates templates(timeline, qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data()));
               const QVariantMap result = templates.apply(call.string("template"), call.boolean("newSequence"));
               if (result.isEmpty())
                   return failed(call, "no such template, or nothing changed");
               QJsonObject out = QJsonObject::fromVariantMap(result);
               out.insert("template", QJsonObject::fromVariantMap(templates.active()));
               return out;
           }});

    r.add({"clip.get", "Read a clip", "One clip with all its effects, every parameter's value at `frame` and its keyframes.",
           {arg("clip", "integer", "Clip id"), opt("frame", "integer", "Sequence frame to read animated values at (default: clip start)", -1)},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               if (!c)
                   return failed(call, "no such clip");
               QJsonObject o = clipJson(timeline, timeline->state(), *c, false);
               o.insert("effects", effectsJson(timeline, c->id, call.integer("frame") < 0 ? c->start : call.integer("frame")));
               return o;
           }});

    r.add({"effect.catalog", "List effects", "Every effect type that effect_add takes, with its parameters, ranges and defaults.",
           {opt("video", "boolean", "Only video (true) or only audio (false) effects"), opt("search", "string", "Name contains")},
           Reads, [](Call &call) -> QJsonValue {
               QJsonArray out;
               const QString search = call.string("search").toLower();
               for (const EffectDef &def : effects::catalog()) {
                   if (def.intrinsic || def.layer)
                       continue;
                   if (call.args.contains("video") && def.video != call.boolean("video"))
                       continue;
                   if (!search.isEmpty() && !def.name.toLower().contains(search) && !def.type.toLower().contains(search))
                       continue;
                   QJsonArray params;
                   for (const ParamDef &p : def.params) {
                       QJsonObject o{{"key", p.key}, {"label", p.label}, {"default", p.defaultValue}, {"min", p.min}, {"max", p.max}};
                       if (!p.choices.isEmpty())
                           o.insert("choices", QJsonArray::fromStringList(p.choices));
                       params.append(o);
                   }
                   out.append(QJsonObject{{"type", def.type}, {"name", def.name}, {"category", def.category}, {"video", def.video},
                                          {"params", params}});
               }
               return out;
           }});

    r.add({"preset.list", "List effect presets", "Saved and built-in effect presets that preset_apply takes, by path.", {}, Reads,
           [](Call &call) -> QJsonValue {
               if (!need(call, call.context.presets, "the preset library"))
                   return {};
               QJsonArray out;
               for (const QVariant &p : call.context.presets->presets() + call.context.presets->builtInPresets()) {
                   const QVariantMap m = p.toMap();
                   out.append(QJsonObject{{"name", m.value("name").toString()}, {"path", m.value("path").toString()},
                                          {"video", m.value("video").toBool()}, {"description", m.value("description").toString()}});
               }
               return out;
           }});

    r.add({"history.list", "Undo history", "The undo steps, oldest first, and which one is current.", {}, Reads,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QUndoStack *stack = timeline->undoStack();
               QJsonArray steps;
               for (int i = 0; i < stack->count(); ++i)
                   steps.append(stack->text(i));
               return QJsonObject{{"steps", steps}, {"index", stack->index()}};
           }});

    r.add({"transcript.get", "Read the transcript",
           "The active sequence's transcript. With words, every word with its index (for transcript_cut), start and end "
           "frames, speaker and whisper's confidence p (0..1).",
           {opt("words", "boolean", "Return words with indexes instead of lines", true)}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.transcriber, "the transcriber"))
                   return {};
               if (!call.boolean("words"))
                   return QJsonArray::fromVariantList(call.context.transcriber->sequenceTranscript());
               QJsonArray out;
               for (const QVariant &w : transcriptWords(call)) {
                   const QVariantMap m = w.toMap();
                   out.append(QJsonObject{{"index", m.value("index").toInt()}, {"text", m.value("text").toString()},
                                          {"start", m.value("start").toDouble()}, {"end", m.value("end").toDouble()},
                                          {"speaker", QJsonValue::fromVariant(m.value("speaker"))}, {"p", m.value("p", 1.0).toDouble()},
                                          {"filler", m.value("filler").toBool()}});
               }
               return out;
           }});

    r.add({"transcript.find", "Find words", "Where a phrase is said: word index ranges and frames, for transcript_cut.",
           {arg("text", "string", "Phrase to find (case and punctuation ignored)")}, Reads, [](Call &call) -> QJsonValue {
               return QJsonArray::fromVariantList(transcript::find(transcriptWords(call), call.string("text")));
           }});

    r.add({"transcript.fillers", "Find filler words",
           "Every filler word hit (um, uh, you know, I mean, plus extra phrases) as word ranges and frames, to preview "
           "before transcript_remove_fillers.",
           {list("extra", "string", "More filler phrases, like \"like\" or \"sort of\"", false)}, Reads, [](Call &call) -> QJsonValue {
               QStringList extra;
               for (const QJsonValue v : call.array("extra"))
                   extra.append(v.toString());
               return QJsonArray::fromVariantList(transcript::fillers(transcriptWords(call), extra));
           }});

    r.add({"transcript.takes", "Find repeated takes",
           "Sentences said again soon after (a retake). Each hit is an earlier take to drop, with the kept take's word range.",
           {opt("threshold", "number", "How alike (0..1) two sentences must be", 0.6)}, Reads, [](Call &call) -> QJsonValue {
               const double fps = call.context.timeline ? call.context.timeline->state().fps() : 30;
               return QJsonArray::fromVariantList(
                   transcript::repeatedTakes(transcriptWords(call), call.number("threshold"), 2, std::llround(fps * 0.6)));
           }});

    r.add({"transcript.lowConfidence", "Unsure words", "Words whisper was unsure of (confidence p below the threshold).",
           {opt("threshold", "number", "Confidence below which a word is listed", 0.5)}, Reads, [](Call &call) -> QJsonValue {
               return QJsonArray::fromVariantList(transcript::lowConfidence(transcriptWords(call), call.number("threshold")));
           }});

    r.add({"audio.summary", "Audio summary",
           "Measures the sequence's mix (or a frame range): integrated loudness (LUFS), true and sample peak, loudness range, "
           "silent ranges and a coarse waveform of peak dB, so the sound can be judged without listening.",
           {opt("start", "integer", "First frame", 0), opt("end", "integer", "End frame (default: sequence end)", -1),
            opt("threshold", "number", "Silence threshold in dBFS", -45.0), opt("minSeconds", "number", "Shortest silence listed", 0.5),
            opt("padSeconds", "number", "Kept either side of a silence", 0.0), opt("buckets", "integer", "Waveform points", 60)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const double fps = std::max(1.0, state.fps());
               const qint64 from = std::max<qint64>(0, call.integer("start"));
               const qint64 to = call.integer("end") > from ? call.integer("end") : state.duration();
               const SequenceSet scene = timeline->scene();
               auto levels = std::make_shared<silence::Levels>();
               return inThread(call, [scene, from, to, levels](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   *levels = silence::measure(scene, from, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return !cancel.load();
               }, "Measuring audio", [levels, fps](Call &call, bool measured) -> QJsonValue {
                   // Cancelled part way: an error, not a measurement of the first part.
                   if (!measured)
                       return failed(call, "cancelled");
                   return silence::summary(*levels, call.number("threshold"), std::llround(call.number("minSeconds") * fps),
                                           std::llround(call.number("padSeconds") * fps), int(call.integer("buckets")));
               });
           }});

    r.add({"audio.silences", "Find silences",
           "Silent stretches of the mix from its levels: quieter than the threshold for at least minSeconds, shrunk by "
           "padSeconds each side. Shown as red ranges in the app before audio_remove_silences.",
           {opt("threshold", "number", "dBFS", -45.0), opt("minSeconds", "number", "Shortest silence", 0.5),
            opt("padSeconds", "number", "Kept either side", 0.1)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const double fps = std::max(1.0, timeline->state().fps());
               const SequenceSet scene = timeline->scene();
               const qint64 to = timeline->state().duration();
               auto levels = std::make_shared<silence::Levels>();
               return inThread(call, [scene, to, levels](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   *levels = silence::measure(scene, 0, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return !cancel.load();
               }, "Measuring audio", [levels, fps](Call &call, bool measured) -> QJsonValue {
                   // Cancelled part way: an error, not a measurement of the first part.
                   if (!measured)
                       return failed(call, "cancelled");
                   QVariantList ranges;
                   for (const silence::Range &range : silence::silentRanges(levels->rmsDb, 0, call.number("threshold"),
                                                                            std::llround(call.number("minSeconds") * fps),
                                                                            std::llround(call.number("padSeconds") * fps)))
                       ranges.append(QVariantMap{{"start", range.start}, {"end", range.end}});
                   if (auto *tools = call.context.objects.value("transcriptTools").data())
                       QMetaObject::invokeMethod(tools, "setPreview", Q_ARG(QVariantList, ranges), Q_ARG(QString, QStringLiteral("silence")));
                   return rangesJson(ranges, fps);
               });
           }});

    r.add({"frame.render", "Render a frame",
           "Renders one frame of the sequence to PNG and returns it as an image, so the result can be looked at.",
           {arg("frame", "integer", "Sequence frame"), opt("width", "integer", "Output width in pixels (0 full size)", 640),
            opt("path", "string", "Also save the PNG here")},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               // Composed on a worker: the app keeps drawing meanwhile.
               const SequenceSet scene = timeline->scene();
               const TimelineState &st = timeline->state();
               const int width = int(call.integer("width"));
               const qint64 at = call.integer("frame");
               const double scale = width > 0 ? std::min(1.0, double(width) / std::max(1, st.width)) : 1.0;
               const QSize size = (QSizeF(st.width, st.height) * scale).toSize().expandedTo(QSize(16, 9));
               auto image = std::make_shared<QImage>();
               return inThread(call, [scene, at, scale, size, image](std::atomic<double> &, std::atomic<bool> &) {
                   Compositor compositor;
                   *image = Compositor::flatten(compositor.layers(scene, at, scale), size);
                   return true;
               }, "Rendering", [image](Call &call, bool) -> QJsonValue {
                   Timeline *timeline = tl(call);
                   if (!timeline)
                       return {};
                   QJsonObject o{{"frame", double(call.integer("frame"))}, {"width", image->width()}, {"height", image->height()},
                                 {"timecode", timeline->state().timecode(call.integer("frame"))}};
                   if (!call.string("path").isEmpty()) {
                       if (!image->save(call.string("path")))
                           return failed(call, "couldn't write " + call.string("path"));
                       o.insert("path", QFileInfo(call.string("path")).absoluteFilePath());
                   }
                   call.content.append(QJsonObject{{"type", "image"}, {"data", pngBase64(*image)}, {"mimeType", "image/png"}});
                   return o;
               });
           }});

    r.add({"frame.contactSheet", "Contact sheet",
           "A grid of frames spread over the sequence (or a range) with their timecodes, as one PNG image.",
           {opt("count", "integer", "How many frames", 12), opt("columns", "integer", "Frames per row", 4),
            opt("width", "integer", "Width of each frame in pixels", 240), opt("start", "integer", "First frame", 0),
            opt("end", "integer", "End frame (default: sequence end)", -1), opt("path", "string", "Also save the PNG here")},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const qint64 from = std::max<qint64>(0, call.integer("start"));
               const qint64 to = call.integer("end") > from ? call.integer("end") : state.duration();
               const int count = int(std::clamp<qint64>(call.integer("count"), 1, 64));
               const int columns = int(std::clamp<qint64>(call.integer("columns"), 1, count));
               const int cell = int(std::clamp<qint64>(call.integer("width"), 64, 960));
               const int cellH = int(std::round(cell * double(state.height) / std::max(1, state.width)));
               const int label = 18, rows = (count + columns - 1) / columns;
               // Every cell composed on one worker with one compositor and one
               // copy of the scene (warm decoders), the app drawing meanwhile.
               const SequenceSet scene = timeline->scene();
               const double scale = std::min(1.0, double(cell) / std::max(1, state.width));
               const QSize size = (QSizeF(state.width, state.height) * scale).toSize().expandedTo(QSize(16, 9));
               QVector<qint64> at;
               for (int i = 0; i < count; ++i)
                   at.append(from + (to - from) * (2 * i + 1) / (2 * count));
               struct Cells {
                   QVector<QImage> images;
                   int made = 0;
               };
               auto cells = std::make_shared<Cells>();
               cells->images.resize(count);
               return inThread(call, [scene, at, scale, size, count, cells](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   Compositor compositor;
                   for (int i = 0; i < count && !cancel.load(); ++i) {
                       cells->images[i] = Compositor::flatten(compositor.layers(scene, at[i], scale), size);
                       cells->made = i + 1;
                       progress = double(i + 1) / count;
                   }
                   return true;
               }, "Rendering frames", [cells, at, columns, rows, cell, cellH, label](Call &call, bool) -> QJsonValue {
                   Timeline *timeline = tl(call);
                   if (!timeline)
                       return {};
                   const TimelineState &state = timeline->state();
                   QImage sheet(columns * cell, rows * (cellH + label), QImage::Format_RGB32);
                   sheet.fill(QColor("#1e1e1e"));
                   QPainter painter(&sheet);
                   QFont font = painter.font();
                   font.setPixelSize(12);
                   painter.setFont(font);
                   QJsonArray frames;
                   for (int i = 0; i < cells->made; ++i) {
                       const qint64 frame = at[i];
                       const int x = (i % columns) * cell, y = (i / columns) * (cellH + label);
                       painter.drawImage(QRect(x, y, cell, cellH), cells->images[i]);
                       painter.setPen(QColor("#d0d0d0"));
                       painter.drawText(QRect(x + 4, y + cellH, cell - 8, label), Qt::AlignVCenter | Qt::AlignLeft,
                                        QStringLiteral("%1  #%2").arg(state.timecode(frame)).arg(frame));
                       frames.append(double(frame));
                   }
                   painter.end();
                   QJsonObject o{{"frames", frames}, {"width", sheet.width()}, {"height", sheet.height()}};
                   if (!call.string("path").isEmpty()) {
                       if (!sheet.save(call.string("path")))
                           return failed(call, "couldn't write " + call.string("path"));
                       o.insert("path", QFileInfo(call.string("path")).absoluteFilePath());
                   }
                   call.content.append(QJsonObject{{"type", "image"}, {"data", pngBase64(sheet)}, {"mimeType", "image/png"}});
                   return o;
               });
           }});

    r.add({"export.presets", "Export presets", "The export presets this machine's ffmpeg can encode (ids for export_run).", {},
           Reads, [](Call &) -> QJsonValue {
               QJsonArray list;
               for (const Exporter::Preset &p : Exporter::availablePresets())
                   list.append(QJsonObject{{"id", p.id}, {"label", p.label}, {"extension", p.extension}, {"kind", p.kind}});
               return list;
           }});
}

void registerEdits(Registry &r)
{
    r.add({"media.import", "Import media", "Adds files to the Project panel (into a bin, if given). Returns what came in.",
           {list("paths", "string", "Absolute file paths"), opt("bin", "integer", "Bin id", 0)}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               QJsonArray added, failedPaths;
               for (const QJsonValue v : call.array("paths")) {
                   const QString path = QFileInfo(v.toString()).absoluteFilePath();
                   const MediaInfo info = MediaInfo::probe(path);
                   if (!info.valid) {
                       failedPaths.append(QJsonObject{{"path", path}, {"error", info.error}});
                       continue;
                   }
                   // Media import isn't on the undo stack: a dry run only checks.
                   if (call.dryRun || call.context.pool->addNow(path, int(call.integer("bin"))))
                       added.append(QJsonObject{{"path", path}, {"durationUs", double(info.durationUs)}, {"hasVideo", info.hasVideo},
                                                {"hasAudio", info.hasAudio}, {"width", info.width}, {"height", info.height}});
               }
               if (added.isEmpty() && !failedPaths.isEmpty())
                   return failed(call, failedPaths.first().toObject().value("error").toString());
               return QJsonObject{{"imported", added}, {"failed", failedPaths}};
           }});

    r.add({"media.remove", "Remove media", "Removes items from the project; clips using them go offline. Destructive.",
           {list("paths", "string", "Media paths")}, Edits | Destructive, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.pool, "the media pool"))
                   return {};
               int n = 0;
               for (const QJsonValue v : call.array("paths"))
                   if (call.context.pool->paths().contains(v.toString())) {
                       if (!call.dryRun)
                           call.context.pool->remove(v.toString());
                       ++n;
                   }
               return QJsonObject{{"removed", n}};
           }});

    r.add({"clip.place", "Place media",
           "Puts a media file (imported first if needed) on the timeline at a frame: overwrite, or insert to push later clips "
           "along. Video and audio land on the targeted tracks unless a track is given. Returns the new clips.",
           {arg("path", "string", "Media path"), opt("frame", "integer", "Sequence frame (default: the end)", -1),
            opt("track", "integer", "Track index (default: targeted)", -1), opt("insert", "boolean", "Insert instead of overwrite", false),
            opt("inSeconds", "number", "Source In point in seconds", -1.0), opt("outSeconds", "number", "Source Out point in seconds", -1.0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QString path = QFileInfo(call.string("path")).absoluteFilePath();
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : timeline->duration();
               // A dry run imports nothing (the import is not on the undo
               // stack, so it would stay behind).
               if (call.dryRun && call.context.pool && !call.context.pool->paths().contains(path)) {
                   if (!QFileInfo::exists(path))
                       return failed(call, "no such file: " + path);
                   return QJsonObject{{"wouldImport", path}, {"frame", frame}};
               }
               if (call.context.pool && !call.context.pool->paths().contains(path) && !call.context.pool->addNow(path))
                   return failed(call, "couldn't import " + path);
               const qint64 inUs = call.number("inSeconds") >= 0 ? qint64(call.number("inSeconds") * 1e6) : -1;
               const qint64 outUs = call.number("outSeconds") >= 0 ? qint64(call.number("outSeconds") * 1e6) : -1;
               const QVariantList placed = timeline->placeMedia(path, frame, int(call.integer("track")), call.boolean("insert"), inUs, outUs);
               if (placed.isEmpty())
                   return failed(call, "nothing was placed (locked or missing track?)");
               QJsonArray clips;
               for (const QVariant &id : placed)
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       clips.append(clipJson(timeline, timeline->state(), *c, false));
               return QJsonObject{{"clips", clips}};
           }});

    r.add({"clip.trim", "Trim a clip",
           "Moves a clip's head (start) or tail (end) edge by delta frames (positive moves it later). With ripple, later "
           "clips follow.",
           {arg("clip", "integer", "Clip id"), arg("edge", "string", "Which edge", {"head", "tail"}), arg("delta", "integer", "Frames"),
            opt("ripple", "boolean", "Ripple trim", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->trimClip(int(call.integer("clip")), call.string("edge") == "head", call.integer("delta"), call.boolean("ripple")))
                   return failed(call, "the trim didn't apply (no media left, or blocked)");
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               return c ? QJsonValue(clipJson(timeline, timeline->state(), *c, false)) : QJsonValue(true);
           }});

    r.add({"clip.split", "Split", "Cuts one clip (or, without a clip, every clip on unlocked tracks) at a frame.",
           {arg("frame", "integer", "Sequence frame"), opt("clip", "integer", "Clip id (default: all tracks)", -1)}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const bool ok = call.integer("clip") >= 0 ? timeline->splitClip(int(call.integer("clip")), call.integer("frame"))
                                                         : timeline->splitAt(call.integer("frame"), true);
               if (!ok)
                   return failed(call, "nothing to split there");
               return QJsonObject{{"clips", int(timeline->state().clips.size())}};
           }});

    r.add({"clip.delete", "Delete clips", "Removes clips; with ripple the gap closes.",
           {list("clips", "integer", "Clip ids"), opt("ripple", "boolean", "Ripple delete", false)}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               timeline->selectIds(call.ids("clips"));
               if (timeline->selection().isEmpty())
                   return failed(call, "no such clips");
               if (!timeline->deleteSelection(call.boolean("ripple")))
                   return failed(call, "couldn't delete");
               return QJsonObject{{"clips", int(timeline->state().clips.size())}};
           }});

    r.add({"range.delete", "Delete a range",
           "Takes frames [start, end) out of every unlocked track: ripple (extract, later clips move up) or lift (leave a gap).",
           {arg("start", "integer", "First frame"), arg("end", "integer", "End frame (exclusive)"), opt("ripple", "boolean", "Extract", true)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const qint64 a = call.integer("start"), b = call.integer("end");
               if (b <= a)
                   return failed(call, "end must be after start");
               const bool ok = timeline->editWith(QObject::tr("Delete Range"), [&](TimelineState &state) {
                   state.lift(a, b, call.boolean("ripple"));
               });
               if (!ok)
                   return failed(call, "nothing in that range");
               return QJsonObject{{"durationFrames", double(timeline->duration())}};
           }});

    r.add({"clip.move", "Move clips", "Moves clips by frames in time and by tracks up (negative) or down.",
           {list("clips", "integer", "Clip ids"), arg("frames", "integer", "Frames later (negative: earlier)"),
            opt("tracks", "integer", "Tracks to move by", 0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->moveClips(call.ids("clips"), call.integer("frames"), int(call.integer("tracks"))))
                   return failed(call, "the move didn't apply (overlap with a locked track or before frame 0?)");
               QJsonArray clips;
               for (const QVariant &id : call.ids("clips"))
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       clips.append(clipJson(timeline, timeline->state(), *c, false));
               return QJsonObject{{"clips", clips}};
           }});

    r.add({"clip.set", "Set a clip property",
           "Sets one clip property on clips: opacity, scale, x, y, rotation, volume, enabled, name and the other keys "
           "sequence_get shows.",
           {list("clips", "integer", "Clip ids"), arg("key", "string", "Property"), arg("value", "any", "New value")}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->setClipValue(call.ids("clips"), call.string("key"), call.args.value("value").toVariant()))
                   return failed(call, "nothing changed");
               return true;
           }});

    r.add({"effect.add", "Add an effect", "Adds an effect (a type from effect_catalog) to the end of each clip's effect list.",
           {list("clips", "integer", "Clip ids"), arg("type", "string", "Effect type")}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!effects::find(call.string("type")))
                   return failed(call, "no effect type \"" + call.string("type") + "\" (see effect_catalog)");
               if (!timeline->addEffect(call.ids("clips"), call.string("type")))
                   return failed(call, "couldn't add it (a video effect on audio, or the reverse?)");
               QJsonArray out;
               for (const QVariant &id : call.ids("clips"))
                   if (const Clip *c = timeline->state().find(id.toInt()))
                       out.append(QJsonObject{{"clip", c->id}, {"index", int(c->effects.size()) - 1}});
               return QJsonObject{{"added", out}};
           }});

    r.add({"effect.remove", "Remove an effect", "Removes the effect at an index from a clip.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index")}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removeEffect(int(call.integer("clip")), int(call.integer("effect"))))
                   return failed(call, "no such effect");
               return true;
           }});

    r.add({"effect.setParam", "Set a parameter",
           "Sets an effect parameter. On an animated parameter the value goes in as a keyframe at `frame`.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index (clip_get lists them)"),
            arg("param", "string", "Parameter key"), arg("value", "number", "Value"), opt("frame", "integer", "Sequence frame for animated values", -1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               if (!c)
                   return failed(call, "no such clip");
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               if (!timeline->setParam(c->id, int(call.integer("effect")), call.string("param"), call.number("value"), frame))
                   return failed(call, "nothing changed (wrong effect index or parameter key?)");
               return true;
           }});

    r.add({"effect.setString", "Set a text, color or file setting",
           "Sets one of an effect's text settings: a color (\"#rrggbb\", keyed at `frame` when its stopwatch is on), a "
           "font, text, a choice, or a file such as Particles' Sprite picture (an absolute path; empty clears it). "
           "clip_get lists each effect's strings with their kinds.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index (clip_get lists them)"),
            arg("key", "string", "Setting key, e.g. \"sprite\" or \"color\""), arg("value", "string", "New value"),
            opt("frame", "integer", "Sequence frame for keyed colors", -1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               const int index = int(call.integer("effect"));
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               const QString key = call.string("key");
               QString value = call.string("value");
               const EffectDef *def = effects::find(c->effects[index].type);
               const StringDef *setting = nullptr;
               for (const StringDef &s : def ? def->strings : QVector<StringDef>{})
                   if (s.key == key)
                       setting = &s;
               if (!setting)
                   return failed(call, "\"" + key + "\" isn't a text setting of this effect");
               if (setting->kind == "file" && !value.isEmpty()) {
                   const QFileInfo file(value);
                   if (!file.isFile())
                       return failed(call, "no file at " + value);
                   value = file.absoluteFilePath();
               }
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               const bool changed = setting->kind == "color" ? timeline->setColor(c->id, index, key, value, frame)
                                                             : timeline->setString(c->id, index, key, value);
               if (!changed)
                   return failed(call, "nothing changed");
               return true;
           }});

    r.add({"keyframe.add", "Add keyframe(s)",
           "Animates a parameter (if it wasn't) and sets one keyframe (`frame`, `value`) or a batch (`keyframes`: [{frame, value, interpolation}]). "
           "Supports interpolation: Linear, Bezier, Auto Bezier, Continuous Bezier, Hold, Ease In, Ease Out.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("param", "string", "Parameter key"),
            opt("frame", "integer", "Sequence frame (omit when passing `keyframes`)", -1),
            opt("value", "number", "Value (omit when passing `keyframes`)", 0.0),
            opt("interpolation", "string", "Interpolation mode", "",
                {"", "Linear", "Bezier", "Auto Bezier", "Continuous Bezier", "Hold", "Ease In", "Ease Out"}),
            list("keyframes", "object", "Optional array of {frame, value, interpolation} to add in one call", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const QString param = call.string("param");
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               bool animatable = false;
               if (const EffectDef *def = effects::find(c->effects[index].type))
                   for (const ParamDef &p : def->params)
                       animatable |= p.key == param && p.animatable;
               if (!animatable)
                   return failed(call, "\"" + param + "\" can't be animated on this effect");
               auto interpCode = [](const QString &name) -> int {
                   const QString n = name.trimmed().toLower();
                   if (n == "linear") return 0;
                   if (n == "hold") return 1;
                   if (n == "bezier") return 2;
                   if (n == "ease in" || n == "easein") return 3;
                   if (n == "ease out" || n == "easeout") return 4;
                   if (n == "auto bezier" || n == "autobezier") return 5;
                   if (n == "continuous bezier" || n == "continuousbezier") return 6;
                   return -1;
               };
               QJsonArray batch = call.array("keyframes");
               if (batch.isEmpty()) {
                   if (call.integer("frame") < 0)
                       return failed(call, "pass either `frame` + `value` or `keyframes`");
                   batch.append(QJsonObject{{"frame", double(call.integer("frame"))},
                                            {"value", call.number("value")},
                                            {"interpolation", call.string("interpolation")}});
               }
               int added = 0;
               qint64 lastFrame = 0;
               for (const QJsonValue &v : std::as_const(batch)) {
                   const QJsonObject k = v.toObject();
                   const qint64 frame = qint64(k.value("frame").toDouble());
                   const double val = k.value("value").toDouble();
                   const Clip *cur = timeline->state().find(id);
                   if (cur && index < cur->effects.size() && !cur->effects[index].params.value(param).animated())
                       timeline->setAnimated(id, index, param, true, frame);
                   timeline->setParam(id, index, param, val, frame);
                   const int ic = interpCode(k.value("interpolation").toString(call.string("interpolation")));
                   if (ic >= 0)
                       timeline->setKeyInterpolation(id, index, param, double(frame), ic);
                   lastFrame = frame;
                   ++added;
               }
               return QJsonObject{{"clip", id}, {"effect", index}, {"param", param}, {"frame", double(lastFrame)}, {"count", added}};
           }});

    r.add({"keyframe.list", "List keyframes",
           "Reads all keyframes (frame, value, interpolation, handles) on a clip effect, optionally filtered to one parameter.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"),
            opt("param", "string", "Optional parameter key filter", "")},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               const QString filter = call.string("param");
               static const char *interpNames[] = {"Linear", "Hold", "Bezier", "Ease In", "Ease Out", "Auto Bezier", "Continuous Bezier"};
               QJsonObject out;
               const Effect &ef = c->effects[index];
               for (auto it = ef.params.constBegin(); it != ef.params.constEnd(); ++it) {
                   if (!filter.isEmpty() && it.key() != filter)
                       continue;
                   if (!it.value().animated() && filter.isEmpty())
                       continue;
                   const QVariantMap graph = timeline->paramGraph(id, index, it.key(), 2);
                   QJsonArray keys;
                   for (const QVariant &kv : graph.value("keys").toList()) {
                       const QVariantMap km = kv.toMap();
                       const int ic = std::clamp(km.value("interpolation").toInt(), 0, 6);
                       keys.append(QJsonObject{{"frame", km.value("frame").toDouble()},
                                               {"value", km.value("value").toDouble()},
                                               {"interpolation", QString::fromLatin1(interpNames[ic])},
                                               {"inSpeed", km.value("inSpeed").toDouble()},
                                               {"inInfluence", km.value("inInfluence").toDouble()},
                                               {"outSpeed", km.value("outSpeed").toDouble()},
                                               {"outInfluence", km.value("outInfluence").toDouble()}});
                   }
                   out.insert(it.key(), keys);
               }
               return QJsonObject{{"clip", id}, {"effect", index}, {"keyframes", out}};
           }});

    r.add({"keyframe.remove", "Remove keyframe(s)",
           "Removes one or more keyframes at sequence frame(s) from an animated parameter.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("param", "string", "Parameter key"),
            list("frames", "number", "Sequence frame(s) to remove")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const QString param = call.string("param");
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               int removed = 0;
               for (const QJsonValue &fv : call.array("frames")) {
                   const qint64 frame = std::llround(fv.toDouble());
                   const Clip *cur = timeline->state().find(id);
                   if (!cur || index >= cur->effects.size())
                       break;
                   const QVariantList keys = timeline->paramGraph(id, index, param, 2).value("keys").toList();
                   bool hasKey = false;
                   for (const QVariant &kv : keys)
                       if (std::abs(kv.toMap().value("frame").toDouble() - double(frame)) < 0.5) { hasKey = true; break; }
                   if (hasKey && timeline->toggleKey(id, index, param, frame))
                       ++removed;
               }
               return QJsonObject{{"removed", removed}};
           }});

    r.add({"keyframe.clear", "Clear keyframes",
           "Turns animation off and removes all keyframes on one parameter, or on every animated parameter of an effect if `param` is omitted.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"),
            opt("param", "string", "Optional parameter key (omit to clear all parameters on this effect)", ""),
            opt("frame", "integer", "Sequence frame whose value is kept", -1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               const QString only = call.string("param");
               QStringList targets;
               if (!only.isEmpty()) {
                   targets.append(only);
               } else {
                   for (auto it = c->effects[index].params.constBegin(); it != c->effects[index].params.constEnd(); ++it)
                       if (it.value().animated())
                           targets.append(it.key());
               }
               int cleared = 0;
               for (const QString &k : targets)
                   if (timeline->setAnimated(id, index, k, false, frame))
                       ++cleared;
               return QJsonObject{{"cleared", cleared}};
           }});

    r.add({"keyframe.setInterpolation", "Set keyframe interpolation",
           "Changes temporal interpolation (Linear, Bezier, Auto Bezier, Continuous Bezier, Hold, Ease In, Ease Out) on a keyframe.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("param", "string", "Parameter key"),
            arg("frame", "number", "Sequence frame"),
            arg("interpolation", "string", "Interpolation mode",
                {"Linear", "Bezier", "Auto Bezier", "Continuous Bezier", "Hold", "Ease In", "Ease Out"})},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QString n = call.string("interpolation").trimmed().toLower();
               int ic = 0;
               if (n == "hold") ic = 1;
               else if (n == "bezier") ic = 2;
               else if (n == "ease in") ic = 3;
               else if (n == "ease out") ic = 4;
               else if (n == "auto bezier") ic = 5;
               else if (n == "continuous bezier") ic = 6;
               if (!timeline->setKeyInterpolation(int(call.integer("clip")), int(call.integer("effect")),
                                                  call.string("param"), call.number("frame"), ic))
                   return failed(call, "no such keyframe");
               return true;
           }});

    r.add({"keyframe.setHandles", "Set keyframe Bezier handles",
           "Sets Bezier velocity and influence (0..100%) on a keyframe for custom easing curves.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("param", "string", "Parameter key"),
            arg("frame", "number", "Sequence frame"),
            arg("inSpeed", "number", "Incoming velocity"), arg("inInfluence", "number", "Incoming influence (0..100)"),
            arg("outSpeed", "number", "Outgoing velocity"), arg("outInfluence", "number", "Outgoing influence (0..100)")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->setKeyHandles(int(call.integer("clip")), int(call.integer("effect")), call.string("param"),
                                            call.number("frame"), call.number("inSpeed"), call.number("inInfluence"),
                                            call.number("outSpeed"), call.number("outInfluence"), 2))
                   return failed(call, "no such keyframe");
               return true;
           }});

    r.add({"effect.setParams", "Set multiple effect parameters",
           "Sets multiple numeric parameters, string/color settings, and optional enabled state on a clip effect in one call.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"),
            opt("params", "object", "Map of {paramKey: number}", QJsonObject()),
            opt("strings", "object", "Map of {stringKey: string}", QJsonObject()),
            opt("frame", "integer", "Sequence frame for animated values/colors", -1),
            opt("enabled", "any", "Optional boolean to enable/disable the effect")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip")), index = int(call.integer("effect"));
               const Clip *c = timeline->state().find(id);
               if (!c || index < 0 || index >= c->effects.size())
                   return failed(call, "no such clip or effect");
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               const EffectDef *def = effects::find(c->effects[index].type);
               int changed = 0;
               if (call.args.value("enabled").isBool())
                   if (timeline->setEffectEnabled(id, index, call.args.value("enabled").toBool()))
                       ++changed;
               const QJsonObject params = call.args.value("params").toObject();
               for (auto it = params.constBegin(); it != params.constEnd(); ++it)
                   if (timeline->setParam(id, index, it.key(), it.value().toDouble(), frame))
                       ++changed;
               const QJsonObject strings = call.args.value("strings").toObject();
               for (auto it = strings.constBegin(); it != strings.constEnd(); ++it) {
                   bool isColor = false;
                   for (const StringDef &sd : def ? def->strings : QVector<StringDef>{})
                       if (sd.key == it.key() && sd.kind == "color")
                           isColor = true;
                   const bool ok = isColor ? timeline->setColor(id, index, it.key(), it.value().toString(), frame)
                                           : timeline->setString(id, index, it.key(), it.value().toString());
                   if (ok)
                       ++changed;
               }
               return QJsonObject{{"clip", id}, {"effect", index}, {"changed", changed}};
           }});

    r.add({"effect.setEnabled", "Enable or bypass a clip effect",
           "Toggles whether a clip effect is enabled or bypassed.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index"), arg("enabled", "boolean", "True to enable, false to bypass")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               timeline->setEffectEnabled(int(call.integer("clip")), int(call.integer("effect")), call.boolean("enabled"));
               return true;
           }});

    r.add({"effect.reset", "Reset a clip effect",
           "Resets all parameters and clears all keyframes on a clip effect back to defaults.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Effect index")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               timeline->resetEffect(int(call.integer("clip")), int(call.integer("effect")));
               return true;
           }});

    r.add({"effect.reorder", "Reorder a clip effect",
           "Moves an effect in a clip's effect stack from index `from` to index `to`.",
           {arg("clip", "integer", "Clip id"), arg("from", "integer", "Current index"), arg("to", "integer", "Target index")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->moveEffect(int(call.integer("clip")), int(call.integer("from")), int(call.integer("to"))))
                   return failed(call, "couldn't reorder effect");
               return true;
           }});

    r.add({"effect.copy", "Copy effects between clips",
           "Copies non-intrinsic (or selected) effects from one clip onto target clip(s).",
           {arg("fromClip", "integer", "Source clip id"), list("toClips", "integer", "Target clip ids"),
            list("effects", "integer", "Optional effect indexes to copy (default: all non-intrinsic)", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int srcId = int(call.integer("fromClip"));
               const Clip *src = timeline->state().find(srcId);
               if (!src)
                   return failed(call, "no such source clip");
               QVariantList idxs = call.ids("effects");
               if (idxs.isEmpty())
                   for (int i = 0; i < src->effects.size(); ++i) {
                       const EffectDef *d = effects::find(src->effects[i].type);
                       if (!d || !d->intrinsic)
                           idxs.append(i);
                   }
               const QJsonArray chain = timeline->effectsJson(srcId, idxs);
               if (chain.isEmpty())
                   return failed(call, "no effects to copy");
               if (!timeline->applyEffects(call.ids("toClips"), chain, QObject::tr("Copy Effects")))
                   return failed(call, "couldn't paste effects");
               return QJsonObject{{"copied", chain.size()}};
           }});

    r.add({"title.add", "Add a title clip",
           "Places a new Title (text graphic) clip directly on a video track at exact `start` and `duration`, with optional styling.",
           {arg("start", "integer", "First sequence frame"), arg("duration", "integer", "Duration in frames"),
            arg("text", "string", "Text content"),
            opt("track", "integer", "Video track index (default: 0 / V1)", 0),
            opt("font", "string", "Font family", ""), opt("size", "number", "Font pixel size", 0.0),
            opt("weight", "string", "Font weight (e.g. Regular, Medium, Bold)", ""),
            opt("color", "string", "Text hex color (e.g. #ffffff)", ""),
            opt("align", "string", "Text alignment", "", {"", "Left", "Center", "Right"}),
            opt("x", "number", "Horizontal offset in pixels", 0.0),
            opt("y", "number", "Vertical offset in pixels", 0.0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const qint64 start = call.integer("start");
               const qint64 duration = std::max<qint64>(1, call.integer("duration"));
               const int track = int(call.integer("track"));
               const QString text = call.string("text");
               int id = 0;
               timeline->editWith(QObject::tr("New Title"), [&](TimelineState &st) {
                   if (track < 0 || track >= st.tracks.size() || !st.tracks[track].video)
                       return;
                   id = st.placeTitle(start, track, duration, text);
                   if (Clip *c = st.find(id)) {
                       for (Effect &e : c->effects) {
                           if (e.type != "text")
                               continue;
                           if (!call.string("font").isEmpty()) e.strings["font"] = call.string("font");
                           if (call.number("size") > 0) e.params["size"].value = call.number("size");
                           if (!call.string("weight").isEmpty()) e.strings["weight"] = call.string("weight");
                           if (!call.string("color").isEmpty()) e.strings["color"] = call.string("color");
                           if (!call.string("align").isEmpty()) e.strings["align"] = call.string("align");
                           if (call.args.contains("x")) e.params["x"].value = call.number("x");
                           if (call.args.contains("y")) e.params["y"].value = call.number("y");
                           break;
                       }
                   }
               });
               if (id <= 0)
                   return failed(call, "couldn't place title (check video track index)");
               const Clip *c = timeline->state().find(id);
               return c ? QJsonValue(clipJson(timeline, timeline->state(), *c, false)) : QJsonValue(QJsonObject{{"id", id}});
           }});

    r.add({"synthetic.add", "Add a synthetic clip",
           "Places a Color Matte, Black Video, Transparent Video, Adjustment Layer, or Bars and Tone clip directly on a track.",
           {arg("kind", "string", "Synthetic clip kind", {"matte", "black", "transparent", "adjustment", "bars", "hdBars", "leader"}),
            arg("start", "integer", "First sequence frame"), arg("duration", "integer", "Duration in frames"),
            opt("track", "integer", "Video track index (default: 0 / V1)", 0),
            opt("color", "string", "Hex color for matte (e.g. #101820)", "#000000"),
            opt("name", "string", "Optional clip name", "")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QVariantMap item;
               if (call.string("kind") == "matte")
                   item.insert("color", call.string("color"));
               if (!call.string("name").isEmpty())
                   item.insert("name", call.string("name"));
               QList<int> ids;
               timeline->editWith(QObject::tr("New Item"), [&](TimelineState &st) {
                   ids = st.placeSynthetic(call.string("kind"), call.integer("start"), int(call.integer("track")), -1,
                                           std::max<qint64>(1, call.integer("duration")), item);
               });
               if (ids.isEmpty())
                   return failed(call, "couldn't place synthetic clip (check track index)");
               QJsonArray out;
               for (int id : ids)
                   if (const Clip *c = timeline->state().find(id))
                       out.append(clipJson(timeline, timeline->state(), *c, false));
               return QJsonObject{{"clips", out}};
           }});

    r.add({"track.list", "List tracks",
           "Lists all tracks with their properties (mute, solo, lock, hidden, syncLock, volume, pan) and active audio FX slot count.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &st = timeline->state();
               QJsonArray out;
               for (int i = 0; i < st.tracks.size(); ++i) {
                   QJsonObject o = trackJson(st, i);
                   o.insert("volume", st.tracks[i].volume);
                   o.insert("pan", st.tracks[i].pan);
                   o.insert("fxCount", int(st.tracks[i].effects.size()));
                   out.append(o);
               }
               return out;
           }});

    r.add({"track.add", "Add track(s)",
           "Adds one or more video or audio tracks to the active sequence.",
           {arg("video", "boolean", "True for video track, false for audio track"),
            opt("count", "integer", "Number of tracks to add", 1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int n = std::clamp(int(call.integer("count")), 1, 16);
               int added = 0;
               for (int i = 0; i < n; ++i)
                   if (timeline->addTrack(call.boolean("video")))
                       ++added;
               return QJsonObject{{"added", added}, {"tracks", int(timeline->state().tracks.size())}};
           }});

    r.add({"track.remove", "Remove a track",
           "Removes a track (and any clips on it) by track index.",
           {arg("track", "integer", "Track index")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removeTrack(int(call.integer("track"))))
                   return failed(call, "couldn't remove track");
               return true;
           }});

    r.add({"track.set", "Set track properties",
           "Updates track properties: name, muted, solo, locked, hidden, syncLock, volume (dB), pan (-100..100).",
           {arg("track", "integer", "Track index"),
            opt("name", "any", "Track name"), opt("muted", "any", "Muted boolean"), opt("solo", "any", "Solo boolean"),
            opt("locked", "any", "Locked boolean"), opt("hidden", "any", "Hidden boolean"),
            opt("syncLock", "any", "Sync lock boolean"), opt("volume", "any", "Track volume in dB"),
            opt("pan", "any", "Track pan (-100..100)")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int track = int(call.integer("track"));
               if (track < 0 || track >= timeline->state().tracks.size())
                   return failed(call, "no such track");
               int changed = 0;
               for (const QString &key : {"name", "muted", "solo", "locked", "hidden", "syncLock", "volume", "pan"}) {
                   if (call.args.contains(key) && !call.args.value(key).isNull() && !call.args.value(key).isUndefined())
                       if (timeline->setTrackFlag(track, key, call.args.value(key).toVariant()))
                           ++changed;
               }
               return QJsonObject{{"track", track}, {"changed", changed}};
           }});

    r.add({"track.fx.list", "List track audio effects",
           "Lists all active audio insert effects (slots 0..15) on an audio track or Mix bus (-1).",
           {arg("track", "integer", "Audio track index (or -1 for Mix bus)")},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               return QJsonArray::fromVariantList(timeline->trackEffects(int(call.integer("track"))));
           }});

    r.add({"track.fx.set", "Set a track audio effect slot",
           "Sets, configures, or clears (empty `type`) an audio insert effect in slots 0..15 on an audio track or Mix bus (-1).",
           {arg("track", "integer", "Audio track index (or -1 for Mix bus)"),
            arg("slot", "integer", "Effect slot (0..15)"),
            arg("type", "string", "Effect type (e.g. denoise, parametricEq, bass, deesser, singleBand, multiband, limiter, gain; empty clears)"),
            opt("enabled", "any", "Optional enabled boolean"),
            opt("preset", "string", "Optional factory preset name to apply", ""),
            opt("params", "object", "Optional {paramKey: number} map", QJsonObject()),
            opt("strings", "object", "Optional {stringKey: string} map", QJsonObject())},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int track = int(call.integer("track")), slot = int(call.integer("slot"));
               const QString type = call.string("type");
               if (slot < 0 || slot >= TimelineState::kMaxTrackEffects)
                   return failed(call, QStringLiteral("slot must be 0..%1").arg(TimelineState::kMaxTrackEffects - 1));
               timeline->setTrackEffect(track, slot, type);
               int actualSlot = slot;
               if (!type.isEmpty()) {
                   const Track *bus = timeline->state().bus(track);
                   if (bus && !bus->effects.isEmpty())
                       actualSlot = std::min(slot, int(bus->effects.size()) - 1);
                   if (call.args.value("enabled").isBool())
                       timeline->setTrackEffectEnabled(track, actualSlot, call.args.value("enabled").toBool());
                   const QString presetName = call.string("preset");
                   if (!presetName.isEmpty()) {
                       for (const QVariant &pv : audiopresets::forType(type)) {
                           const QVariantMap pm = pv.toMap();
                           if (pm.value("name").toString().compare(presetName, Qt::CaseInsensitive) == 0) {
                               timeline->setTrackEffectParams(track, actualSlot, pm.value("values").toMap(), presetName);
                               break;
                           }
                       }
                   }
                   const QJsonObject params = call.args.value("params").toObject();
                   if (!params.isEmpty())
                       timeline->setTrackEffectParams(track, actualSlot, params.toVariantMap());
                   const QJsonObject strings = call.args.value("strings").toObject();
                   for (auto it = strings.constBegin(); it != strings.constEnd(); ++it)
                       timeline->setTrackEffectString(track, actualSlot, it.key(), it.value().toString());
               }
               return QJsonObject{{"track", track}, {"slot", actualSlot}, {"type", type}};
           }});

    r.add({"track.fx.setParams", "Update track audio effect parameters",
           "Updates multiple numeric parameters, string settings, and enabled state on an existing track audio effect slot.",
           {arg("track", "integer", "Audio track index (or -1 for Mix bus)"),
            arg("slot", "integer", "Effect slot (0..15)"),
            opt("params", "object", "Map of {paramKey: number}", QJsonObject()),
            opt("strings", "object", "Map of {stringKey: string}", QJsonObject()),
            opt("enabled", "any", "Optional enabled boolean")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int track = int(call.integer("track")), slot = int(call.integer("slot"));
               if (call.args.value("enabled").isBool())
                   timeline->setTrackEffectEnabled(track, slot, call.args.value("enabled").toBool());
               const QJsonObject params = call.args.value("params").toObject();
               if (!params.isEmpty())
                   timeline->setTrackEffectParams(track, slot, params.toVariantMap());
               const QJsonObject strings = call.args.value("strings").toObject();
               for (auto it = strings.constBegin(); it != strings.constEnd(); ++it)
                   timeline->setTrackEffectString(track, slot, it.key(), it.value().toString());
               return QJsonObject{{"track", track}, {"slot", slot}};
           }});

    r.add({"track.fx.preset", "Apply factory preset to track FX",
           "Lists or applies a built-in Premiere-style audio preset (e.g. 'Vocal Enhancer', 'Light Noise Reduction') to a track FX slot.",
           {arg("track", "integer", "Audio track index (or -1 for Mix bus)"),
            arg("slot", "integer", "Effect slot (0..15)"),
            arg("preset", "string", "Factory preset name")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int track = int(call.integer("track")), slot = int(call.integer("slot"));
               const Track *bus = timeline->state().bus(track);
               if (!bus || slot < 0 || slot >= bus->effects.size())
                   return failed(call, "no effect in that track slot");
               const QString type = bus->effects[slot].type;
               const QString wanted = call.string("preset");
               for (const QVariant &pv : audiopresets::forType(type)) {
                   const QVariantMap pm = pv.toMap();
                   if (pm.value("name").toString().compare(wanted, Qt::CaseInsensitive) == 0) {
                       timeline->setTrackEffectParams(track, slot, pm.value("values").toMap(), pm.value("name").toString());
                       return QJsonObject{{"track", track}, {"slot", slot}, {"preset", pm.value("name").toString()}};
                   }
               }
               return failed(call, "no preset named \"" + wanted + "\" for " + type);
           }});

    r.add({"transition.list", "List transitions",
           "Lists every available video and audio transition type.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               return QJsonArray::fromVariantList(timeline->transitionCatalog());
           }});

    r.add({"transition.add", "Add a transition",
           "Adds a video or audio transition to the head or tail of a clip with an explicit duration in frames.",
           {arg("clip", "integer", "Clip id"), arg("edge", "string", "Which edge", {"head", "tail"}),
            opt("type", "string", "Transition type (default: Cross Dissolve / Constant Power)", ""),
            opt("duration", "integer", "Duration in frames", 24)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip"));
               const bool head = call.string("edge") == "head";
               const qint64 dur = std::max<qint64>(1, call.integer("duration"));
               const QString type = call.string("type");
               bool ok = false;
               timeline->editWith(QObject::tr("Add Transition"), [&](TimelineState &st) {
                   ok = st.setTransition(id, head, dur, type);
               });
               if (!ok)
                   return failed(call, "couldn't add transition");
               return QJsonObject{{"clip", id}, {"edge", call.string("edge")}, {"duration", double(dur)}};
           }});

    r.add({"transition.remove", "Remove a transition",
           "Removes the transition on the head or tail of a clip.",
           {arg("clip", "integer", "Clip id"), arg("edge", "string", "Which edge", {"head", "tail"})},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = int(call.integer("clip"));
               const bool head = call.string("edge") == "head";
               bool ok = false;
               timeline->editWith(QObject::tr("Remove Transition"), [&](TimelineState &st) {
                   ok = st.setTransition(id, head, 0, QString());
               });
               if (!ok)
                   return failed(call, "no transition on that edge");
               return true;
           }});

    r.add({"audio.matchLoudness", "Auto-match clip loudness",
           "Measures each audio clip and adjusts its volume so it plays at `targetLufs` (e.g. -16 for Dialogue, -23 for Broadcast).",
           {list("clips", "integer", "Audio clip ids"), opt("targetLufs", "number", "Target loudness in LUFS", -16.0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int n = timeline->matchLoudness(call.ids("clips"), call.number("targetLufs"));
               return QJsonObject{{"matched", n}, {"targetLufs", call.number("targetLufs")}};
           }});

    r.add({"audio.essentialSound", "Configure Essential Sound",
           "Tags audio clip(s) with an Essential Sound role (dialogue, music, sfx, ambience, or clear), optionally applying a preset and loudness auto-match.",
           {list("clips", "integer", "Audio clip ids"),
            arg("role", "string", "Essential Sound audio type", {"dialogue", "music", "sfx", "ambience", "clear"}),
            opt("preset", "string", "Optional preset path to apply", ""),
            opt("autoMatchLufs", "number", "Optional target LUFS (0 to skip)", 0.0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QVariantList ids = call.ids("clips");
               const QString role = call.string("role") == "clear" ? QString() : call.string("role");
               timeline->setClipValue(ids, QStringLiteral("soundType"), role);
               if (!call.string("preset").isEmpty() && call.context.presets)
                   call.context.presets->applyPreset(call.string("preset"), ids);
               int matched = 0;
               if (call.number("autoMatchLufs") < 0)
                   matched = timeline->matchLoudness(ids, call.number("autoMatchLufs"));
               return QJsonObject{{"clips", ids.size()}, {"role", role}, {"matched", matched}};
           }});

    r.add({"playhead.get", "Read playhead position",
           "Returns the current playhead frame and timecode in the open window.",
           {}, Reads | NeedsWindow, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline || !call.context.player)
                   return failed(call, "only in the running app");
               const qint64 frame = call.context.player->property("position").toLongLong();
               return QJsonObject{{"frame", double(frame)}, {"timecode", timeline->state().timecode(frame)}};
           }});

    r.add({"playhead.set", "Seek playhead",
           "Seeks the Program Monitor playhead to an exact sequence frame, optionally centering the timeline on it.",
           {arg("frame", "integer", "Sequence frame"), opt("focus", "boolean", "Center timeline on the playhead", false)},
           Reads | NeedsWindow, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline || !call.context.player)
                   return failed(call, "only in the running app");
               const qint64 frame = std::max<qint64>(0, call.integer("frame"));
               QMetaObject::invokeMethod(call.context.player, "seek", Q_ARG(qint64, frame));
               if (call.boolean("focus") && call.context.revealPlayhead)
                   call.context.revealPlayhead();
               return QJsonObject{{"frame", double(frame)}, {"timecode", timeline->state().timecode(frame)}};
           }});

    r.add({"selection.get", "Read selected clips",
           "Returns the currently selected clip ids.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               return QJsonArray::fromVariantList(timeline->selection());
           }});

    r.add({"selection.set", "Set selected clips",
           "Selects the given clip ids (empty list clears selection).",
           {list("clips", "integer", "Clip ids to select")},
           Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               timeline->clearSelection();
               for (const QVariant &v : call.ids("clips"))
                   timeline->select(v.toInt(), true);
               return QJsonArray::fromVariantList(timeline->selection());
           }});

    r.add({"marker.list", "List markers",
           "Lists all sequence markers.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QJsonArray out;
               for (const Marker &m : timeline->state().markers)
                   out.append(QJsonObject{{"frame", double(m.frame)}, {"duration", double(m.duration)},
                                          {"name", m.name}, {"comment", m.comment}, {"color", m.color}, {"type", m.type}});
               return out;
           }});

    r.add({"marker.remove", "Remove a marker",
           "Removes the sequence marker at `frame`.",
           {arg("frame", "integer", "Marker sequence frame")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removeMarker(call.integer("frame")))
                   return failed(call, "no marker at that frame");
               return true;
           }});

    r.add({"caption.list", "List captions",
           "Lists all captions on the active sequence.",
           {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               QJsonArray out;
               for (const Caption &c : timeline->state().captions)
                   out.append(QJsonObject{{"id", c.id}, {"start", double(c.start)}, {"duration", double(c.duration)},
                                          {"text", c.text}, {"track", c.track}});
               return out;
           }});

    r.add({"caption.set", "Edit a caption",
           "Updates a caption's start frame, duration, and text.",
           {arg("id", "integer", "Caption id"), arg("start", "integer", "Start frame"),
            arg("duration", "integer", "Duration in frames"), arg("text", "string", "Caption text")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->setCaption(int(call.integer("id")), call.integer("start"), call.integer("duration"), call.string("text")))
                   return failed(call, "no such caption");
               return true;
           }});

    r.add({"caption.remove", "Remove a caption",
           "Deletes a caption by id.",
           {arg("id", "integer", "Caption id")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removeCaption(int(call.integer("id"))))
                   return failed(call, "no such caption");
               return true;
           }});

    r.add({"caption.upgradeToGraphic", "Upgrade captions to title graphics",
           "Converts caption id(s) into editable Title graphic clips on video tracks.",
           {list("captions", "integer", "Caption ids")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QVariantList made = timeline->upgradeCaptionsToGraphics(call.ids("captions"));
               return QJsonObject{{"clips", QJsonArray::fromVariantList(made)}};
           }});

    r.add({"preset.save", "Save an effect preset",
           "Saves a clip's effects or an audio track's effect chain as a reusable preset.",
           {arg("name", "string", "Preset name"),
            opt("clip", "integer", "Clip id to save from (-1 if saving from `track`)", -1),
            opt("track", "integer", "Audio track index to save from (-2 if saving from `clip`; -1 for Mix bus)", -2),
            list("effects", "integer", "Optional clip effect indexes (default: all non-intrinsic)", false),
            opt("type", "string", "Keyframe anchor type for clip presets", "scale", {"scale", "in", "out"}),
            opt("description", "string", "Optional description", "")},
           Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.presets, "the preset library"))
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               const QString name = call.string("name").trimmed();
               if (name.isEmpty())
                   return failed(call, "preset name can't be empty");
               if (call.integer("track") >= -1) {
                   if (!call.context.presets->saveTrackPreset(name, int(call.integer("track")), call.string("description")))
                       return failed(call, "couldn't save track preset (track has no effects?)");
                   return QJsonObject{{"saved", name}, {"track", int(call.integer("track"))}};
               }
               const int cid = int(call.integer("clip"));
               Timeline *timeline = tl(call);
               if (!timeline || cid <= 0)
                   return failed(call, "pass either `clip` or `track`");
               const Clip *c = timeline->state().find(cid);
               if (!c)
                   return failed(call, "no such clip");
               QVariantList idxs = call.ids("effects");
               if (idxs.isEmpty())
                   for (int i = 0; i < c->effects.size(); ++i) {
                       const EffectDef *d = effects::find(c->effects[i].type);
                       if (!d || !d->intrinsic)
                           idxs.append(i);
                   }
               if (!call.context.presets->savePreset(name, cid, idxs, call.string("type"), call.string("description")))
                   return failed(call, "couldn't save clip preset");
               return QJsonObject{{"saved", name}, {"clip", cid}};
           }});

    r.add({"edit.batch", "Run an atomic batch of edits",
           "Executes a list of commands [{command, args}] inside ONE atomic timeline batch and ONE undo step, eliminating UI lag during bulk AI/CLI edits (hundreds of clips, titles, keyframes, or effects in milliseconds).",
           {list("steps", "object", "Array of {command: string, args: object}"),
            opt("label", "string", "Undo step label", "Batch Edit"),
            opt("stopOnError", "boolean", "Abort remaining steps on first failure", true)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QJsonArray steps = call.array("steps");
               if (steps.isEmpty())
                   return QJsonObject{{"count", 0}, {"results", QJsonArray()}};
               const bool stopOnError = call.boolean("stopOnError");
               const QString label = call.string("label").isEmpty() ? QStringLiteral("Batch Edit") : call.string("label");
               QJsonArray results;
               int succeeded = 0;
               timeline->beginBatch(label);
               struct Guard {
                   Timeline *t;
                   ~Guard() { t->endBatch(); }
               } guard{timeline};
               for (int i = 0; i < steps.size(); ++i) {
                   const QJsonObject stepObj = steps.at(i).toObject();
                   const QString cmdId = stepObj.value("command").toString(stepObj.value("id").toString());
                   if (cmdId.isEmpty() || cmdId == "edit.batch" || cmdId == "edit_batch") {
                       const QString err = cmdId.isEmpty() ? QStringLiteral("step %1 missing `command`").arg(i)
                                                           : QStringLiteral("edit_batch cannot nest itself");
                       if (stopOnError)
                           return failed(call, err);
                       results.append(QJsonObject{{"index", i}, {"ok", false}, {"error", err}});
                       continue;
                   }
                   Options inner;
                   inner.synchronous = true;
                   inner.skipDiff = true;
                   const Outcome o = Registry::instance().call(call.context, cmdId, stepObj.value("args").toObject(), inner, call.progress);
                   if (!o.ok) {
                       if (stopOnError)
                           return failed(call, QStringLiteral("step %1 (%2): %3").arg(i).arg(cmdId, o.error));
                       results.append(QJsonObject{{"index", i}, {"command", cmdId}, {"ok", false}, {"error", o.error}});
                   } else {
                       ++succeeded;
                       results.append(QJsonObject{{"index", i}, {"command", cmdId}, {"ok", true}, {"result", o.value}});
                   }
               }
               return QJsonObject{{"count", steps.size()}, {"succeeded", succeeded}, {"results", results}};
           }});

    r.add({"puppet.addPin", "Add a Puppet pin",
           "Puts a pin on a Puppet effect where it should hold the picture (frame pixels), keyed at `frame`. Move it later "
           "with effect_setParam on pin<N>X / pin<N>Y at another frame (each move keys there). Returns the pin's number N.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Index of the Puppet effect"), arg("x", "number", "X, frame pixels"),
            arg("y", "number", "Y, frame pixels"), opt("frame", "integer", "Sequence frame", -1)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const Clip *c = timeline->state().find(int(call.integer("clip")));
               if (!c)
                   return failed(call, "no such clip");
               const qint64 frame = call.integer("frame") >= 0 ? call.integer("frame") : c->start;
               const int slot = timeline->addPuppetPin(c->id, int(call.integer("effect")), call.number("x"), call.number("y"), frame);
               if (!slot)
                   return failed(call, "no pin added (not a Puppet effect, or all 32 pins in use)");
               return QJsonObject{{"pin", slot}, {"xParam", puppet::pinKey(slot, "X")}, {"yParam", puppet::pinKey(slot, "Y")}};
           }});

    r.add({"puppet.removePin", "Remove a Puppet pin", "Takes pin N off a Puppet effect, with its keyframes.",
           {arg("clip", "integer", "Clip id"), arg("effect", "integer", "Index of the Puppet effect"), arg("pin", "integer", "Pin number")},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (!timeline->removePuppetPin(int(call.integer("clip")), int(call.integer("effect")), int(call.integer("pin"))))
                   return failed(call, "no such pin");
               return true;
           }});

    r.add({"preset.apply", "Apply a preset", "Applies an effect preset (a path from preset_list) to clips.",
           {arg("preset", "string", "Preset path"), list("clips", "integer", "Clip ids")}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.presets, "the preset library"))
                   return {};
               if (!call.context.presets->applyPreset(call.string("preset"), call.ids("clips")))
                   return failed(call, "couldn't apply it");
               return true;
           }});

    r.add({"caption.add", "Add a caption", "Adds a caption on the active caption track.",
           {arg("start", "integer", "First frame"), arg("duration", "integer", "Frames"), arg("text", "string", "Text")}, Edits,
           [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int id = timeline->addCaption(call.integer("start"), call.integer("duration"), call.string("text"));
               if (id <= 0)
                   return failed(call, "couldn't add the caption");
               return QJsonObject{{"id", id}};
           }});

    r.add({"marker.add", "Add a marker", "Adds a sequence marker at a frame, with a name and comment.",
           {arg("frame", "integer", "Sequence frame"), opt("name", "string", "Name", ""), opt("comment", "string", "Comment", ""),
            opt("duration", "integer", "Frames", 0), opt("color", "integer", "0 green, 1 red, 2 purple, 3 orange, 4 yellow, 5 white, 6 blue, 7 cyan", 0)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const qint64 frame = call.integer("frame");
               // An existing marker there keeps its name and comment: it
               // was overwritten with the call's (empty) defaults.
               if (timeline->markerIndexAt(frame) >= 0)
                   return failed(call, QStringLiteral("there's a marker at frame %1 already").arg(frame));
               timeline->addMarker(frame);
               timeline->editMarker(frame, frame, call.integer("duration"), call.string("name"), call.string("comment"), int(call.integer("color")));
               return QJsonObject{{"frame", double(frame)}};
           }});

    r.add({"inout.set", "Set In and Out", "Sets the sequence In and Out points (frames); -1 clears one.",
           {opt("in", "integer", "In frame", -1), opt("out", "integer", "Out frame", -1)}, Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.integer("in") < 0 && call.integer("out") < 0)
                   timeline->clearInOut();
               if (call.integer("in") >= 0)
                   timeline->setInPoint(call.integer("in"));
               if (call.integer("out") >= 0)
                   timeline->setOutPoint(call.integer("out"));
               return QJsonObject{{"in", double(timeline->state().inPoint)}, {"out", double(timeline->state().outPoint)}};
           }});

    // Undo and redo move along the stack rather than add to it, so they
    // run outside a request's undo step (flagged Reads) and check
    // read-only mode themselves.
    r.add({"edit.undo", "Undo", "Undoes the last step (an agent request is one step).", {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!timeline->undoStack()->canUndo())
                   return failed(call, "nothing to undo");
               const QString text = timeline->undoStack()->undoText();
               timeline->undo();
               return QJsonObject{{"undid", text}};
           }});

    r.add({"edit.redo", "Redo", "Redoes the last undone step.", {}, Reads, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!timeline->undoStack()->canRedo())
                   return failed(call, "nothing to redo");
               const QString text = timeline->undoStack()->redoText();
               timeline->redo();
               return QJsonObject{{"redid", text}};
           }});

    // ---- Transcript-addressed edits ---------------------------------------------

    r.add({"transcript.cut", "Cut words",
           "Ripple-deletes the words from index `from` to `to` (inclusive, from transcript_get) out of every sync-locked track.",
           {arg("from", "integer", "First word index"), arg("to", "integer", "Last word index")}, Edits, [](Call &call) -> QJsonValue {
               const QVariantList words = transcriptWords(call);
               if (words.isEmpty())
                   return failed(call, "the sequence has no transcript");
               if (call.integer("from") < 0 || call.integer("from") >= words.size() || call.integer("to") < call.integer("from"))
                   return failed(call, QStringLiteral("word indexes run 0 to %1").arg(words.size() - 1));
               const QVariantMap range = transcript::span(words, int(call.integer("from")), int(call.integer("to")));
               if (rippleDelete(call, {range}, QObject::tr("Cut Words")) == 0)
                   return failed(call, "nothing was cut");
               return QJsonObject::fromVariantMap(range);
           }});

    r.add({"transcript.removeFillers", "Remove filler words", "Ripple-deletes every filler word hit transcript_fillers finds.",
           {list("extra", "string", "More filler phrases", false)}, Edits, [](Call &call) -> QJsonValue {
               QStringList extra;
               for (const QJsonValue v : call.array("extra"))
                   extra.append(v.toString());
               const QVariantList hits = transcript::fillers(transcriptWords(call), extra);
               const int n = rippleDelete(call, hits, QObject::tr("Delete Filler Words"));
               return QJsonObject{{"removed", n}};
           }});

    r.add({"transcript.removeTakes", "Remove repeated takes", "Ripple-deletes the earlier takes transcript_takes finds, keeping the last.",
           {opt("threshold", "number", "How alike (0..1)", 0.6)}, Edits, [](Call &call) -> QJsonValue {
               const double fps = call.context.timeline ? call.context.timeline->state().fps() : 30;
               const QVariantList takes = transcript::repeatedTakes(transcriptWords(call), call.number("threshold"), 2, std::llround(fps * 0.6));
               return QJsonObject{{"removed", rippleDelete(call, takes, QObject::tr("Remove Repeated Takes"))}};
           }});

    r.add({"audio.removeSilences", "Remove silences",
           "Ripple-deletes the silent stretches of the mix (threshold dBFS, shortest silence, padding kept either side).",
           {opt("threshold", "number", "dBFS", -45.0), opt("minSeconds", "number", "Shortest silence", 0.5),
            opt("padSeconds", "number", "Kept either side", 0.1)},
           Edits | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const double fps = std::max(1.0, timeline->state().fps());
               const SequenceSet scene = timeline->scene();
               const qint64 to = timeline->state().duration();
               auto levels = std::make_shared<silence::Levels>();
               // The window takes edits while the mix is measured: ranges from
               // a sequence that changed meanwhile would cut the wrong frames.
               const int sequence = timeline->activeSequence();
               const int stepAtStart = timeline->undoStack()->index();
               const QUndoCommand *lastAtStart = stepAtStart > 0 ? timeline->undoStack()->command(stepAtStart - 1) : nullptr;
               return inThread(call, [scene, to, levels](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   *levels = silence::measure(scene, 0, to, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   });
                   return !cancel.load();
               }, "Measuring audio", [=](Call &call, bool measured) -> QJsonValue {
               // Cancelled part way: the levels so far would delete a partial
               // set and clip the word at the cut-off. No edit.
               if (!measured)
                   return failed(call, "cancelled");
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const int stepNow = timeline->undoStack()->index();
               if (timeline->activeSequence() != sequence || stepNow != stepAtStart
                   || (stepNow > 0 ? timeline->undoStack()->command(stepNow - 1) : nullptr) != lastAtStart)
                   return failed(call, "the sequence changed while its audio was measured: run it again");
               QVariantList ranges;
               for (const silence::Range &range : silence::silentRanges(levels->rmsDb, 0, call.number("threshold"),
                                                                        std::llround(call.number("minSeconds") * fps),
                                                                        std::llround(call.number("padSeconds") * fps)))
                   ranges.append(QVariantMap{{"start", range.start}, {"end", range.end}});
               // Ripple deletes need sync-locked tracks, not the transcriber.
               QVector<QPair<qint64, qint64>> spans;
               for (const QVariant &v : ranges)
                   spans.append({v.toMap().value("start").toLongLong(), v.toMap().value("end").toLongLong()});
               int n = 0;
               timeline->editWith(QObject::tr("Remove Silences"), [&](TimelineState &state) {
                   for (auto it = spans.crbegin(); it != spans.crend(); ++it)
                       if (state.lift(it->first, it->second, true))
                           ++n;
               });
               return QJsonObject{{"removed", n}, {"ranges", rangesJson(ranges, fps)}};
               });
           }});

    r.add({"transcript.fixWord", "Fix a word",
           "Corrects one transcript word (by index) in place; its timing stays, and captions showing it change too.",
           {arg("index", "integer", "Word index"), arg("text", "string", "Correct spelling")}, Edits, [](Call &call) -> QJsonValue {
               auto *tools = qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data());
               if (!need(call, tools, "transcript tools"))
                   return {};
               if (call.dryRun)
                   return QJsonObject{{"wouldFix", int(call.integer("index"))}};
               if (!tools->fixWord(int(call.integer("index")), call.string("text")))
                   return failed(call, "no such word");
               return true;
           }});

    r.add({"transcript.renameSpeaker", "Rename a speaker", "Names a speaker (\"1\" to \"Ana\") everywhere the transcript shows it.",
           {arg("speaker", "string", "Speaker number"), arg("name", "string", "Name (empty to reset)")}, Edits, [](Call &call) -> QJsonValue {
               auto *tools = qobject_cast<TranscriptTools *>(call.context.objects.value("transcriptTools").data());
               if (!need(call, tools, "transcript tools"))
                   return {};
               if (!call.dryRun)
                   tools->renameSpeaker(call.string("speaker"), call.string("name"));
               return QJsonObject{{"speaker", call.string("speaker")}, {"name", call.string("name")}};
           }});

    r.add({"transcript.vocabulary", "Set the vocabulary",
           "Words whisper should spell my way (names, product terms), sent as its prompt on the next transcription.",
           {arg("words", "string", "Comma or space separated terms")}, Edits, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.project, "the project"))
                   return {};
               if (!call.dryRun)
                   call.context.project->setSettings({{"transcriptVocabulary", call.string("words").trimmed()}});
               return true;
           }});

    // ---- Animated captions ---------------------------------------------------------

    r.add({"captions.animate", "Animated captions",
           "Makes captions from the transcript's word times with a style preset that lights the current word (pop, bounce, "
           "typewriter, box, karaoke), cut by line rules, replacing the active caption track's captions.",
           {opt("preset", "string", "Look", "pop", captionanim::presetNames()), opt("maxWordsPerLine", "integer", "Words a line", 4),
            opt("maxCharsPerLine", "integer", "Characters a line", 28), opt("lines", "integer", "Lines a caption", 1),
            opt("breakAtPunctuation", "boolean", "End lines at commas and captions at full stops", true),
            opt("pauseSeconds", "number", "A pause this long starts a new caption", 0.5),
            list("keywords", "string", "Words to emphasize; \"word=emoji\" adds an emoji", false),
            opt("autoEmphasis", "boolean", "Also emphasize each caption's longest word", false)},
           Edits, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QVariantList words = transcriptWords(call);
               if (words.isEmpty())
                   return failed(call, "the sequence has no transcript with words");
               captionanim::Rules rules;
               rules.maxWordsPerLine = int(std::max<qint64>(1, call.integer("maxWordsPerLine")));
               rules.maxCharsPerLine = int(std::max<qint64>(4, call.integer("maxCharsPerLine")));
               rules.linesPerCaption = int(std::clamp<qint64>(call.integer("lines"), 1, 3));
               rules.breakAtPunctuation = call.boolean("breakAtPunctuation");
               rules.pauseSeconds = call.number("pauseSeconds");
               CaptionStyle style = captionanim::preset(call.string("preset"));
               for (const QJsonValue v : call.array("keywords"))
                   style.keywords.append(v.toString());
               style.autoEmphasis = call.boolean("autoEmphasis");
               const QVector<Caption> made = captionanim::build(words, rules, timeline->state().fps());
               int count = 0;
               timeline->editWith(QObject::tr("Animated Captions"), [&](TimelineState &state) {
                   count = captionanim::install(state, made, style, QObject::tr("Animated %1").arg(call.string("preset")));
               });
               return QJsonObject{{"captions", count}, {"preset", call.string("preset")}};
           }});

    r.add({"captions.dodgeFaces", "Move captions off faces",
           "Looks for faces under each caption (at its middle frame) and moves the caption to the top or middle when it "
           "would cover one, inside the 9x16 safe zone on vertical video.",
           {}, Edits | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const TimelineState &state = timeline->state();
               const QSize frameSize(state.width, state.height);
               QHash<int, QString> places;
               int moved = 0, i = 0;
               // Faces from the picture without its captions: the bare
               // sequence and the compositor made once, not per caption.
               TimelineState bare = state;
               bare.showCaptions = false;
               SequenceSet scene = timeline->scene();
               scene.sequences[scene.root] = bare;
               Compositor compositor;
               const double scale = std::min(1.0, 480.0 / std::max(1, state.width));
               // A copy: progress() pumps events, and an edit meanwhile would
               // reallocate the live list under the loop.
               const QVector<Caption> captions = state.captions;
               const int activeTrack = state.activeCaptionTrack;
               for (const Caption &c : captions) {
                   if (c.track != activeTrack)
                       continue;
                   const QImage picture = Compositor::flatten(compositor.layers(scene, c.start + c.duration / 2, scale),
                                                              (QSizeF(frameSize) * scale).toSize());
                   const QString place = captionanim::dodge(c, state.captionStyleFor(c), frameSize, facefind::faces(picture));
                   places.insert(c.id, place);
                   if (!place.isEmpty())
                       ++moved;
                   if (!call.progress(double(++i) / std::max<qsizetype>(1, captions.size()), "Finding faces"))
                       break;
               }
               timeline->editWith(QObject::tr("Move Captions off Faces"), [&](TimelineState &next) {
                   for (Caption &c : next.captions)
                       if (places.contains(c.id))
                           c.place = places.value(c.id);
               });
               return QJsonObject{{"moved", moved}, {"checked", int(places.size())}};
           }});

    r.add({"export.run", "Export",
           "Renders and encodes the sequence (or its In to Out, or a range) to a file with an export preset, reporting progress. "
           "Overwriting an existing file is destructive.",
           {arg("output", "string", "Output file"), opt("preset", "string", "Preset id from export_presets"),
            opt("inOut", "boolean", "Only In to Out", false), opt("start", "integer", "First frame", -1), opt("end", "integer", "End frame", -1),
            opt("overwrite", "boolean", "Replace an existing file", false)},
           Reads | LongRunning, [](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               const QString output = QFileInfo(call.string("output")).absoluteFilePath();
               if (QFileInfo::exists(output) && !call.boolean("overwrite"))
                   return failed(call, output + " exists: pass \"overwrite\": true to replace it");
               const auto exportTo = [output](Call &call) -> QJsonValue {
               Timeline *timeline = tl(call);
               if (!timeline)
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode: export writes a file");
               QString preset = call.string("preset");
               // A sequence set up from a format template exports with its preset.
               QVariantMap overrides = formats::exportDefaults(timeline->state(), &preset);
               if (preset.isEmpty()) {
                   const auto presets = Exporter::availablePresets();
                   if (presets.isEmpty())
                       return failed(call, "ffmpeg has none of the supported encoders");
                   preset = presets.first().id;
               }
               if (call.integer("start") >= 0 && call.integer("end") > call.integer("start")) {
                   overrides["rangeIn"] = call.integer("start");
                   overrides["rangeOut"] = call.integer("end");
               }
               qint64 from = 0, to = 0;
               Exporter::range(timeline->state(), call.boolean("inOut"), overrides, &from, &to);
               const SequenceSet scene = timeline->scene();
               struct Result {
                   QString error, renderer;
               };
               auto result = std::make_shared<Result>();
               return inThread(call, [=](std::atomic<double> &progress, std::atomic<bool> &cancel) {
                   return Exporter::run(scene, from, to, output, preset, [&](double p) {
                       progress = p;
                       return !cancel.load();
                   }, &result->error, true, {}, &result->renderer, Exporter::Settings::fromMap(overrides));
               }, "Exporting", [=](Call &call, bool ok) -> QJsonValue {
                   if (!ok)
                       return failed(call, result->error.isEmpty() ? QStringLiteral("the export stopped") : result->error);
                   return QJsonObject{{"output", output}, {"preset", preset}, {"frames", double(to - from)}, {"renderer", result->renderer}};
               });
               };
               // Asked in the app before replacing a file; the export goes on
               // when I answer.
               if (QFileInfo::exists(output) && (call.context.ask || call.context.confirm))
                   return askFirst(call, "An agent wants to overwrite " + output + ".", [exportTo](Call &call, bool yes) -> QJsonValue {
                       if (!yes)
                           return failed(call, "declined in the app");
                       return exportTo(call);
                   });
               return exportTo(call);
           }});
}

void registerApp(Registry &r)
{
    r.add({"project.save", "Save the project", "Saves the project (to a new path, if given). Headless sessions save after each edit anyway.",
           {opt("path", "string", "Save as this file")}, Reads, [](Call &call) -> QJsonValue {
               if (!need(call, call.context.project, "the project"))
                   return {};
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (!call.context.project->save(call.string("path")))
                   return failed(call, "couldn't save");
               return QJsonObject{{"path", call.context.project->path()}};
           }});

    r.add({"commands.list", "List every command",
           "Every command this session can run, with its JSON Schema: the tools listed here plus the app's own methods "
           "(timeline.*, mediaPool.*...) and, in the running app, its menu commands. Filter by prefix or text.",
           {opt("filter", "string", "Only ids containing this"), opt("schemas", "boolean", "Include argument schemas", false)}, Reads,
           [](Call &call) -> QJsonValue {
               QJsonArray out;
               const QString filter = call.string("filter").toLower();
               for (const Command &c : Registry::instance().commandsFor(call.context)) {
                   if (!filter.isEmpty() && !c.id.toLower().contains(filter) && !c.description.toLower().contains(filter))
                       continue;
                   QJsonObject o{{"id", c.id}, {"name", Registry::toolName(c.id)}, {"title", c.title},
                                 {"edits", bool(c.flags & (Edits | Destructive))}};
                   if (call.boolean("schemas")) {
                       o.insert("description", c.description);
                       o.insert("inputSchema", Registry::inputSchema(c));
                   }
                   out.append(o);
               }
               if (call.context.uiCommands)
                   for (const QJsonValue v : call.context.uiCommands()) {
                       const QJsonObject ui = v.toObject();
                       if (filter.isEmpty() || ui.value("id").toString().toLower().contains(filter)
                           || ui.value("label").toString().toLower().contains(filter))
                           out.append(QJsonObject{{"id", "ui:" + ui.value("id").toString()}, {"title", ui.value("label").toString()},
                                                  {"category", ui.value("category").toString()}, {"runWith", "ui_run"}});
                   }
               return out;
           }});

    r.add({"command.run", "Run any command",
           "Runs any command commands_list shows by id, with its arguments: the app's own methods (\"timeline.splitClip\") "
           "and everything else in the registry.",
           {arg("id", "string", "Command id"), opt("args", "object", "Arguments", QJsonObject())}, Edits, [](Call &call) -> QJsonValue {
               if (call.string("id") == "command.run" || call.string("id") == "command_run")
                   return failed(call, "command_run can't run itself");
               // Inside this request's undo step, undo and redo can't move
               // the stack (QUndoStack refuses mid-macro): say so, not "undid".
               static const QStringList stepping{"edit.undo", "edit_undo", "edit.redo", "edit_redo"};
               if (stepping.contains(call.string("id")))
                   return failed(call, "call " + QString(call.string("id")).replace('.', '_') + " directly, not through command_run");
               // Already inside this request's undo step: no second one. An
               // inner command that waits finishes this one when it's done.
               auto o = std::make_shared<Outcome>();
               Context *context = &call.context;
               const QString id = call.string("id");
               const QJsonObject args = call.args.value("args").toObject();
               const auto progress = call.progress;
               return call.await(
                   [=](const Wake &wake) {
                       Registry::instance().callAsync(*context, id, args, {}, progress, [o, wake](const Outcome &out) {
                           *o = out;
                           wake();
                       });
                   },
                   [=] { *o = Registry::instance().call(*context, id, args, {}, progress); },
                   [o](Call &call) -> QJsonValue {
                       if (!o->ok)
                           return failed(call, o->error);
                       for (const QJsonValue v : o->content)
                           call.content.append(v);
                       return o->value;
                   });
           }});

    r.add({"ui.run", "Run a menu command",
           "Runs one of the app window's own commands by id (\"edit.selectAll\", \"clip.toggleLink\"...; commands_list with "
           "a filter shows them). Only when attached to the running app.",
           // Not wrapped in an Agent step: a menu command is one step of its
           // own, and Undo and Redo can't run inside an open step.
           {arg("id", "string", "Command id without the ui: prefix")}, Reads | NeedsWindow, [](Call &call) -> QJsonValue {
               if (!call.context.runUiCommand)
                   return failed(call, "only in the running app");
               if (call.context.readOnly)
                   return failed(call, "read-only mode");
               if (call.dryRun)
                   return QJsonObject{{"wouldRun", call.string("id")}};
               if (!call.context.runUiCommand(call.string("id")))
                   return failed(call, "no such command, or it is disabled now");
               return true;
           }});

    r.add({"job.start", "Start a background job",
           "Starts long analysis in the background and returns a job id to poll with job_status: transcribe (scope: sequence, "
           "selection, inout or bin), silences, export; renders (inOut: makes the Warp Stabilizer, Pixel Motion Blur, Optical "
           "Flow and Morph Cut renders the sequence plays from, which export also makes first); matte (clip, mode subject|plate|key, frame, points [{x, y, include}] in "
           "frame fractions: Remove Background, analyzed through the clip), autozoom (clip, from clicks|motion, scale) and "
           "track (clip, target, frame, x, y in sequence pixels; or face: true for the auto face blur).",
           {arg("kind", "string", "What to run", jobs::kinds()), opt("args", "object", "Arguments for it", QJsonObject())}, Reads,
           [](Call &call) -> QJsonValue {
               const auto startJob = [](Call &call, bool asked) -> QJsonValue {
                   QString error;
                   // Already asked (and allowed): the job doesn't ask again.
                   Context context = call.context;
                   if (asked) {
                       context.confirm = nullptr;
                       context.ask = nullptr;
                   }
                   const int id = jobs::start(asked ? context : call.context, call.string("kind"), call.args.value("args").toObject(), &error);
                   if (id <= 0)
                       return failed(call, error);
                   return jobs::status(id);
               };
               // An export over an existing file is asked in the app first,
               // without waiting (the job itself would ask synchronously).
               const QJsonObject jobArgs = call.args.value("args").toObject();
               const QString output = QFileInfo(jobArgs.value("output").toString()).absoluteFilePath();
               if (call.string("kind") == "export" && call.context.ask && !jobArgs.value("output").toString().isEmpty()
                   && jobArgs.value("overwrite").toBool() && QFileInfo::exists(output))
                   return askFirst(call, "An agent wants to overwrite " + output + ".", [startJob](Call &call, bool yes) -> QJsonValue {
                       if (!yes)
                           return failed(call, "declined in the app");
                       return startJob(call, true);
                   });
               return startJob(call, false);
           }});

    r.add({"job.status", "Job status", "A job's state (running, done, failed, cancelled), progress 0..1 and, when done, its result.",
           {opt("id", "integer", "Job id (default: all jobs)", 0)}, Reads, [](Call &call) -> QJsonValue {
               if (call.integer("id") > 0) {
                   const QJsonObject o = jobs::status(int(call.integer("id")));
                   if (o.isEmpty())
                       return failed(call, "no such job");
                   return o;
               }
               return jobs::all();
           }});

    r.add({"job.wait", "Wait for a job", "Waits (up to timeoutSeconds) for a job to finish, reporting its progress, and returns its status.",
           {arg("id", "integer", "Job id"), opt("timeoutSeconds", "number", "Longest wait", 600.0)}, Reads | LongRunning,
           [](Call &call) -> QJsonValue {
               auto o = std::make_shared<QJsonObject>();
               const int id = int(call.integer("id"));
               const double timeout = call.number("timeoutSeconds");
               const auto progress = call.progress;
               return call.await(
                   [=](const Wake &wake) {
                       jobs::waitAsync(id, timeout, progress, [o, wake](const QJsonObject &status) {
                           *o = status;
                           wake();
                       });
                   },
                   [=] { *o = jobs::wait(id, timeout, progress); },
                   [o](Call &call) -> QJsonValue {
                       if (o->isEmpty())
                           return failed(call, "no such job");
                       return *o;
                   });
           }});

    r.add({"job.cancel", "Cancel a job", "Stops a running job.", {arg("id", "integer", "Job id")}, Reads, [](Call &call) -> QJsonValue {
               if (!jobs::cancel(int(call.integer("id"))))
                   return failed(call, "no such running job");
               return true;
           }});
}

} // namespace

void registerBuiltIns(Registry &registry)
{
    registerReads(registry);
    registerEdits(registry);
    registerApp(registry);
}

} // namespace agent
