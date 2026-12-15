#pragma once
#include <QObject>
#include <QImage>
#include <QVariantList>
#include <atomic>
#include <functional>
#include <memory>
class Timeline;
class MotionTools : public QObject {
    Q_OBJECT
    Q_PROPERTY(int curvesRevision READ curvesRevision NOTIFY curvesChanged)
    Q_PROPERTY(QString monitorMode READ monitorMode WRITE setMonitorMode NOTIFY monitorModeChanged)
    Q_PROPERTY(double sketchSmoothing MEMBER m_sketchSmoothing NOTIFY sketchSmoothingChanged)
    Q_PROPERTY(bool tracking READ tracking NOTIFY trackingChanged)
    Q_PROPERTY(double trackProgress READ trackProgress NOTIFY trackingChanged)
public:
    int curvesRevision() const { return m_curvesRevision; }
    explicit MotionTools(Timeline *timeline, QObject *parent = nullptr);
    Q_INVOKABLE bool motionBlur(int id) const;
    Q_INVOKABLE bool setMotionBlur(const QVariantList &ids, bool on);
    Q_INVOKABLE QVariantMap behaviorBlock(int id, int index) const;
    Q_INVOKABLE bool setBehaviorBlock(int id, int index, double from, double to, const QString &mergeKey = {});
    Q_INVOKABLE QVariantMap modifiers(int id, int index, const QString &key, double frame) const;
    Q_INVOKABLE bool modified(int id, int index, const QString &key) const;
    Q_INVOKABLE QStringList modifiedKeys(int id, int index) const;
    Q_INVOKABLE bool setLoop(int id, int index, const QString &key, const QString &mode);
    Q_INVOKABLE bool setWiggle(int id, int index, const QString &key, double frequency, double amount);
    Q_INVOKABLE bool setExpression(int id, int index, const QString &key, const QString &expression);
    Q_INVOKABLE QVariantList linkTargets(int id) const;
    Q_INVOKABLE QVariantList curvePresets() const;
    Q_INVOKABLE bool applyCurve(const QVariantList &keys, const QString &preset);
    Q_INVOKABLE bool saveCurve(int id, int index, const QString &key, double frame, const QString &name);
    Q_INVOKABLE bool removeCurve(const QString &preset);
    Q_INVOKABLE bool reverseKeys(const QVariantList &keys);
    Q_INVOKABLE bool holdKeys(const QVariantList &keys);
    Q_INVOKABLE bool staggerKeys(const QVariantList &ids, double frames);
    Q_INVOKABLE QVariantList relativeKeys(int id, const QVariantList &keys, double frame) const;
    QString monitorMode() const { return m_monitorMode; }
    void setMonitorMode(const QString &mode);
    Q_INVOKABLE int parentOf(int id) const;
    Q_INVOKABLE QVariantList parentChoices(int id) const;
    Q_INVOKABLE bool setParent(const QVariantList &ids, int parent, double frame);
    Q_INVOKABLE int addNull(double frame);
    Q_INVOKABLE QVariantMap pivot(int id, double frame) const;
    Q_INVOKABLE bool moveAnchorTo(int id, double frame, double x, double y);
    Q_INVOKABLE bool writeSketch(int id, const QVariantList &path, double smoothing);
    Q_INVOKABLE bool trackPoint(int source, double frame, double x, double y, int target);
    Q_INVOKABLE bool faceBlur(int id);
    Q_INVOKABLE void cancelTrack();
    bool tracking() const { return m_tracking; }
    double trackProgress() const { return m_trackProgress; }
signals:
    void curvesChanged(); void monitorModeChanged(); void sketchSmoothingChanged(); void trackingChanged(); void tracked(const QString &message);
private:
    bool setModifier(int id, int index, const QString &stringKey, const QString &value, const QString &label);
    Timeline *m_timeline;
    struct ModifiedMemo { QVariantMap strings; QStringList keys; };
    mutable QHash<quint64, ModifiedMemo> m_modifiedMemo;
    int m_curvesRevision = 0;
    QString m_monitorMode;
    double m_sketchSmoothing = 4;
    bool m_tracking = false;
    double m_trackProgress = 0;
    std::shared_ptr<std::atomic<bool>> m_trackCancel;
    using Pictures = std::function<QImage(int)>;
    using Progress = std::function<bool(double)>;
    bool runTrack(int id, double frame, int step, std::function<QVariant(const QImage &, const Pictures &, int, const Progress &)> work,
                  std::function<void(const QVector<double> &, const QVariant &)> done);
};
