#pragma once

#include <QString>
#include <QVector>

// Lining sounds up by their claps: the multicam sync, Synchronize and Merge
// Clips.
namespace audiosync {

// A loudness envelope at 100 per second (`hops` of them) from `startUs`,
// rises only so a clap stands out against steady sound. Read in large
// blocks rather than a seek per 10 ms.
QVector<float> envelope(const QString &path, qint64 startUs, int hops = 12000);

// The lag in [minLag, maxLag] (hops) where sum over i of a[i] * b[i + lag]
// is largest (ties: the smallest lag). `evenOnly` counts only even i, as
// the original search did. By FFT, then the best few candidates scored
// exactly, so it matches a direct search without its 12,001 x 12,000 steps.
int bestLag(const QVector<float> &a, const QVector<float> &b, int minLag, int maxLag, bool evenOnly = true);

}
