#pragma once
#include "timelinestate.h"
#include <QObject>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
class Timeline;
class TranscriptTools;
namespace formats {
struct Template {
    QString id;
    QString name;
    QString description;
    int width = 1920, height = 1080, fpsNum = 30, fpsDen = 1;
    QString layout;
    QString captionPreset;
    int wordsPerLine = 0, charsPerLine = 42, lines = 2;
    QString captionPosition = "Bottom";
    double captionMargin = 7;
    QString safeZone;
    QString exportName;
    QString exportPreset = "h264";
    QVariantMap exportSettings;
    QVariantMap toMap() const;
};
const QVector<Template> &all();
const Template *find(const QString &id);
QVariantMap apply(TimelineState &state, const Template &t, const std::function<QSizeF(const Clip &)> &nativeSize, const QVariantList &words);
QVariantMap exportDefaults(const TimelineState &state, QString *preset);
class FormatTemplates : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list CONSTANT)
public:
    FormatTemplates(Timeline *timeline, TranscriptTools *transcript, QObject *parent = nullptr);
    static QVariantList list();
    Q_INVOKABLE QVariantMap active() const;
    Q_INVOKABLE QVariantMap apply(const QString &id, bool asNewSequence);
signals:
    void applied(const QString &id, const QVariantMap &result);
private:
    QPointer<Timeline> m_timeline;
    QPointer<TranscriptTools> m_transcript;
};
}
