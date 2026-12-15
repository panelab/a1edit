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
namespace bgremove {
enum Method { Strokes = 0, CleanPlate, AnySubject, PersonVideo, PersonFast, ClickedObject };
QString modelFor(int method);
QVector<EffectDef> effectDefs();
bool handles(const QString &type);
void add(QVector<layerfx::Pass> &passes, const Effect &effect, const layerfx::Context &context);
int inputTrack(const Effect &effect, double time);
struct Request {
    QString path;
    bool still = false;
    double usPerFrame = 33333;
    qint64 first = 0, last = 0;
    int method = 0;
    QVector<matte::KeyStrokes> keys;
    double plateTime = -1;
    double threshold = 0.12, softness = 0.08;
    QByteArray stamp;
    QString signature() const;
};
Request request(const Effect &effect, const Clip &clip, double fps);
bool ready(const Request &request);
bool cutFor(const Request &request, qint64 frame, bool run, QImage *cut, QImage *guide);
bool analyze(const Request &request, const std::function<bool(double)> &progress = {});
int running();
double progress();
void onChanged(std::function<void(bool finished)> callback);
void flush();
QImage finishedMatte(const Request &request, const Effect &effect, double time, qint64 frame, double framePixels, bool run, QColor *backdrop = nullptr);
QString bakedFile(const Request &request, const Effect &effect, double framePixels);
bool isBaked(const Request &request, const Effect &effect, double framePixels);
bool bake(const Request &request, const Effect &effect, double framePixels, const std::function<bool(double)> &progress = {}, QString *error = nullptr);
class MatteTool : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progressValue NOTIFY changed)
    Q_PROPERTY(bool baking READ baking NOTIFY changed)
    Q_PROPERTY(double bakeProgress READ bakeProgress NOTIFY changed)
    Q_PROPERTY(int bakeRevision READ bakeRevision NOTIFY bakeStateChanged)
public:
    explicit MatteTool(Timeline *timeline, QObject *parent = nullptr);
    bool busy() const { return running() > 0; }
    double progressValue() const { return progress(); }
    bool baking() const;
    double bakeProgress() const;
    Q_INVOKABLE int target(qint64 frame) const;
    Q_INVOKABLE int effectIndex(int id) const;
    Q_INVOKABLE int stroke(int id, qint64 frame, const QVariantList &points, bool include, double radius = 0.02);
    Q_INVOKABLE bool clearStrokes(int id, qint64 frame, bool all = false);
    Q_INVOKABLE int strokeCount(int id, qint64 frame) const;
    Q_INVOKABLE bool setCleanPlate(int id, qint64 frame);
    Q_INVOKABLE QVariantMap smartKey(int id, qint64 frame);
    Q_INVOKABLE bool analyzeClip(int id);
    Q_INVOKABLE bool bakeClip(int id);
    Q_INVOKABLE QString bakeState(int id) const;
    int bakeRevision() const { return m_bakeRevision; }
    Q_INVOKABLE QString bakedPath(int id) const;
    Q_INVOKABLE QVariantMap toClip(int id, qint64 frame, double fx, double fy) const;
    Q_INVOKABLE QString methodModel(int method) const { return modelFor(method); }
signals:
    void changed(); void analyzed(); void baked(bool ok, const QString &error); void bakeStateChanged();
private:
    QPointer<Timeline> m_timeline;
    QString m_bakingFile, m_failedFile;
    int m_bakeRevision = 0;
    mutable QHash<QString, QString> m_bakeStates; mutable QString m_strokesText; mutable QVector<QPair<double, int>> m_strokeKeys;
    std::shared_ptr<std::atomic<double>> m_bakeProgress = std::make_shared<std::atomic<double>>(0);
};
}
