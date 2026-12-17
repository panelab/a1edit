#include "bgremove.h"

#include "aimodels.h"
#include "aiseg.h"
#include "compositor.h"
#include "mediainfo.h"
#include "parenting.h"
#include "parallel.h"
#include "timeline.h"
#include "timelinestate.h"
#include "videodecoder.h"
#include "behaviors.h"

#include <QScopeGuard>
#include <QSemaphore>
#include <QCache>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QSaveFile>
#include <QThreadPool>
#include <QPointer>
#include <QSet>
#include <QThread>

#include <atomic>
#include <limits>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <cstring>

static QString tr(const char *text) { return QCoreApplication::translate("Effects", text); }

namespace bgremove {

namespace {

// The pictures kept beside each cut are this big (longer side): twice the
// cut's size, so the guided filter has detail to pull the edge onto.
constexpr int kGuideSize = matte::kWorkSize * 2;
constexpr int kMatteCut = 31, kMatteUnder = 32; // layerfx.frag kinds

enum Background { Transparent = 0, SolidColor, Gradient, Picture, VideoTrack, Blurred };

QStringList trackChoices()
{
    QStringList list;
    for (int i = 1; i <= 12; ++i)
        list << tr("Video %1").arg(i);
    return list;
}

QString folderFor(const QString &signature)
{
    return QDir(Compositor::cacheDirectoryPath()).filePath("matte-" + signature);
}
QString cutFile(const QString &folder, qint64 frame) { return folder + QString("/m%1.png").arg(frame, 7, 10, QChar('0')); }
QString guideFile(const QString &folder, qint64 frame) { return folder + QString("/g%1.jpg").arg(frame, 7, 10, QChar('0')); }
QString detailFile(const QString &folder, qint64 frame) { return folder + QString("/d%1.png").arg(frame, 7, 10, QChar('0')); }
QString doneFile(const QString &folder) { return folder + "/done"; }

// The methods whose cut is made at the working size get edge detail at
// full size (matte::detail); the AI models cut at the guide's size.
bool detailed(int method) { return method == Strokes || method == CleanPlate; }

// Written whole or not at all: a render reading it meanwhile never sees
// half a file, and a full disk is an error rather than a missing frame.
bool saveWhole(const QImage &image, const QString &file, const char *format, int quality = -1)
{
    QSaveFile out(file);
    return !image.isNull() && out.open(QIODevice::WriteOnly) && image.save(&out, format, quality) && out.commit();
}

// What has been analyzed: the range a finished analysis covered.
bool covered(const QString &folder, qint64 first, qint64 last)
{
    QFile file(doneFile(folder));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QList<QByteArray> parts = file.readAll().trimmed().split(' ');
    return parts.size() == 2 && parts[0].toLongLong() <= first && parts[1].toLongLong() >= last;
}

struct State {
    QMutex mutex;
    QHash<QString, double> running; // signature to progress
    QHash<QString, std::shared_ptr<std::atomic<bool>>> stops;
    QSet<QThread *> threads;
    bool quitting = false;
    std::map<QString, std::shared_ptr<std::mutex>> locks;
    std::function<void(bool)> changed;
    QCache<QString, QImage> cuts{96};
    QCache<QString, QImage> guides{24};
    QCache<QString, QImage> finished{12};
    QHash<QString, QColor> backdrops;
    QHash<QString, QString> failed; // signature to why
};
std::atomic<int> g_renderFailures{0};
State &state()
{
    static State s;
    return s;
}

std::shared_ptr<std::mutex> lockFor(const QString &signature)
{
    QMutexLocker lock(&state().mutex);
    auto &slot = state().locks[signature];
    if (!slot)
        slot = std::make_shared<std::mutex>();
    return slot;
}

void notify(bool finished)
{
    std::function<void(bool)> callback;
    {
        QMutexLocker lock(&state().mutex);
        callback = state().changed;
    }
    if (callback)
        callback(finished);
}

// On the way out, running analyses stop at their next frame and are
// waited for, so none outlives the application.
void shutdown()
{
    QList<QThread *> threads;
    {
        QMutexLocker lock(&state().mutex);
        state().quitting = true;
        for (const auto &stop : std::as_const(state().stops))
            stop->store(true);
        threads = state().threads.values();
    }
    for (QThread *thread : threads)
        thread->wait();
}

void queue(const Request &request)
{
    const QString signature = request.signature();
    auto stop = std::make_shared<std::atomic<bool>>(false);
    {
        QMutexLocker lock(&state().mutex);
        if (state().quitting || state().running.contains(signature) || state().failed.contains(signature))
            return;
        state().running.insert(signature, 0);
        state().stops.insert(signature, stop);
    }
    static const bool hooked = [] {
        if (QCoreApplication::instance())
            QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] { shutdown(); });
        return true;
    }();
    Q_UNUSED(hooked);
    QThread *worker = QThread::create([request, signature, stop] {
        becomeBackgroundThread();
        // Two analyses at a time (each decodes and mattes a whole clip):
        // more wait here, and give up if stopped while waiting.
        static QSemaphore gate(2);
        bool admitted = false;
        while (!(admitted = gate.tryAcquire(1, 100)) && !stop->load()) {
        }
        const auto leave = qScopeGuard([&] {
            if (admitted)
                gate.release();
        });
        int step = 0;
        QString error;
        const bool ok = analyze(request, [signature, stop, &step](double value) {
            {
                QMutexLocker lock(&state().mutex);
                state().running[signature] = value;
            }
            // Now and then, so the monitor shows the cut-out filling in.
            if (++step % 24 == 0)
                notify(false);
            return !stop->load();
        }, &error);
        {
            QMutexLocker lock(&state().mutex);
            state().running.remove(signature);
            state().stops.remove(signature);
            // Failed on its own (a model that won't run, media that won't
            // decode): not queued again on every redraw, until flushed.
            if (!ok && !stop->load())
                state().failed.insert(signature, error.isEmpty() ? tr("The cut-out couldn't be made.") : error);
        }
        notify(true);
    });
    {
        QMutexLocker lock(&state().mutex);
        state().threads.insert(worker);
    }
    QObject::connect(worker, &QThread::finished, worker, [worker] {
        {
            QMutexLocker lock(&state().mutex);
            state().threads.remove(worker);
        }
        worker->deleteLater();
    });
    worker->start();
}

// Stops an analysis nobody needs any more (its strokes were changed).
void stop(const QString &signature)
{
    QMutexLocker lock(&state().mutex);
    if (const auto flag = state().stops.value(signature))
        flag->store(true);
}

QColor stringColor(const Effect &e, const char *key, const char *fallback)
{
    return QColor(e.strings.value(key, fallback).toString());
}

void put(layerfx::Pass &pass, int vec, float a, float b = 0, float c = 0, float d = 0)
{
    pass.p[vec * 4] = a;
    pass.p[vec * 4 + 1] = b;
    pass.p[vec * 4 + 2] = c;
    pass.p[vec * 4 + 3] = d;
}

// A background picture loaded once and drawn to cover the layer.
QImage coverPicture(const QString &path, QSizeF frame)
{
    static QMutex mutex;
    static QCache<QString, QImage> cache(4);
    const QSize size = frame.toSize().scaled(1920, 1920, Qt::KeepAspectRatio).expandedTo(QSize(16, 16));
    const QString key = path + QString("|%1x%2").arg(size.width()).arg(size.height());
    QMutexLocker lock(&mutex);
    if (QImage *hit = cache.object(key))
        return *hit;
    const QImage source(path);
    if (source.isNull())
        return {};
    const QImage scaled = source.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage out = scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2, size.width(), size.height())
                     .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    cache.insert(key, new QImage(out));
    return out;
}

} // namespace

QVector<EffectDef> effectDefs()
{
    QVector<EffectDef> d;
    // Remove Background: the analysis settings (method, clean plate) are
    // not animatable, since they decide the cut for the whole clip; the
    // matte controls and the background are.
    d.append({"bgRemove", tr("Remove Background"), "Video Effects/Keying", true, false,
              {{"method", tr("Method"), 0, 0, 5, 1, 0, "",
                {tr("Subject (click)"), tr("Clean Plate"), tr("AI: Any Subject"), tr("AI: Person (Video)"), tr("AI: Person (Fast)"),
                 tr("AI: Clicked Object")}, false},
               {"threshold", tr("Plate Threshold"), 12, 0, 100, 0.5, 1, " %", {}, false},
               {"plateSoftness", tr("Plate Softness"), 8, 0, 100, 0.5, 1, " %", {}, false},
               {"refine", tr("Edge Refine"), 50, 0, 100, 1, 0, " %"},
               {"smoothing", tr("Temporal Smoothing"), 30, 0, 100, 1, 0, " %"},
               {"shift", tr("Shift Edge"), 0, -50, 50, 0.5, 1, ""},
               {"choke", tr("Choke"), 0, 0, 100, 0.5, 1, " %"},
               {"feather", tr("Feather"), 1, 0, 100, 0.5, 1, ""},
               {"spill", tr("Spill Suppression"), 40, 0, 100, 0.5, 1, " %"},
               {"background", tr("Background"), 0, 0, 5, 1, 0, "",
                {tr("Transparent"), tr("Color"), tr("Gradient"), tr("Image"), tr("Video Track"), tr("Blurred Original")}, false},
               {"blur", tr("Background Blur"), 30, 0, 100, 0.5, 1, ""},
               {"track", tr("Background Track"), 0, 0, 11, 1, 0, "", trackChoices(), false},
               {"view", tr("View"), 0, 0, 2, 1, 0, "", {tr("Composite"), tr("Alpha Channel"), tr("Red Overlay")}, false}},
              {{"color", tr("Background Color"), "#1f2a44", "color"},
               {"color2", tr("Gradient End"), "#6b7fa8", "color"},
               {"image", tr("Background Image"), "", "file"},
               {"strokes", tr("Subject Strokes"), "", "hidden"},
               {"plate", tr("Clean Plate Frame"), "", "hidden"}}});
    return d;
}

bool handles(const QString &type) { return type == "bgRemove"; }

QString modelFor(int method)
{
    switch (method) {
    case AnySubject: return QStringLiteral("birefnet");
    case PersonVideo: return QStringLiteral("rvm");
    case PersonFast: return QStringLiteral("modnet");
    case ClickedObject: return QStringLiteral("sam");
    default: return {};
    }
}

QString missing(const Request &r)
{
    const QString model = modelFor(r.method);
    if (!model.isEmpty() && !(aimodels::installed(model) && onnx::available()))
        return QStringLiteral("model");
    if (r.method == Strokes || r.method == ClickedObject) {
        // An Exclude stroke says what isn't the subject, never what is.
        bool include = false;
        for (const matte::KeyStrokes &key : r.keys)
            for (const matte::Stroke &stroke : key.strokes)
                include |= stroke.include && !stroke.points.isEmpty();
        if (!include)
            return QStringLiteral("subject");
    }
    if (r.method == CleanPlate && r.plateTime < 0)
        return QStringLiteral("plate");
    return {};
}

bool ready(const Request &r)
{
    return missing(r).isEmpty();
}

int inputTrack(const Effect &effect, double time)
{
    if (effect.type != "bgRemove" || int(effect.param("background", time)) != VideoTrack || int(effect.param("view", time)) != 0)
        return 0;
    return int(effect.param("track", time)) + 1;
}

QString Request::signature() const
{
    // What the cuts depend on. The range is left out: a longer clip reuses
    // the frames already cut. Frame numbers mean source times only at one
    // rate, so the rate is in it (a sequence at another rate cuts again);
    // the version changes when the analysis makes different files.
    QByteArray text = "matte2|" + path.toUtf8() + '|' + stamp + '|' + QByteArray::number(method) + '|'
                      + QByteArray::number(still ? 0 : std::llround(usPerFrame * 1000));
    if (method == Strokes || method == ClickedObject)
        text += '|' + matte::strokesToJson(keys).toUtf8();
    else if (method == CleanPlate)
        text += '|' + QByteArray::number(plateTime) + '|' + QByteArray::number(threshold) + '|' + QByteArray::number(softness);
    return QString::fromLatin1(QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex().left(20));
}

Request request(const Effect &effect, const Clip &clip, double fps)
{
    Request r;
    r.path = clip.path;
    {
        const QFileInfo info(clip.path);
        r.stamp = QByteArray::number(info.size()) + ':' + QByteArray::number(info.lastModified().toMSecsSinceEpoch());
    }
    r.still = clip.sourceUs < 0;
    r.usPerFrame = 1e6 / std::max(1.0, fps) * MediaInfo::interpretation(clip.path);
    if (r.still) {
        r.first = r.last = 0;
    } else {
        const double a = clip.sourceAt(double(clip.start)), b = clip.sourceAt(double(clip.end() - 1));
        r.first = std::max<qint64>(0, std::llround(std::floor(std::min(a, b))));
        r.last = std::max<qint64>(r.first, std::llround(std::ceil(std::max(a, b))));
    }
    r.method = int(effect.param("method", 0));
    r.keys = matte::strokesFromJson(effect.strings.value("strokes").toString());
    const QString plate = effect.strings.value("plate").toString();
    r.plateTime = plate.isEmpty() ? -1 : plate.toDouble();
    r.threshold = effect.param("threshold", 0) / 100;
    r.softness = effect.param("plateSoftness", 0) / 100;
    return r;
}

namespace {

QVector<aiseg::Point> promptOf(const QVector<matte::Stroke> &strokes)
{
    QVector<aiseg::Point> points;
    for (const matte::Stroke &s : strokes) {
        const int n = int(s.points.size()), take = std::min(n, 6);
        for (int i = 0; i < take; ++i)
            points.append(aiseg::Point{s.points[take == 1 ? 0 : int(std::lround(double(i) * (n - 1) / (take - 1)))], s.include});
    }
    return points;
}

// The AI methods' cuts from request.first to request.last (the pictures
// already decoded): Any Subject and Person (Fast) one frame at a time
// (frames already cut are kept, so a stopped analysis goes on where it
// was); Person (Video) in order, carrying its memory; Clicked Object from
// the frame clicked, each next frame prompted by the last one's box and
// middle.
bool analyzeWithModel(const Request &request, const std::function<QImage(qint64)> &picture, const std::function<bool(qint64)> &done,
                      const std::function<void(qint64, const QImage &)> &save, const std::function<bool(double)> &report)
{
    const qint64 first = request.first, last = request.last;
    const double total = double(last - first + 1);
    auto step = [&](double count) { return report(0.35 + 0.65 * count / total); };
    QString error;
    auto failed = [&] {
        qWarning("Remove Background: %s", qPrintable(error));
        return false;
    };
    switch (request.method) {
    case AnySubject:
    case PersonFast:
        for (qint64 n = first; n <= last; ++n) {
            if (!done(n)) {
                const QImage pic = picture(n);
                const QImage cut = request.method == AnySubject ? aiseg::subject(pic, &error) : aiseg::portrait(pic, &error);
                if (cut.isNull())
                    return failed();
                save(n, cut);
            }
            if (!step(double(n - first + 1)))
                return false;
        }
        return true;
    case PersonVideo: {
        aiseg::VideoMatting video;
        const QImage start = picture(first);
        const double ratio = aiseg::videoDownsample(start.size());
        // A few passes over the first frame let its memory settle, so the
        // first frames come out as clean as the rest (a still gets these).
        for (int i = 0; i < 3; ++i)
            if (video.next(start, ratio, &error).isNull())
                return failed();
        for (qint64 n = first; n <= last; ++n) {
            const QImage cut = video.next(n == first ? start : picture(n), ratio, &error);
            if (cut.isNull())
                return failed();
            save(n, cut);
            if (!step(double(n - first + 1)))
                return false;
        }
        return true;
    }
    case ClickedObject: {
        QMap<qint64, QVector<matte::Stroke>> byFrame;
        for (const matte::KeyStrokes &key : request.keys) {
            const qint64 n = request.still ? 0 : std::clamp<qint64>(std::llround(key.time), first, last);
            byFrame[n] += key.strokes;
        }
        auto cutAt = [&](qint64 n, const aiseg::Prompt &prompt, aiseg::Selection *out) {
            const QImage pic = picture(n);
            const auto embedding = aiseg::embed(pic, &error);
            if (!embedding)
                return false;
            *out = aiseg::select(*embedding, prompt, pic.size(), &error);
            return !out->mask.isNull();
        };
        // The anchor: the first frame with an include stroke.
        qint64 anchor = -1;
        for (auto it = byFrame.cbegin(); it != byFrame.cend() && anchor < 0; ++it)
            if (std::any_of(it.value().begin(), it.value().end(), [](const matte::Stroke &s) { return s.include; }))
                anchor = it.key();
        if (anchor < 0)
            return true;
        aiseg::Selection start;
        if (!cutAt(anchor, aiseg::Prompt{promptOf(byFrame.value(anchor)), {}, {}}, &start))
            return failed();
        save(anchor, start.mask);
        double count = 1;
        for (int direction : {1, -1}) {
            aiseg::Selection previous = start;
            for (qint64 n = anchor + direction; n >= first && n <= last; n += direction) {
                QPointF middle;
                QRectF box;
                aiseg::Prompt prompt;
                if (aiseg::maskPrompt(previous.mask, &middle, &box)) {
                    prompt.points = {aiseg::Point{middle, true}};
                    prompt.box = box;
                    prompt.previous = previous.lowRes;
                }
                prompt.points += promptOf(byFrame.value(n));
                aiseg::Selection found;
                if (!prompt.points.isEmpty() && cutAt(n, prompt, &found)) {
                    save(n, found.mask);
                    // Lost (nothing left): the last good one goes on prompting.
                    if (found.area > 0)
                        previous = found;
                } else {
                    QImage none(previous.mask.size(), QImage::Format_Grayscale8);
                    none.fill(0);
                    save(n, none);
                }
                if (!step(++count))
                    return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

}


bool analyze(const Request &request, const std::function<bool(double)> &progress, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (request.path.isEmpty())
        return fail(tr("The clip has no media."));
    const QString signature = request.signature();
    const QString folder = folderFor(signature);
    const std::shared_ptr<std::mutex> lock = lockFor(signature);
    std::lock_guard<std::mutex> guard(*lock);
    if (covered(folder, request.first, request.last))
        return true;
    QDir().mkpath(folder);
    VideoDecoder decoder(request.path, false);
    if (!decoder.isOpen())
        return fail(tr("The clip's media can't be opened."));
    const qint64 first = request.first, last = request.last;
    const double total = double(last - first + 1);
    auto report = [&](double value) { return !progress || progress(std::clamp(value, 0.0, 1.0)); };
    const QString unsaved = tr("The cut-outs couldn't be saved (is the disk full?).");
    const bool withDetail = detailed(request.method);
    // Progress: the pictures, the cuts, then the edge detail.
    const double cutsEnd = withDetail ? 0.85 : 1.0;

    // The pictures first, in decode order, so the cuts can run both ways
    // without seeking.
    auto decode = [&](qint64 frame, int size) {
        const qint64 us = request.still ? 0 : qint64(std::llround(double(frame) * request.usPerFrame));
        return decoder.frameAt(us, QSize(size, size)).convertToFormat(QImage::Format_RGB32);
    };
    for (qint64 n = first; n <= last; ++n) {
        const QString file = guideFile(folder, n);
        if (!QFileInfo::exists(file)) {
            const QImage picture = decode(n, kGuideSize);
            if (picture.isNull())
                return fail(tr("The clip's media can't be decoded."));
            if (!saveWhole(picture, file, "JPG", 92))
                return fail(unsaved);
        }
        if (!report(0.35 * double(n - first + 1) / total))
            return false;
    }
    auto picture = [&](qint64 n) { return matte::working(QImage(guideFile(folder, n))); };
    bool saved = true;
    auto save = [&](qint64 n, const QImage &cut) {
        saved &= saveWhole(cut, cutFile(folder, n), "PNG");
        QMutexLocker lock(&state().mutex);
        state().cuts.remove(signature + ':' + QString::number(n));
    };
    auto cutsReport = [&](double value) { return saved && report(0.35 + (cutsEnd - 0.35) * (value - 0.35) / 0.65); };

    if (!modelFor(request.method).isEmpty()) {
        // The models see the guide pictures (twice the cut's size) and cut
        // at that size, for the finer edges they find.
        const auto guidePicture = [&](qint64 n) { return QImage(guideFile(folder, n)).convertToFormat(QImage::Format_RGB32); };
        const auto done = [&](qint64 n) { return QFileInfo::exists(cutFile(folder, n)); };
        if (!analyzeWithModel(request, guidePicture, done, save, cutsReport))
            return fail(saved ? tr("The AI model couldn't cut this clip.") : unsaved);
    } else if (request.method == CleanPlate) {
        // Clean plate: each frame on its own against the plate.
        QImage plate;
        if (request.plateTime >= 0) {
            const qint64 n = std::llround(request.plateTime);
            plate = (n >= first && n <= last) ? picture(n) : matte::working(decode(n, kGuideSize));
        }
        if (plate.isNull())
            return fail(tr("The clean plate frame can't be decoded."));
        for (qint64 n = first; n <= last; ++n) {
            save(n, matte::difference(picture(n), plate, request.threshold, request.softness));
            if (!cutsReport(0.35 + 0.65 * double(n - first + 1) / total))
                return saved ? false : fail(unsaved);
        }
    } else {
        // The strokes by frame. A still takes them all on its one frame.
        QMap<qint64, QVector<matte::Stroke>> byFrame;
        for (const matte::KeyStrokes &key : request.keys) {
            const qint64 n = request.still ? 0 : std::clamp<qint64>(std::llround(key.time), first, last);
            byFrame[n] += key.strokes;
        }
        // The anchor: the first frame whose strokes cut something on their
        // own. From it the cut runs forward to the end and back to the
        // start; frames with strokes on the way are fixed by them.
        qint64 anchor = -1;
        QImage anchorCut;
        matte::Models anchorModels;
        for (auto it = byFrame.cbegin(); it != byFrame.cend() && anchor < 0; ++it) {
            anchorCut = matte::cutKey(picture(it.key()), it.value(), &anchorModels);
            if (!anchorCut.isNull())
                anchor = it.key();
        }
        // Nothing cut (only Exclude strokes): not done, or every frame
        // would show the clip as it is while saying it was cut.
        if (anchor < 0)
            return fail(tr("Nothing to cut: paint over the subject with Select Subject."));
        save(anchor, anchorCut);
        double done = 1;
        for (int direction : {1, -1}) {
            QImage previous = anchorCut, previousPicture = picture(anchor);
            matte::Models models = anchorModels;
            for (qint64 n = anchor + direction; n >= first && n <= last; n += direction) {
                const QImage current = picture(n);
                const QImage cut = matte::cutNext(current, previousPicture, previous, models, byFrame.value(n));
                save(n, cut);
                previous = cut;
                previousPicture = current;
                if (!cutsReport(0.35 + 0.65 * ++done / total))
                    return saved ? false : fail(unsaved);
            }
        }
    }
    if (!saved)
        return fail(unsaved);

    if (withDetail) {
        // Edge detail at full size, frame by frame in decode order (the
        // cut is five times smaller than HD: three-pixel strands vanish).
        QImage plate;
        if (request.method == CleanPlate) {
            plate = decode(std::llround(request.plateTime), matte::kDetailSize);
            if (plate.isNull())
                return fail(tr("The clean plate frame can't be decoded."));
        }
        for (qint64 n = first; n <= last; ++n) {
            const QString file = detailFile(folder, n);
            if (!QFileInfo::exists(file)) {
                const QImage full = decode(n, matte::kDetailSize);
                const QImage cut(cutFile(folder, n));
                if (full.isNull() || cut.isNull())
                    return fail(tr("The clip's media can't be decoded."));
                const QImage edges = plate.isNull()
                                         ? matte::detail(full, cut, matte::fitModels(QImage(guideFile(folder, n)), cut))
                                         : matte::detail(full, cut, {}, plate, request.threshold, request.softness);
                if (!saveWhole(edges, file, "PNG"))
                    return fail(unsaved);
            }
            if (!report(cutsEnd + (1 - cutsEnd) * double(n - first + 1) / total))
                return false;
        }
    }
    // Every frame's files there, then the range marked done in one write.
    for (qint64 n = first; n <= last; ++n)
        if (!QFileInfo::exists(cutFile(folder, n)) || !QFileInfo::exists(guideFile(folder, n))
            || (withDetail && !QFileInfo::exists(detailFile(folder, n))))
            return fail(unsaved);
    QSaveFile done(doneFile(folder));
    if (!done.open(QIODevice::WriteOnly) || done.write(QByteArray::number(first) + ' ' + QByteArray::number(last)) < 0 || !done.commit())
        return fail(unsaved);
    return true;
}

QString failure(const Request &request)
{
    QMutexLocker lock(&state().mutex);
    return state().failed.value(request.signature());
}

namespace {

// Takes back a finished analysis' done mark, so the next one makes the
// frames that went missing (it keeps the files that are there).
void invalidate(const Request &request)
{
    const QString signature = request.signature();
    const std::shared_ptr<std::mutex> lock = lockFor(signature);
    std::lock_guard<std::mutex> guard(*lock);
    QFile::remove(doneFile(folderFor(signature)));
    QMutexLocker stateLock(&state().mutex);
    state().failed.remove(signature);
}

// The frame's edge detail (matte::detail), or a null image when the
// analysis isn't finished; the one-pixel "no change" picture when it is.
QImage detailFor(const Request &request, qint64 frame, bool run)
{
    const QString folder = folderFor(request.signature());
    frame = request.still ? 0 : std::clamp(frame, request.first, request.last);
    QImage edges(detailFile(folder, frame));
    if (edges.isNull() && covered(folder, request.first, request.last)) {
        invalidate(request);
        if (!run) {
            queue(request);
            return {};
        }
        analyze(request);
        edges = QImage(detailFile(folder, frame));
    }
    return edges;
}

}

bool cutFor(const Request &request, qint64 frame, bool run, QImage *cut, QImage *guide)
{
    const QString signature = request.signature();
    const QString folder = folderFor(signature);
    frame = request.still ? 0 : std::clamp(frame, request.first, request.last);
    const QString key = signature + ':' + QString::number(frame);
    auto load = [&]() {
        QMutexLocker lock(&state().mutex);
        QImage *c = state().cuts.object(key);
        QImage *g = guide ? state().guides.object(key) : nullptr;
        if (c && (!guide || g)) {
            *cut = *c;
            if (guide)
                *guide = *g;
            return true;
        }
        lock.unlock();
        const QImage loadedCut(cutFile(folder, frame));
        if (loadedCut.isNull())
            return false;
        QImage loadedGuide;
        if (guide) {
            loadedGuide = QImage(guideFile(folder, frame));
            if (loadedGuide.isNull())
                return false;
            *guide = loadedGuide;
        }
        *cut = loadedCut;
        lock.relock();
        state().cuts.insert(key, new QImage(loadedCut));
        if (guide)
            state().guides.insert(key, new QImage(loadedGuide));
        return true;
    };
    if (load())
        return true;
    // A finished analysis has every frame: one missing or unreadable (a
    // cache cleaned up, a file damaged) is made again, never shown as the
    // clip without its cut.
    if (covered(folder, request.first, request.last))
        invalidate(request);
    if (!run) {
        queue(request);
        return false;
    }
    analyze(request);
    return load();
}

int running()
{
    QMutexLocker lock(&state().mutex);
    return int(state().running.size());
}

double progress()
{
    QMutexLocker lock(&state().mutex);
    if (state().running.isEmpty())
        return 0;
    double sum = 0;
    for (const double value : std::as_const(state().running))
        sum += value;
    return sum / state().running.size();
}

void onChanged(std::function<void(bool)> callback)
{
    QMutexLocker lock(&state().mutex);
    state().changed = std::move(callback);
}

int renderFailures()
{
    return g_renderFailures.load();
}

namespace {

void collectProblems(const SequenceSet &scene, int sequence, double from, double to, int depth, QStringList *out)
{
    const TimelineState *st = scene.find(sequence);
    if (!st || depth > 8)
        return;
    for (const Clip &clip : st->clips) {
        if (!clip.enabled || clip.start >= to || clip.end() <= from || !st->tracks.value(clip.track).video)
            continue;
        if (clip.kind == "sequence") {
            // A nested sequence's frames, at its own rate, from the clip's source range.
            const TimelineState *inner = scene.find(clip.sequenceId);
            if (inner) {
                const double a = clip.sourceAt(std::max<double>(from, clip.start)), b = clip.sourceAt(std::min<double>(to, clip.end()) - 1);
                const double ratio = inner->fps() / std::max(1e-6, st->fps());
                collectProblems(scene, clip.sequenceId, std::floor(std::min(a, b) * ratio), std::ceil(std::max(a, b) * ratio) + 1,
                                depth + 1, out);
            }
            continue;
        }
        if (clip.kind != "media" || clip.path.isEmpty())
            continue;
        for (const Effect &e : clip.effects) {
            if (e.type != "bgRemove" || !e.enabled)
                continue;
            const Request r = request(e, clip, st->fps());
            const QString name = clip.name.isEmpty() ? QFileInfo(clip.path).fileName() : clip.name;
            const QString need = missing(r);
            if (need == "model")
                out->append(tr("“%1”: Remove Background needs its AI model (%2), which isn't downloaded here. Download it in Effect Controls.")
                                .arg(name, aimodels::find(modelFor(r.method)) ? aimodels::find(modelFor(r.method))->name : modelFor(r.method)));
            else if (need == "subject")
                out->append(tr("“%1”: Remove Background has no subject selected. Click the subject with Select Subject.").arg(name));
            else if (need == "plate")
                out->append(tr("“%1”: Remove Background has no clean plate frame set.").arg(name));
            else if (const QString why = failure(r); !why.isEmpty())
                out->append(tr("“%1”: Remove Background failed: %2").arg(name, why));
        }
    }
}

}

QStringList exportProblems(const SequenceSet &scene, qint64 from, qint64 to)
{
    QStringList out;
    collectProblems(scene, scene.root, double(from), double(to), 0, &out);
    out.removeDuplicates();
    return out;
}

void flush()
{
    QMutexLocker lock(&state().mutex);
    state().cuts.clear();
    state().guides.clear();
    state().finished.clear();
    state().backdrops.clear();
    state().failed.clear();
}

namespace {

// The matte controls as they are over the whole clip (values and keys),
// for the baked file's name.
QByteArray controlsKey(const Effect &effect, double framePixels)
{
    QByteArray key = QByteArray::number(framePixels, 'g', 10);
    for (const char *name : {"refine", "smoothing", "shift", "choke", "feather"}) {
        const Param p = effect.params.value(QString::fromLatin1(name), Param{effect.param(QString::fromLatin1(name), 0), {}});
        key += '|' + QByteArray(name) + '=' + QByteArray::number(p.value, 'g', 10);
        for (const Keyframe &k : p.keys)
            key += ';' + QByteArray::number(k.time, 'g', 10) + ',' + QByteArray::number(k.value, 'g', 10) + ','
                   + QByteArray::number(k.interpolation);
    }
    return key;
}

// One decoder per baked file, shared by the render threads (one frame at a
// time each; they read forward, which a decoder does best).
struct BakedReader {
    std::mutex lock;
    std::unique_ptr<VideoDecoder> decoder;
};

std::shared_ptr<BakedReader> readerFor(const QString &file)
{
    static std::mutex mapLock;
    static std::map<QString, std::shared_ptr<BakedReader>> readers;
    std::lock_guard<std::mutex> guard(mapLock);
    auto &slot = readers[file];
    if (!slot) {
        // At most a few open at once: a long edit bakes many clips.
        if (readers.size() > 8)
            for (auto it = readers.begin(); it != readers.end();)
                it = it->first != file && it->second.use_count() == 1 ? readers.erase(it) : std::next(it);
        slot = std::make_shared<BakedReader>();
    }
    return slot;
}

}

QImage bakedMatte(const QString &file, const Request &request, qint64 frame, QColor *backdrop)
{
    const qint64 n = request.still ? 0 : std::clamp(frame, request.first, request.last) - request.first;
    const std::shared_ptr<BakedReader> reader = readerFor(file);
    QImage picture;
    {
        std::lock_guard<std::mutex> guard(reader->lock);
        if (!reader->decoder)
            reader->decoder = std::make_unique<VideoDecoder>(file, false);
        if (!reader->decoder->isOpen())
            return {};
        // A quarter frame in: the file's timestamps are rounded to its time base.
        picture = reader->decoder->frameAt(qint64(std::llround((double(n) + 0.25) * request.usPerFrame)));
    }
    if (picture.isNull() || !picture.hasAlphaChannel())
        return {};
    const QImage alpha = picture.convertToFormat(QImage::Format_Alpha8);
    QImage matteImage(alpha.width(), alpha.height(), QImage::Format_Grayscale8);
    for (int y = 0; y < alpha.height(); ++y)
        memcpy(matteImage.scanLine(y), alpha.constScanLine(y), size_t(alpha.width()));
    if (backdrop) {
        const QSize scaledDown = picture.size().scaled(kGuideSize, kGuideSize, Qt::KeepAspectRatio);
        *backdrop = matte::backdrop(picture.convertToFormat(QImage::Format_RGB32).scaled(scaledDown, Qt::IgnoreAspectRatio, Qt::FastTransformation),
                                    matteImage.scaled(scaledDown, Qt::IgnoreAspectRatio, Qt::FastTransformation));
    }
    return matteImage;
}

QString bakedFile(const Request &request, const Effect &effect, double framePixels)
{
    const QByteArray hash = QCryptographicHash::hash(controlsKey(effect, framePixels) + ' ' + QByteArray::number(request.first) + ' '
                                                         + QByteArray::number(request.last),
                                                     QCryptographicHash::Sha1).toHex().left(16);
    return folderFor(request.signature()) + "/baked-" + QString::fromLatin1(hash) + ".mov";
}

bool isBaked(const Request &request, const Effect &effect, double framePixels)
{
    return QFileInfo::exists(bakedFile(request, effect, framePixels));
}

bool bake(const Request &request, const Effect &effect, double framePixels, const std::function<bool(double)> &progress, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (request.path.isEmpty())
        return fail(QCoreApplication::translate("Effects", "The clip has no media."));
    auto report = [&](double v) { return !progress || progress(std::clamp(v, 0.0, 1.0)); };
    // The analysis first (its own progress is the first fifth).
    QString why;
    if (!analyze(request, [&](double v) { return report(v * 0.2); }, &why))
        return fail(why.isEmpty() ? QCoreApplication::translate("Effects", "Baking was stopped.") : why);
    const QString file = bakedFile(request, effect, framePixels);
    if (QFileInfo::exists(file))
        return report(1), true;
    VideoDecoder decoder(request.path, false);
    if (!decoder.isOpen())
        return fail(QCoreApplication::translate("Effects", "The clip's media can't be opened."));
    const qint64 first = request.still ? 0 : request.first, last = request.still ? 0 : request.last;
    const QImage probe = decoder.frameAt(request.still ? 0 : qint64(std::llround(double(first) * request.usPerFrame)));
    if (probe.isNull())
        return fail(QCoreApplication::translate("Effects", "The clip's media can't be decoded."));
    // Even sizes: 4:4:4 doesn't need them, but players expect them.
    const int w = probe.width() & ~1, h = probe.height() & ~1;
    const double fps = 1e6 / std::max(1.0, request.usPerFrame);
    const QString partial = file + ".part.mov";
    QFile::remove(partial);
    QProcess ffmpeg;
    ffmpeg.setStandardOutputFile(QProcess::nullDevice());
    ffmpeg.setStandardErrorFile(QProcess::nullDevice());
    ffmpeg.start("ffmpeg", {"-hide_banner", "-nostats", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgba", "-s",
                            QString("%1x%2").arg(w).arg(h), "-framerate", QString::number(fps, 'g', 12), "-i", "-", "-c:v",
                            "prores_ks", "-profile:v", "4444", "-pix_fmt", "yuva444p10le", "-alpha_bits", "16", "-vendor", "apl0",
                            "-an", partial});
    if (!ffmpeg.waitForStarted(10'000))
        return fail(QCoreApplication::translate("Effects", "ffmpeg isn't available to write the ProRes file."));
    bool ok = true;
    for (qint64 n = first; n <= last && ok; ++n) {
        const qint64 us = request.still ? 0 : qint64(std::llround(double(n) * request.usPerFrame));
        QImage picture = decoder.frameAt(us).convertToFormat(QImage::Format_RGBA8888);
        const QImage matteImage = finishedMatte(request, effect, double(n), n, framePixels, true);
        if (matteImage.isNull()) {
            ffmpeg.kill();
            ffmpeg.waitForFinished(5'000);
            QFile::remove(partial);
            return fail(QCoreApplication::translate("Effects", "The matte for frame %1 couldn't be made.").arg(n));
        }
        if (picture.isNull())
            picture = QImage(w, h, QImage::Format_RGBA8888), picture.fill(Qt::black);
        if (picture.size() != QSize(w, h))
            picture = picture.copy(0, 0, w, h);
        // The matte up to the picture's size, as its straight alpha.
        QImage alpha = matteImage.convertToFormat(QImage::Format_Grayscale8);
        if (alpha.size() != QSize(w, h))
            alpha = alpha.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        for (int y = 0; y < h; ++y) {
            uchar *row = picture.scanLine(y);
            const uchar *a = alpha.isNull() ? nullptr : alpha.constScanLine(y);
            for (int x = 0; x < w; ++x)
                row[x * 4 + 3] = a ? a[x] : 0;
        }
        const QByteArray bytes(reinterpret_cast<const char *>(picture.constBits()), qsizetype(w) * h * 4);
        // Rows are packed (RGBA8888 at an even width keeps bytesPerLine = w * 4).
        if (picture.bytesPerLine() != w * 4) {
            QByteArray packed;
            packed.reserve(qsizetype(w) * h * 4);
            for (int y = 0; y < h; ++y)
                packed.append(reinterpret_cast<const char *>(picture.constScanLine(y)), w * 4);
            ffmpeg.write(packed);
        } else {
            ffmpeg.write(bytes);
        }
        while (ffmpeg.bytesToWrite() > 8 * 1024 * 1024 && ffmpeg.state() == QProcess::Running)
            ffmpeg.waitForBytesWritten(1000);
        ok = ffmpeg.state() == QProcess::Running && report(0.2 + 0.8 * double(n - first + 1) / double(last - first + 1));
    }
    ffmpeg.closeWriteChannel();
    if (!ok) {
        ffmpeg.kill();
        ffmpeg.waitForFinished(5'000);
        QFile::remove(partial);
        return fail(QCoreApplication::translate("Effects", "Baking was stopped."));
    }
    if (!ffmpeg.waitForFinished(600'000) || ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
        QFile::remove(partial);
        return fail(QCoreApplication::translate("Effects", "ffmpeg couldn't write the ProRes 4444 file."));
    }
    QFile::remove(file);
    if (!QFile::rename(partial, file))
        return fail(QCoreApplication::translate("Effects", "The baked file couldn't be saved."));
    // Cached mattes from before were the live ones: the same, but go back
    // to reading them from the file.
    QMutexLocker lock(&state().mutex);
    state().finished.clear();
    return true;
}

QImage finishedMatte(const Request &request, const Effect &effect, double time, qint64 frame, double framePixels, bool run,
                     QColor *backdrop)
{
    const QString signature = request.signature();
    const double refine = std::clamp(effect.param("refine", time), 0.0, 100.0);
    const double smoothing = request.still ? 0 : std::clamp(effect.param("smoothing", time), 0.0, 100.0);
    const double shift = effect.param("shift", time), choke = effect.param("choke", time) / 100, feather = effect.param("feather", time);
    const QString key = QString("%1:%2:%3:%4:%5:%6:%7:%8").arg(signature).arg(frame).arg(refine).arg(smoothing).arg(shift).arg(choke)
                            .arg(feather).arg(framePixels);
    {
        QMutexLocker lock(&state().mutex);
        if (QImage *hit = state().finished.object(key)) {
            if (backdrop)
                *backdrop = state().backdrops.value(key);
            return *hit;
        }
    }
    // Baked: the matte is the baked file's alpha, nothing to refine.
    if (const QString file = bakedFile(request, effect, framePixels); QFileInfo::exists(file)) {
        QColor back;
        const QImage baked = bakedMatte(file, request, frame, &back);
        if (!baked.isNull()) {
            QMutexLocker lock(&state().mutex);
            state().finished.insert(key, new QImage(baked));
            state().backdrops.insert(key, back);
            if (backdrop)
                *backdrop = back;
            return baked;
        }
    }
    QImage cut, guide;
    if (!cutFor(request, frame, run, &cut, &guide)) {
        // Asked for now (export) and still not there: the exporter fails
        // rather than write the clip without its cut-out.
        if (run)
            ++g_renderFailures;
        return {};
    }
    // Temporal smoothing: the cuts of up to three frames each side, the
    // nearer ones counting more.
    const int span = int(std::lround(smoothing / 100 * 3));
    QVector<QImage> cuts{cut};
    QVector<double> weights{1};
    for (int d = 1; d <= span; ++d)
        for (const int side : {-1, 1}) {
            QImage other;
            if (cutFor(request, frame + side * d, run, &other, nullptr)) {
                cuts << other;
                weights << std::exp(-double(d * d) / (2 * std::max(0.5, span / 2.0) * std::max(0.5, span / 2.0))) * smoothing / 100;
            }
        }
    QImage blended = cuts.size() > 1 ? matte::blend(cuts, weights) : cut;
    QImage up = blended.scaled(guide.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    // Edge refine: the guided filter pulls the edge onto the picture's own.
    if (refine > 0)
        up = matte::guided(guide, up, 1 + int(std::lround(refine / 100 * 7)), 1e-4 + 2e-3 * (1 - refine / 100));
    // The controls are in sequence pixels; the matte is the guide's size.
    const double toGuide = guide.height() / std::max(1.0, framePixels);
    QImage out = matte::adjust(up, shift * toGuide, choke, feather * toGuide);
    const QColor back = matte::backdrop(guide, out);
    // Fine strands and the gaps between them, judged at full size.
    if (refine > 0 && detailed(request.method)) {
        const QImage edges = detailFor(request, frame, run);
        if (edges.isNull() && run) {
            ++g_renderFailures;
            return {};
        }
        out = matte::withDetail(out, edges);
    }
    QMutexLocker lock(&state().mutex);
    state().finished.insert(key, new QImage(out));
    state().backdrops.insert(key, back);
    if (backdrop)
        *backdrop = back;
    return out;
}

void add(QVector<layerfx::Pass> &passes, const Effect &e, const layerfx::Context &c)
{
    if (!c.clip || c.clip->kind != "media" || c.clip->path.isEmpty())
        return;
    const Request r = request(e, *c.clip, c.fps);
    const QString need = missing(r);
    if (!need.isEmpty()) {
        // Nothing picked yet, or no model: the clip shows as it is, and
        // the monitors say why when it's the model.
        if (need == "model" && c.notice)
            *c.notice = tr("Remove Background: download the AI model in Effect Controls");
        return;
    }
    const double t = c.time;
    QColor backdrop;
    const QImage matteImage = finishedMatte(r, e, t, std::llround(t), c.frame.height(), !c.background, &backdrop);
    if (matteImage.isNull()) {
        if (c.notice && c.background)
            *c.notice = failure(r).isEmpty() ? tr("Remove Background: analyzing in background") : tr("Remove Background: %1").arg(failure(r));
        return;
    }
    const int view = int(e.param("view", t));
    const int background = int(e.param("background", t));
    layerfx::Pass pass;
    pass.kind = kMatteCut;
    pass.image = matteImage;
    // Blur radius in frame heights, as Camera Blur's.
    put(pass, 0, float(view), float(background), float(std::clamp(e.param("spill", t), 0.0, 100.0) / 100),
        float(std::clamp(e.param("blur", t), 0.0, 100.0) / 100 * 0.08));
    const QColor a = stringColor(e, "color", "#1f2a44"), b = stringColor(e, "color2", "#6b7fa8");
    put(pass, 1, float(a.redF()), float(a.greenF()), float(a.blueF()));
    put(pass, 2, float(b.redF()), float(b.greenF()), float(b.blueF()));
    if (backdrop.isValid())
        put(pass, 3, float(backdrop.redF()), float(backdrop.greenF()), float(backdrop.blueF()), 1);
    passes.append(pass);
    if (view != 0)
        return;
    if (background == Picture) {
        const QImage picture = coverPicture(e.strings.value("image").toString(), c.frame * c.scale);
        if (picture.isNull())
            return;
        layerfx::Pass under;
        under.kind = kMatteUnder;
        under.image = picture;
        passes.append(under);
    } else if (background == VideoTrack) {
        // The compositor hands the track's picture to the last pass.
        layerfx::Pass under;
        under.kind = kMatteUnder;
        passes.append(under);
    }
}

// ---- MatteTool --------------------------------------------------------------------

MatteTool::MatteTool(Timeline *timeline, QObject *parent) : QObject(parent), m_timeline(timeline)
{
    QPointer<MatteTool> self(this);
    onChanged([self](bool finished) {
        QMetaObject::invokeMethod(self, [self, finished] {
            if (!self)
                return;
            emit self->changed();
            if (finished)
                emit self->analyzed();
        }, Qt::QueuedConnection);
    });
}

int MatteTool::target(qint64 frame) const
{
    if (!m_timeline)
        return 0;
    const TimelineState &st = m_timeline->state();
    int best = 0, bestTrack = -1;
    for (const Clip &clip : st.clips) {
        if (clip.start > frame || clip.end() <= frame || !st.tracks.value(clip.track).video || clip.kind != "media")
            continue;
        if (m_timeline->isSelected(clip.id))
            return clip.id;
        if (clip.track > bestTrack) {
            best = clip.id;
            bestTrack = clip.track;
        }
    }
    return best;
}

int MatteTool::effectIndex(int id) const
{
    if (!m_timeline)
        return -1;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "bgRemove")
            return i;
    return -1;
}

namespace {

// Where the clip's picture sits in the sequence frame at `frame`: a
// function from sequence-frame fractions to the picture's own fractions,
// or an empty one. The layer is placed as the render places it: Motion,
// Transform, behaviors and flips, then its parents' move, turn and scale.
std::function<bool(QPointF, QPointF *)> clipMapping(Timeline *timeline, int id, qint64 frame, double *heightRatio)
{
    const Clip *clip = timeline ? timeline->state().find(id) : nullptr;
    if (!clip || frame < clip->start || frame >= clip->end())
        return {};
    // The clip alone with what moves its picture (no other effect: a pass
    // or an analysis would run here for nothing).
    SequenceSet set = timeline->scene();
    TimelineState &st = set.sequences[set.root];
    st.clips.removeIf([id](const Clip &c) { return c.id != id; });
    st.style.effects.clear();
    if (Clip *copy = st.find(id)) {
        copy->effects.removeIf([](const Effect &e) {
            return e.type != "motion" && e.type != "opacity" && e.type != "transform" && e.type != "flipH" && e.type != "flipV"
                   && !behaviors::handles(e.type);
        });
        if (Effect *op = copy->effect("opacity"))
            for (int slot = 1; slot <= effects::kMaxMasks; ++slot)
                op->params[effects::maskKey(slot, QLatin1String("Shape"))] = Param{0, {}};
    }
    // Its place only: no frame decoded on a click.
    RenderOptions options{false};
    options.layoutOnly = true;
    Compositor compositor(options);
    const FrameLayers layers = compositor.layers(set, frame, 1.0);
    const Layer *found = nullptr;
    for (const Layer &l : layers.layers)
        if (l.kind == Layer::Frame || l.kind == Layer::Image || l.kind == Layer::Nested)
            found = &l;
    if (!found || found->size.isEmpty())
        return {};
    Layer layer = *found;
    // Its parents were left out above; they move it here as in the render.
    parenting::apply(parenting::delta(timeline->state(), *clip, double(frame)), &layer);
    const double w = layers.width, h = layers.height;
    const bool flipX = layer.source.flipH, flipY = layer.source.flipV;
    if (heightRatio)
        *heightRatio = h / layer.size.height();
    return [layer, w, h, flipX, flipY](QPointF at, QPointF *out) {
        // Back through the turn about the anchor into the layer's frame.
        const QPointF q(at.x() * w, at.y() * h);
        const double turn = -layer.rotation * M_PI / 180, cs = std::cos(turn), sn = std::sin(turn);
        const QPointF d = q - layer.center - layer.anchor;
        const QPointF local(cs * d.x() - sn * d.y() + layer.anchor.x(), sn * d.x() + cs * d.y() + layer.anchor.y());
        double u = local.x() / layer.size.width() + 0.5, v = local.y() / layer.size.height() + 0.5;
        if (u < -0.05 || v < -0.05 || u > 1.05 || v > 1.05)
            return false;
        if (flipX)
            u = 1 - u;
        if (flipY)
            v = 1 - v;
        *out = QPointF(std::clamp(u, 0.0, 1.0), std::clamp(v, 0.0, 1.0));
        return true;
    };
}

// The signature of the clip's Remove Background analysis as it stands.
QString currentSignature(Timeline *timeline, int id)
{
    const Clip *clip = timeline ? timeline->state().find(id) : nullptr;
    if (!clip)
        return {};
    for (const Effect &e : clip->effects)
        if (e.type == "bgRemove")
            return request(e, *clip, timeline->state().fps()).signature();
    return {};
}

// Calls `edit`, then stops the analysis it made out of date.
template <typename Edit>
auto supersede(Timeline *timeline, int id, Edit &&edit)
{
    const QString before = currentSignature(timeline, id);
    const auto result = edit();
    if (!before.isEmpty() && currentSignature(timeline, id) != before)
        stop(before);
    return result;
}

} // namespace

QVariantMap MatteTool::toClip(int id, qint64 frame, double fx, double fy) const
{
    double ratio = 1;
    const auto map = clipMapping(m_timeline, id, frame, &ratio);
    QPointF out;
    if (!map || !map(QPointF(fx, fy), &out))
        return {};
    return {{"x", out.x()}, {"y", out.y()}, {"heightRatio", ratio}};
}

int MatteTool::stroke(int id, qint64 frame, const QVariantList &points, bool include, double radius)
{
    if (!m_timeline || points.isEmpty())
        return -1;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media")
        return -1;
    matte::Stroke s;
    s.include = include;
    double ratio = 1;
    const auto map = clipMapping(m_timeline, id, frame, &ratio);
    if (!map)
        return -1;
    for (const QVariant &p : points) {
        const QVariantMap m = p.toMap();
        QPointF local;
        if (map(QPointF(m.value("x").toDouble(), m.value("y").toDouble()), &local))
            s.points.append(local);
    }
    if (s.points.isEmpty())
        return -1;
    // The radius was a fraction of the sequence frame's height.
    s.radius = std::clamp(radius * ratio, 0.002, 0.3);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    int index = effectIndex(id);
    const bool added = index < 0;
    const bool done = supersede(m_timeline, id, [&] { return m_timeline->editWith(include ? tr("Select Subject") : tr("Exclude From Subject"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "bgRemove"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        QVector<matte::KeyStrokes> keys = matte::strokesFromJson(e.strings.value("strokes").toString());
        auto it = std::find_if(keys.begin(), keys.end(), [&](const matte::KeyStrokes &k) { return std::abs(k.time - time) < 0.5; });
        if (it == keys.end()) {
            keys.append(matte::KeyStrokes{time, {}});
            it = keys.end() - 1;
        }
        it->strokes.append(s);
        e.strings["strokes"] = matte::strokesToJson(keys);
        // Clicks pick for Clicked Object when it is the method (or, on a
        // new effect, when its model is there), else for the graph cut.
        const int method = added ? -1 : int(e.param("method", 0));
        const bool model = aimodels::installed("sam") && onnx::available();
        e.params["method"] = Param{double(method == ClickedObject || (added && model) ? ClickedObject : Strokes), {}};
    }); });
    return done ? effectIndex(id) : -1;
}

bool MatteTool::clearStrokes(int id, qint64 frame, bool all)
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip)
        return false;
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    return supersede(m_timeline, id, [&] { return m_timeline->editWith(all ? tr("Clear Subject") : tr("Clear Frame Strokes"), [&](TimelineState &st) {
        Effect &e = st.find(id)->effects[index];
        QVector<matte::KeyStrokes> keys = matte::strokesFromJson(e.strings.value("strokes").toString());
        if (all)
            keys.clear();
        else
            keys.removeIf([&](const matte::KeyStrokes &k) { return std::abs(k.time - time) < 0.5; });
        e.strings["strokes"] = keys.isEmpty() ? QString() : matte::strokesToJson(keys);
    }); });
}

int MatteTool::strokeCount(int id, qint64 frame) const
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return 0;
    const Clip *clip = m_timeline->state().find(id);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    // Parsed once per change of the strokes (every keyed frame's strokes
    // were parsed on each scrub step).
    const QString text = clip->effects[index].strings.value("strokes").toString();
    if (!text.isSharedWith(m_strokesText) && text != m_strokesText) {
        m_strokesText = text;
        m_strokeKeys.clear();
        for (const matte::KeyStrokes &k : matte::strokesFromJson(text))
            m_strokeKeys.append({k.time, int(k.strokes.size())});
    }
    for (const auto &[keyTime, count] : std::as_const(m_strokeKeys))
        if (std::abs(keyTime - time) < 0.5)
            return count;
    return 0;
}

bool MatteTool::setCleanPlate(int id, qint64 frame)
{
    if (!m_timeline)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media")
        return false;
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    int index = effectIndex(id);
    const bool added = index < 0;
    return supersede(m_timeline, id, [&] { return m_timeline->editWith(tr("Set Clean Plate"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "bgRemove"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        e.strings["plate"] = QString::number(std::round(time));
        e.params["method"] = Param{1, {}};
    }); });
}

QVariantMap MatteTool::smartKey(int id, qint64 frame)
{
    if (!m_timeline)
        return {};
    const Clip *clip = m_timeline->state().find(id);
    if (!clip || clip->kind != "media" || clip->path.isEmpty())
        return {};
    // The clip's own picture, before any effect, as the decoder gives it.
    VideoDecoder decoder(clip->path, false);
    const double time = clip->sourceAt(double(std::clamp(frame, clip->start, clip->end() - 1)));
    const double usPerFrame = 1e6 / std::max(1.0, m_timeline->state().fps()) * MediaInfo::interpretation(clip->path);
    const QImage picture = decoder.isOpen() ? decoder.frameAt(clip->sourceUs < 0 ? 0 : qint64(time * usPerFrame), QSize(640, 640)) : QImage();
    if (picture.isNull())
        return {};
    const matte::KeySetup setup = matte::smartKey(picture);
    if (!setup.color.isValid() || setup.coverage < 0.25) {
        emit m_timeline->message(tr("Smart Key: no even backdrop round the edges of this frame."));
        return {};
    }
    int index = -1;
    for (int i = 0; i < clip->effects.size(); ++i)
        if (clip->effects[i].type == "ultraKey") {
            index = i;
            break;
        }
    const bool added = index < 0;
    const bool done = m_timeline->editWith(tr("Smart Key"), [&](TimelineState &st) {
        Clip *c = st.find(id);
        if (!c)
            return;
        if (added) {
            if (!st.addEffect(id, "ultraKey"))
                return;
            index = int(c->effects.size()) - 1;
        }
        Effect &e = c->effects[index];
        e.strings["color"] = setup.color.name();
        e.params["tolerance"] = Param{setup.tolerance, {}};
        e.params["softness"] = Param{setup.softness, {}};
        e.params["spill"] = Param{setup.spill, {}};
    });
    if (!done)
        return {};
    return {{"index", index}, {"color", setup.color.name()}, {"tolerance", setup.tolerance}, {"softness", setup.softness},
            {"spill", setup.spill}};
}

bool MatteTool::baking() const
{
    return !m_bakingFile.isEmpty();
}

double MatteTool::bakeProgress() const
{
    return m_bakeProgress->load();
}

QString MatteTool::bakedPath(int id) const
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return {};
    const Clip *clip = m_timeline->state().find(id);
    const Request r = request(clip->effects[index], *clip, m_timeline->state().fps());
    return bakedFile(r, clip->effects[index], m_timeline->state().height);
}

QString MatteTool::bakeState(int id) const
{
    const QString file = bakedPath(id);
    if (file.isEmpty())
        return "none";
    if (file == m_bakingFile)
        return "baking";
    if (file == m_failedFile)
        return QFileInfo::exists(file) ? "ready" : "failed";
    // The disk looked at once per file between bake events (a stat and a
    // folder listing ran on every progress tick and edit).
    if (const auto it = m_bakeStates.constFind(file); it != m_bakeStates.constEnd())
        return *it;
    QString state = "ready";
    if (!QFileInfo::exists(file)) {
        // Baked once for another matte: any baked file in this clip's folders.
        const QDir folder = QFileInfo(file).dir();
        state = !folder.entryList({"baked-*.mov"}, QDir::Files).isEmpty() ? "stale" : "none";
    }
    if (m_bakeStates.size() > 64)
        m_bakeStates.clear();
    m_bakeStates.insert(file, state);
    return state;
}

bool MatteTool::bakeClip(int id)
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0 || baking())
        return false;
    const Clip *clip = m_timeline->state().find(id);
    const Effect effect = clip->effects[index];
    const Request r = request(effect, *clip, m_timeline->state().fps());
    if (!ready(r))
        return false;
    const double pixels = m_timeline->state().height;
    m_bakingFile = bakedFile(r, effect, pixels);
    m_failedFile.clear();
    m_bakeProgress->store(0);
    m_bakeStates.clear();
    ++m_bakeRevision;
    emit changed();
    emit bakeStateChanged();
    QPointer<MatteTool> self(this);
    const auto progress = m_bakeProgress;
    QThreadPool::globalInstance()->start([self, r, effect, pixels, progress]() {
        QString error;
        double lastShown = 0;
        const bool ok = bake(r, effect, pixels, [&](double v) {
            progress->store(v);
            // Tell the interface every few percent, not every frame.
            if (v - lastShown >= 0.02 && self) {
                lastShown = v;
                QMetaObject::invokeMethod(self, [self]() { if (self) emit self->changed(); }, Qt::QueuedConnection);
            }
            return !QCoreApplication::closingDown();
        }, &error);
        QMetaObject::invokeMethod(self, [self, ok, error]() {
            if (!self)
                return;
            if (!ok)
                self->m_failedFile = self->m_bakingFile;
            self->m_bakingFile.clear();
            self->m_bakeStates.clear();
            ++self->m_bakeRevision;
            emit self->changed();
            emit self->bakeStateChanged();
            emit self->baked(ok, error);
        }, Qt::QueuedConnection);
    });
    return true;
}

QVariantMap MatteTool::status(int id) const
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return {};
    const Clip *clip = m_timeline->state().find(id);
    const Request r = request(clip->effects[index], *clip, m_timeline->state().fps());
    const QString need = missing(r);
    QString kind = need, text;
    if (need == "model") {
        text = tr("Download the model to use this method");
    } else if (need == "subject") {
        // Exclude strokes alone pick nothing: say what's missing.
        text = r.keys.isEmpty() ? tr("Click the subject in the Program Monitor")
                                : tr("No subject yet: Exclude only marks backdrop. Click the subject with Select Subject");
    } else if (need == "plate") {
        text = tr("Go to a frame without the subject and set it");
    } else if (const QString why = failure(r); !why.isEmpty()) {
        kind = "failed";
        text = why;
    } else {
        bool active;
        {
            QMutexLocker lock(&state().mutex);
            active = state().running.contains(r.signature());
        }
        kind = active ? "analyzing" : "ready";
        text = active ? tr("Analyzing in background (%1%)").arg(std::lround(progress() * 100))
             : r.method == CleanPlate ? tr("Clean plate set")
             : modelFor(r.method).isEmpty() || r.method == ClickedObject ? tr("Subject selected")
             : tr("Cut out by AI, analyzed in the background");
    }
    return {{"state", kind}, {"text", text}};
}

bool MatteTool::analyzeClip(int id)
{
    const int index = effectIndex(id);
    if (!m_timeline || index < 0)
        return false;
    const Clip *clip = m_timeline->state().find(id);
    const Request r = request(clip->effects[index], *clip, m_timeline->state().fps());
    if (!ready(r))
        return false;
    queue(r);
    emit changed();
    return true;
}

}
