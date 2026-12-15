#pragma once
#include "timelinestate.h"
#include <QImage>
#include <QRectF>
#include <QVariantList>
struct SequenceSet;
namespace captionanim {
bool animated(const Caption &caption, const CaptionStyle &style);
QImage render(const Caption &caption, const CaptionStyle &style, qint64 frame, double fps, QSize size, QRectF safe = {});
QRectF safeArea(QSize frame);
QRectF captionBox(const Caption &caption, const CaptionStyle &style, QSize frame, const QString &place);
QString dodge(const Caption &caption, const CaptionStyle &style, QSize frame, const QVector<QRectF> &faces);
struct Rules {
    int maxWordsPerLine = 5;
    int maxCharsPerLine = 32;
    int linesPerCaption = 1;
    bool breakAtPunctuation = true;
    double pauseSeconds = 0.5;
    double minSeconds = 0.4;
    double fillGapSeconds = 0.3;
};
QVector<Caption> build(const QVariantList &words, const Rules &rules, double fps);
QStringList presetNames();
CaptionStyle preset(const QString &name);
int install(TimelineState &state, const QVector<Caption> &made, CaptionStyle style, const QString &name);
QString styledText(const Caption &caption, const CaptionStyle &style, QVector<int> *emphasis);
bool emphasized(const CaptionStyle &style, const QString &word, bool longestInCaption, QString *emoji = nullptr);
}
