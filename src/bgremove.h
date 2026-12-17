#pragma once

#include "effects.h"
#include "layerfx.h"
#include "matte.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <memory>

class Timeline;
struct Clip;
struct SequenceSet;

// Remove Background (A1): an effect that cuts the subject out of a clip.
// A click (or brush strokes) on the Program Monitor seeds a GrabCut cut on
// that frame; a background analysis carries it through the clip, frame to
// frame, and keeps each frame's cut on disk with the picture it was cut
// from. Rendering reads them back, refines the edge with a guided filter,
// smooths it over neighboring frames, applies the matte controls and
// draws the cut-out over the chosen background, on the GPU (layerfx.frag
// kinds 31 and 32) or the CPU (layerfx.cpp) alike.
namespace bgremove {

// How the subject is found (the effect's Method): brush strokes cut by
// color models, a clean plate, or one of the AI models (aimodels.h).
enum Method { Strokes = 0, CleanPlate, AnySubject, PersonVideo, PersonFast, ClickedObject };
// The AI model a method needs, or empty.
QString modelFor(int method);

// The effect's catalog entries (effects.cpp adds them).
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
// Appends the effect's passes for this frame (layerfx::add calls this).
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
// The video track a Video Track background draws, or 0.
int inputTrack(const Effect &effect, double time);

// What an analysis needs from a clip and its effect.
struct Request {
    QString path;
    bool still = false;
    double usPerFrame = 33333; // microseconds of media per source frame
    qint64 first = 0, last = 0; // source frames to cover
    int method = 0;             // 0 subject, 1 clean plate
    QVector<matte::KeyStrokes> keys;
    double plateTime = -1;
    double threshold = 0.12, softness = 0.08;
    // The file's size and modification time: a file replaced at the same
    // path is cut again rather than showing the old file's cut-outs.
    QByteArray stamp;
    QString signature() const;
};
Request request(const Effect &effect, const Clip &clip, double fps);
// The request has what its method needs: an include stroke, a plate, its
// model.
bool ready(const Request &request);
// Why it isn't ready, for the interface and export: "model" (not
// downloaded, or no AI runtime), "subject" (no include stroke: an Exclude
// stroke alone picks nothing), "plate", or empty when it is.
QString missing(const Request &request);

// The frame's cut (working size, 0/255) and the picture it was cut from
// (guide size); false when it isn't analyzed yet. With `run`, a missing
// analysis runs now on this thread (export, tests); otherwise it is queued.
bool cutFor(const Request &request, qint64 frame, bool run, QImage *cut, QImage *guide);
// Runs (or finishes) the analysis now. `progress` gets 0..1 and may stop
// it; `error` says why it failed. Every frame's cut, guide and edge detail
// are written (each file whole, or not at all) before the range is marked
// done, so a finished analysis always has all three.
bool analyze(const Request &request, const std::function<bool(double)> &progress = {}, QString *error = nullptr);
// Why the last background analysis of this request failed, or empty.
QString failure(const Request &request);
// Analysis state for the interface: running count and overall progress.
int running();
double progress();
// Called (on a worker thread) whenever an analysis advances or finishes.
void onChanged(std::function<void(bool finished)> callback);
// Forgets cached cuts in memory (tests).
void flush();

// Export preflight: one line per Remove Background on the root's clips (and
// in sequences nested in them) between frames `from` and `to` that would
// export the original picture instead of its cut-out (model missing, no
// subject, no plate, a failed analysis). Empty when all is ready.
QStringList exportProblems(const SequenceSet &scene, qint64 from, qint64 to);
// How many times a matte that should have been there wasn't, when a render
// asked for it now (export): the exporter fails when this goes up.
int renderFailures();

// The finished matte at render time: cut, guided refine, temporal blend
// and the matte controls, at the guide's size.
QImage finishedMatte(const Request &request, const Effect &effect, double time, qint64 frame, double framePixels, bool run,
                     QColor *backdrop = nullptr);

// Baking (A1 10): the clip's finished cut-out over its analyzed range,
// written once to a ProRes 4444 file (the picture, the matte as its 16-bit
// alpha) beside the matte's cache. While the file matches the analysis and
// the matte controls (Refine, Smoothing, Shift, Choke, Feather, keys too),
// rendering reads each frame's matte from its alpha instead of refining
// and smoothing the cuts again; the file is also a cut-out another app can
// use. Changing either goes back to the live matte until baked again.
QString bakedFile(const Request &request, const Effect &effect, double framePixels);
bool isBaked(const Request &request, const Effect &effect, double framePixels);
// Bakes now on this thread (analyzing first when needed). `progress` gets
// 0..1 and may stop it; `error` says why it failed.
bool bake(const Request &request, const Effect &effect, double framePixels, const std::function<bool(double)> &progress = {},
          QString *error = nullptr);

// The interface's side: picking the subject on the Program Monitor,
// fix-a-frame strokes, clean plates, the smart key and the analysis'
// progress. Registered as "matteTool".
class MatteTool : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progressValue NOTIFY changed)
    Q_PROPERTY(bool baking READ baking NOTIFY changed)
    Q_PROPERTY(double bakeProgress READ bakeProgress NOTIFY changed)
    // Bumps when a bake starts, ends or fails (not on its progress ticks):
    // what bakeState() answers can only change then, or with the effect.
    Q_PROPERTY(int bakeRevision READ bakeRevision NOTIFY bakeStateChanged)

public:
    explicit MatteTool(Timeline *timeline, QObject *parent = nullptr);
    bool busy() const { return running() > 0; }
    double progressValue() const { return progress(); }
    bool baking() const;
    double bakeProgress() const;

    // The clip a click at `frame` works on: the selected clip, else the
    // topmost video clip there.
    Q_INVOKABLE int target(qint64 frame) const;
    // The clip's Remove Background effect index, or -1.
    Q_INVOKABLE int effectIndex(int id) const;
    // A click or brush stroke on the Program Monitor, its points in
    // fractions of the sequence frame: adds Remove Background when the
    // clip has none, and keys the stroke on this frame. `radius` is a
    // fraction of the frame's height. Returns the effect index or -1.
    Q_INVOKABLE int stroke(int id, qint64 frame, const QVariantList &points, bool include, double radius = 0.02);
    // Fix a frame: drops this frame's strokes (or all of them).
    Q_INVOKABLE bool clearStrokes(int id, qint64 frame, bool all = false);
    Q_INVOKABLE int strokeCount(int id, qint64 frame) const;
    // Clean plate: this frame is the backdrop without the subject.
    Q_INVOKABLE bool setCleanPlate(int id, qint64 frame);
    // One-click smart key: samples the backdrop at `frame` and adds Ultra
    // Key tuned to it (or retunes the clip's first one).
    Q_INVOKABLE QVariantMap smartKey(int id, qint64 frame);
    // Starts the clip's analysis now rather than when the monitor needs it.
    Q_INVOKABLE bool analyzeClip(int id);
    // Bakes the clip's cut-out to ProRes 4444 in the background (see
    // bgremove::bake); bakeState(id): "none", "baking", "ready", "stale"
    // (baked, but the matte changed since) or "failed".
    Q_INVOKABLE bool bakeClip(int id);
    Q_INVOKABLE QString bakeState(int id) const;
    int bakeRevision() const { return m_bakeRevision; }
    Q_INVOKABLE QString bakedPath(int id) const;
    // A point in sequence-frame fractions to the clip's own picture
    // fractions at `frame` (through Motion), {x, y}; empty if off the clip.
    Q_INVOKABLE QVariantMap toClip(int id, qint64 frame, double fx, double fy) const;
    // The AI model a method needs ("" for none), as aiModels names them.
    Q_INVOKABLE QString methodModel(int method) const { return modelFor(method); }
    // Where the clip's cut-out stands, for Effect Controls: {state, text}
    // with state "model", "subject", "plate" (what it still needs),
    // "analyzing", "failed" or "ready".
    Q_INVOKABLE QVariantMap status(int id) const;

signals:
    void changed();
    void analyzed();
    void baked(bool ok, const QString &error);
    void bakeStateChanged();

private:
    QPointer<Timeline> m_timeline;
    QString m_bakingFile, m_failedFile;
    int m_bakeRevision = 0;
    mutable QHash<QString, QString> m_bakeStates; // bakeState() per file, until the next bake event
    // strokeCount(): the last strokes text and its keys' times and counts.
    mutable QString m_strokesText;
    mutable QVector<QPair<double, int>> m_strokeKeys;
    std::shared_ptr<std::atomic<double>> m_bakeProgress = std::make_shared<std::atomic<double>>(0);
};

}
