#include "transcriptedit.h"

#include "mediapool.h"
#include "project.h"
#include "timeline.h"
#include "transcriber.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>

namespace transcript {

namespace {

// A word as compared: lower case, no punctuation around it.
QString bare(const QString &word)
{
    static const QRegularExpression edges("^[^\\w']+|[^\\w']+$");
    QString w = word.toLower().trimmed();
    w.remove(edges);
    return w;
}

QStringList bareWords(const QString &text)
{
    QStringList out;
    for (const QString &w : text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts))
        if (const QString b = bare(w); !b.isEmpty())
            out.append(b);
    return out;
}

QVariantMap rangeOf(const QVariantList &words, int from, int to)
{
    QStringList text;
    for (int i = from; i <= to; ++i)
        text.append(words[i].toMap().value("text").toString());
    return {{"from", from},
            {"to", to},
            {"start", words[from].toMap().value("start")},
            {"end", words[to].toMap().value("end")},
            {"text", text.join(' ')}};
}

} // namespace

QVariantList words(const QVariantList &sequenceLines)
{
    QVariantList out;
    int line = 0;
    for (const QVariant &l : sequenceLines) {
        const QVariantMap map = l.toMap();
        for (const QVariant &w : map.value("words").toList()) {
            QVariantMap word = w.toMap();
            word.insert("speaker", map.value("speaker"));
            word.insert("clipId", map.value("clipId"));
            word.insert("path", map.value("path"));
            word.insert("segment", map.value("segment"));
            word.insert("line", line);
            out.append(word);
        }
        ++line;
    }
    // Lines are in order but two clips' words can interleave.
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("start").toLongLong() < b.toMap().value("start").toLongLong();
    });
    for (int i = 0; i < out.size(); ++i) {
        QVariantMap word = out[i].toMap();
        word.insert("index", i);
        out[i] = word;
    }
    return out;
}

QVariantList alignScript(const QVariantList &words, const QString &script, int maxChars, qint64 pauseFrames)
{
    QVariantList out;
    const QStringList tokens = script.simplified().split(' ', Qt::SkipEmptyParts);
    const int n = int(tokens.size()), m = int(words.size());
    if (n == 0 || m == 0)
        return out;
    QStringList a, b;
    for (const QString &t : tokens)
        a.append(bare(t));
    for (const QVariant &w : words)
        b.append(bare(w.toMap().value("text").toString()));
    // Edit distance, keeping each cell's move: 0 diagonal, 1 skip a script
    // word, 2 skip a transcript word. Punctuation-only script tokens cost
    // nothing to skip.
    std::vector<uint8_t> move(size_t(n + 1) * size_t(m + 1));
    std::vector<int> prev(m + 1), cur(m + 1);
    for (int j = 0; j <= m; ++j) {
        prev[j] = j;
        move[j] = 2;
    }
    for (int i = 1; i <= n; ++i) {
        const int skipA = a[i - 1].isEmpty() ? 0 : 1;
        cur[0] = prev[0] + skipA;
        move[size_t(i) * (m + 1)] = 1;
        for (int j = 1; j <= m; ++j) {
            const int diag = prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : a[i - 1].isEmpty() ? 2 : 1);
            const int up = prev[j] + skipA, left = cur[j - 1] + 1;
            // Ties skip transcript words: walking back from the end, that
            // lines the script up with the earliest place it was said.
            int best = diag;
            uint8_t how = 0;
            if (up < best) { best = up; how = 1; }
            if (left <= best) { best = left; how = 2; }
            cur[j] = best;
            move[size_t(i) * (m + 1) + j] = how;
        }
        std::swap(prev, cur);
    }
    // Walk back: each script word paired with a transcript word, or none.
    std::vector<int> pair(n, -1);
    for (int i = n, j = m; i > 0 || j > 0;) {
        const uint8_t how = move[size_t(i) * (m + 1) + j];
        if (i > 0 && j > 0 && how == 0) {
            if (!a[i - 1].isEmpty())
                pair[i - 1] = j - 1;
            --i;
            --j;
        } else if (i > 0 && (how == 1 || j == 0)) {
            --i;
        } else {
            --j;
        }
    }
    // Unpaired script words take their time from the words around them.
    std::vector<qint64> start(n, -1), end(n, -1);
    for (int i = 0; i < n; ++i)
        if (pair[i] >= 0) {
            const QVariantMap w = words[pair[i]].toMap();
            start[i] = w.value("start").toLongLong();
            end[i] = qMax(start[i] + 1, w.value("end").toLongLong());
        }
    const qint64 first = words.first().toMap().value("start").toLongLong();
    const qint64 last = words.last().toMap().value("end").toLongLong();
    for (int i = 0; i < n;) {
        if (start[i] >= 0) {
            ++i;
            continue;
        }
        int k = i;
        while (k < n && start[k] < 0)
            ++k;
        const qint64 from = i > 0 ? end[i - 1] : first;
        const qint64 to = k < n ? start[k] : last;
        const int count = k - i;
        for (int c = 0; c < count; ++c) {
            start[i + c] = from + (to - from) * c / count;
            end[i + c] = qMax(start[i + c] + 1, from + (to - from) * (c + 1) / count);
        }
        i = k;
    }
    // Captions: up to two lines of maxChars, ending at a sentence's end or
    // a pause.
    const int limit = qMax(8, maxChars) * 2;
    QString text;
    qint64 capStart = 0, capEnd = 0, lastOut = 0;
    auto flush = [&] {
        if (text.isEmpty())
            return;
        QString shown = text;
        if (shown.size() > maxChars) {
            int cut = shown.lastIndexOf(' ', shown.size() / 2 + 4);
            if (cut <= 0)
                cut = shown.indexOf(' ', shown.size() / 2);
            if (cut > 0)
                shown[cut] = '\n';
        }
        const qint64 s0 = qMax(capStart, lastOut);
        const qint64 e0 = qMax(s0 + 1, capEnd);
        out.append(QVariantMap{{"start", s0}, {"end", e0}, {"text", shown}});
        lastOut = e0;
        text.clear();
    };
    for (int i = 0; i < n; ++i) {
        const QString &token = tokens[i];
        if (!text.isEmpty() && (text.size() + 1 + token.size() > limit || start[i] - capEnd > pauseFrames))
            flush();
        if (text.isEmpty())
            capStart = start[i];
        text += (text.isEmpty() ? "" : " ") + token;
        capEnd = end[i];
        const QChar tail = token.back();
        if (tail == '.' || tail == '?' || tail == '!' || tail == QChar(0x2026))
            flush();
    }
    flush();
    return out;
}

QVariantList find(const QVariantList &words, const QString &phrase)
{
    const QStringList wanted = bareWords(phrase);
    QVariantList hits;
    if (wanted.isEmpty())
        return hits;
    for (int i = 0; i + wanted.size() <= words.size(); ++i) {
        bool match = true;
        for (int j = 0; j < wanted.size() && match; ++j)
            match = bare(words[i + j].toMap().value("text").toString()) == wanted[j];
        if (match)
            hits.append(rangeOf(words, i, i + int(wanted.size()) - 1));
    }
    return hits;
}

QVariantMap span(const QVariantList &words, int from, int to)
{
    if (words.isEmpty())
        return {};
    from = std::clamp(from, 0, int(words.size()) - 1);
    to = std::clamp(to, from, int(words.size()) - 1);
    return rangeOf(words, from, to);
}

QStringList defaultFillerPhrases()
{
    return {"you know", "i mean"};
}

QVariantList fillers(const QVariantList &words, const QStringList &extra)
{
    QVariantList hits;
    QSet<int> taken;
    QStringList phrases = defaultFillerPhrases() + extra;
    // Longer phrases first, so "you know what I mean" isn't split.
    std::sort(phrases.begin(), phrases.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &phrase : phrases)
        for (const QVariant &h : find(words, phrase)) {
            const QVariantMap hit = h.toMap();
            bool free = true;
            for (int i = hit.value("from").toInt(); i <= hit.value("to").toInt() && free; ++i)
                free = !taken.contains(i);
            if (!free)
                continue;
            for (int i = hit.value("from").toInt(); i <= hit.value("to").toInt(); ++i)
                taken.insert(i);
            hits.append(hit);
        }
    for (int i = 0; i < words.size(); ++i)
        if (!taken.contains(i) && Transcriber::isFiller(words[i].toMap().value("text").toString()))
            hits.append(rangeOf(words, i, i));
    std::sort(hits.begin(), hits.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("from").toInt() < b.toMap().value("from").toInt();
    });
    return hits;
}

QVector<QPair<int, QString>> spellingFixes(const QStringList &current, const QStringList &corrected)
{
    QVector<QPair<int, QString>> fixes;
    const qsizetype n = current.size(), m = corrected.size();
    QStringList a, b;
    a.reserve(n);
    b.reserve(m);
    for (const QString &w : current)
        a.append(bare(w));
    for (const QString &w : corrected)
        b.append(bare(w));
    qsizetype i = 0, j = 0;
    constexpr int kAhead = 4;
    while (i < n && j < m) {
        // Punctuation alone, or nothing, isn't a word to line up.
        if (a[i].isEmpty()) {
            ++i;
            continue;
        }
        if (b[j].isEmpty()) {
            ++j;
            continue;
        }
        if (a[i] == b[j]) {
            // The same word: a change of punctuation or case still counts.
            if (current[i].trimmed() != corrected[j].trimmed())
                fixes.append({int(i), corrected[j].trimmed()});
            ++i;
            ++j;
            continue;
        }
        // Resync: an extra word on either side within a few words, first
        // where the word after agrees too, then on the one word alone.
        int skipA = -1, skipB = -1;
        for (const bool confirm : {true, false})
            for (int k = 1; k <= kAhead && skipA < 0 && skipB < 0; ++k) {
                if (i + k < n && a[i + k] == b[j] && (!confirm || j + 1 >= m || i + k + 1 >= n || a[i + k + 1] == b[j + 1]))
                    skipA = k;
                else if (j + k < m && a[i] == b[j + k] && (!confirm || i + 1 >= n || j + k + 1 >= m || a[i + 1] == b[j + k + 1]))
                    skipB = k;
            }
        if (skipA > 0) {
            i += skipA;
        } else if (skipB > 0) {
            j += skipB;
        } else {
            // A word spelled differently.
            fixes.append({int(i), corrected[j].trimmed()});
            ++i;
            ++j;
        }
    }
    return fixes;
}

QStringList wordsOfExportedText(const QString &text)
{
    static const QRegularExpression heading(QStringLiteral("^\\S.*\\s{2}\\d{1,2}:\\d{2}:\\d{2}[.,:;]\\d{2,3}\\s*$"));
    QStringList out;
    for (const QString &line : text.split('\n')) {
        if (heading.match(line.trimmed()).hasMatch())
            continue;
        out += line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    }
    return out;
}

QVariantList singleSpeaker(const QVariantList &segments)
{
    QVariantList out;
    out.reserve(segments.size());
    for (const QVariant &v : segments) {
        QVariantMap m = v.toMap();
        m.insert("speaker", QStringLiteral("1"));
        out.append(m);
    }
    return out;
}

QVariantList censored(const QVariantList &words, const QStringList &list)
{
    QSet<QString> exact;
    QStringList prefixes;
    QStringList phrases;
    for (const QString &entry : list) {
        const QString t = entry.trimmed();
        const QStringList parts = bareWords(t);
        if (parts.isEmpty())
            continue;
        if (parts.size() > 1)
            phrases.append(t);
        else if (t.endsWith('*'))
            prefixes.append(parts.first());
        else
            exact.insert(parts.first());
    }
    QVariantList hits;
    QSet<int> taken;
    // Phrases first (longest first), then single words in one pass.
    std::sort(phrases.begin(), phrases.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &phrase : std::as_const(phrases))
        for (const QVariant &h : find(words, phrase)) {
            const QVariantMap hit = h.toMap();
            bool free = true;
            for (int i = hit.value("from").toInt(); i <= hit.value("to").toInt() && free; ++i)
                free = !taken.contains(i);
            if (!free)
                continue;
            for (int i = hit.value("from").toInt(); i <= hit.value("to").toInt(); ++i)
                taken.insert(i);
            hits.append(hit);
        }
    if (!exact.isEmpty() || !prefixes.isEmpty())
        for (int i = 0; i < words.size(); ++i) {
            if (taken.contains(i))
                continue;
            const QString w = bare(words[i].toMap().value("text").toString());
            if (w.isEmpty())
                continue;
            bool hit = exact.contains(w);
            for (int k = 0; k < prefixes.size() && !hit; ++k)
                hit = w.startsWith(prefixes[k]);
            if (hit)
                hits.append(rangeOf(words, i, i));
        }
    std::sort(hits.begin(), hits.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("from").toInt() < b.toMap().value("from").toInt();
    });
    return hits;
}

QVariantList sentences(const QVariantList &words, qint64 pauseFrames)
{
    QVariantList out;
    int from = 0;
    for (int i = 0; i < words.size(); ++i) {
        const QVariantMap w = words[i].toMap();
        const QString text = w.value("text").toString().trimmed();
        const bool last = i == words.size() - 1;
        const bool stop = text.endsWith('.') || text.endsWith('?') || text.endsWith('!');
        const bool pause = !last && words[i + 1].toMap().value("start").toLongLong() - w.value("end").toLongLong() >= pauseFrames;
        const bool turn = !last && words[i + 1].toMap().value("speaker") != w.value("speaker");
        if (last || stop || pause || turn) {
            out.append(rangeOf(words, from, i));
            from = i + 1;
        }
    }
    return out;
}

double similarity(const QString &a, const QString &b)
{
    const QStringList x = bareWords(a), y = bareWords(b);
    if (x.isEmpty() || y.isEmpty())
        return 0;
    // Longest common subsequence of words.
    QVector<QVector<int>> table(x.size() + 1, QVector<int>(y.size() + 1, 0));
    for (int i = 1; i <= x.size(); ++i)
        for (int j = 1; j <= y.size(); ++j)
            table[i][j] = x[i - 1] == y[j - 1] ? table[i - 1][j - 1] + 1 : std::max(table[i - 1][j], table[i][j - 1]);
    return double(table[x.size()][y.size()]) / std::max(x.size(), y.size());
}

QVariantList repeatedTakes(const QVariantList &words, double threshold, int lookahead, qint64 pauseFrames)
{
    const QVariantList list = sentences(words, pauseFrames);
    QVariantList drops;
    for (int i = 0; i < list.size(); ++i) {
        const QVariantMap s = list[i].toMap();
        // A fragment ("So the", false start) counts when the later take
        // starts the same way, so compare against as much of the later
        // sentence as this one has words.
        const QStringList mine = bareWords(s.value("text").toString());
        if (mine.size() < 2)
            continue;
        double best = 0;
        int keep = -1;
        for (int j = i + 1; j < list.size() && j <= i + lookahead; ++j) {
            const QVariantMap t = list[j].toMap();
            QStringList theirs = bareWords(t.value("text").toString());
            const double whole = similarity(s.value("text").toString(), t.value("text").toString());
            const double start = similarity(mine.join(' '), theirs.mid(0, mine.size()).join(' '));
            const double score = std::max(whole, mine.size() < theirs.size() ? start * 0.95 : 0.0);
            if (score >= threshold && score > best) {
                best = score;
                keep = j;
            }
        }
        if (keep < 0)
            continue;
        QVariantMap drop = s;
        // The take kept is the last of a run of repeats.
        int last = keep;
        for (int j = keep + 1; j < list.size() && j <= last + lookahead; ++j)
            if (similarity(list[last].toMap().value("text").toString(), list[j].toMap().value("text").toString()) >= threshold)
                last = j;
        drop.insert("keptFrom", list[last].toMap().value("from"));
        drop.insert("keptTo", list[last].toMap().value("to"));
        drop.insert("similarity", std::round(best * 100) / 100);
        drops.append(drop);
    }
    return drops;
}

QVariantList lowConfidence(const QVariantList &words, double threshold)
{
    QVariantList out;
    for (const QVariant &w : words)
        if (w.toMap().value("p", 1.0).toDouble() < threshold)
            out.append(w);
    return out;
}

QVariantList ungate(const QVariantList &segments, const QVector<silence::Range> &regions, int rate)
{
    // Gated seconds to original seconds: find the kept region the time
    // falls in, and add the silence cut before it.
    QVector<double> gatedStart, originalStart, length;
    double at = 0;
    for (const silence::Range &r : regions) {
        gatedStart.append(at);
        originalStart.append(double(r.start) / rate);
        length.append(double(r.end - r.start) / rate);
        at += double(r.end - r.start) / rate;
    }
    auto map = [&](double t) {
        if (gatedStart.isEmpty())
            return t;
        int i = int(std::upper_bound(gatedStart.begin(), gatedStart.end(), t) - gatedStart.begin()) - 1;
        i = std::clamp(i, 0, int(gatedStart.size()) - 1);
        return originalStart[i] + std::min(t - gatedStart[i], length[i]);
    };
    QVariantList out;
    for (const QVariant &v : segments) {
        QVariantMap s = v.toMap();
        s.insert("start", map(s.value("start").toDouble()));
        s.insert("end", map(s.value("end").toDouble()));
        QVariantList words;
        for (const QVariant &w : s.value("words").toList()) {
            QVariantMap word = w.toMap();
            word.insert("start", map(word.value("start").toDouble()));
            word.insert("end", map(word.value("end").toDouble()));
            words.append(word);
        }
        if (!words.isEmpty())
            s.insert("words", words);
        out.append(s);
    }
    return out;
}

QString speakerName(const QVariantMap &names, const QVariant &speaker)
{
    const QString key = speaker.toString().isEmpty() ? QStringLiteral("1") : speaker.toString();
    const QString name = names.value(key).toString();
    return name.isEmpty() ? QObject::tr("Speaker %1").arg(key) : name;
}

bool fixWordInSegments(QVariantList &segments, int segment, int word, const QString &text)
{
    if (segment < 0 || segment >= segments.size() || text.trimmed().isEmpty())
        return false;
    QVariantMap s = segments[segment].toMap();
    QVariantList words = s.value("words").toList();
    if (!words.isEmpty()) {
        if (word < 0 || word >= words.size())
            return false;
        QVariantMap w = words[word].toMap();
        w.insert("text", text.trimmed());
        w.insert("p", 1.0); // I checked it
        words[word] = w;
        QStringList all;
        for (const QVariant &v : words)
            all.append(v.toMap().value("text").toString());
        s.insert("words", words);
        s.insert("text", all.join(' '));
    } else {
        QStringList all = s.value("text").toString().split(' ', Qt::SkipEmptyParts);
        if (word < 0 || word >= all.size())
            return false;
        all[word] = text.trimmed();
        s.insert("text", all.join(' '));
    }
    segments[segment] = s;
    return true;
}

QString replaceWord(const QString &text, const QString &from, const QString &to)
{
    const QString needle = bare(from);
    if (needle.isEmpty())
        return text;
    const QRegularExpression word("(?<![\\w'])" + QRegularExpression::escape(needle) + "(?![\\w'])",
                                  QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = word.match(text);
    if (!m.hasMatch())
        return text;
    // The replacement brings its own word, without the old one's punctuation
    // (that stays around it in the caption).
    if (bare(to).isEmpty())
        return text;
    QString replacement = to.trimmed();
    replacement.remove(QRegularExpression("[.,!?;:]+$"));
    return text.left(m.capturedStart()) + replacement + text.mid(m.capturedEnd());
}

} // namespace transcript

// ---- TranscriptTools -------------------------------------------------------------

TranscriptTools::TranscriptTools(Transcriber *transcriber, Timeline *timeline, Project *project, QObject *parent)
    : QObject(parent), m_transcriber(transcriber), m_timeline(timeline), m_project(project)
{
    // The preview belongs to the sequence it was found on.
    connect(m_timeline, &Timeline::sequencesChanged, this, &TranscriptTools::clearPreview);
    connect(m_timeline, &Timeline::stateChanged, this, &TranscriptTools::clearPreview);
}

QVariantList TranscriptTools::words() const
{
    return transcript::words(m_transcriber->sequenceTranscript());
}

QVariantList TranscriptTools::find(const QString &phrase) const
{
    return transcript::find(words(), phrase);
}

QVariantList TranscriptTools::searchMedia(const QString &phrase, const QStringList &paths, int limit) const
{
    QVariantList out;
    const QString needle = phrase.simplified();
    if (needle.isEmpty())
        return out;
    for (const QString &path : paths) {
        if (!m_transcriber->hasTranscript(path))
            continue;
        for (const QVariant &segment : m_transcriber->transcriptOf(path)) {
            const QVariantMap map = segment.toMap();
            const QString text = map.value("text").toString().simplified();
            if (!text.contains(needle, Qt::CaseInsensitive))
                continue;
            out.append(QVariantMap{{"path", path}, {"start", map.value("start")}, {"end", map.value("end")},
                                   {"text", text}, {"speaker", map.value("speaker")}});
            if (out.size() >= limit)
                return out;
        }
    }
    return out;
}

QVariantList TranscriptTools::fillerHits(const QStringList &extra) const
{
    return transcript::fillers(words(), extra);
}

QVariantList TranscriptTools::censoredHits(const QStringList &list) const
{
    return transcript::censored(words(), list);
}

QVariantMap TranscriptTools::censorTargets(const QVariantList &hits) const
{
    std::vector<std::pair<qint64, qint64>> ranges;
    ranges.reserve(size_t(hits.size()));
    for (const QVariant &h : hits) {
        const QVariantMap m = h.toMap();
        const qint64 a = m.value("start").toLongLong(), b = m.value("end").toLongLong();
        if (b > a)
            ranges.emplace_back(a, b);
    }
    std::sort(ranges.begin(), ranges.end());
    QVariantList ids, out;
    if (ranges.empty())
        return {};
    // The furthest end up to each range, so a clip finds its first overlap
    // with one binary search.
    std::vector<qint64> reach(ranges.size());
    qint64 far = std::numeric_limits<qint64>::min();
    for (size_t i = 0; i < ranges.size(); ++i)
        reach[i] = far = std::max(far, ranges[i].second);
    const TimelineState &state = m_timeline->state();
    for (const Clip &clip : state.clips) {
        if (clip.video || clip.kind != QLatin1String("media"))
            continue;
        const auto it = std::lower_bound(reach.begin(), reach.end(), clip.start + 1);
        const size_t i = size_t(it - reach.begin());
        bool under = false;
        for (size_t k = i; k < ranges.size() && ranges[k].first < clip.end() && !under; ++k)
            under = ranges[k].second > clip.start;
        if (under)
            ids.append(clip.id);
    }
    for (const auto &r : ranges)
        out.append(QVariant(QVariantList{r.first, r.second}));
    return {{"ids", ids}, {"ranges", out}};
}

int TranscriptTools::importCorrections(const QString &textPath, const QString &mediaPath)
{
    QFile file(textPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    const QStringList corrected = transcript::wordsOfExportedText(QString::fromUtf8(file.readAll()));
    // Where each current word lives: its file, segment and word index.
    struct Where { QString path; int segment; int word; };
    QVector<Where> where;
    QStringList current;
    if (mediaPath.isEmpty()) {
        for (const QVariant &v : words()) {
            const QVariantMap w = v.toMap();
            where.append({w.value("path").toString(), w.value("segment").toInt(), w.value("word").toInt()});
            current.append(w.value("text").toString());
        }
    } else {
        const QVariantList segments = m_transcriber->transcriptOf(mediaPath);
        for (int s = 0; s < segments.size(); ++s) {
            const QVariantList list = Transcriber::wordsOf(segments[s].toMap());
            for (int k = 0; k < list.size(); ++k) {
                where.append({mediaPath, s, k});
                current.append(list[k].toMap().value("text").toString());
            }
        }
    }
    const auto fixes = transcript::spellingFixes(current, corrected);
    if (fixes.isEmpty())
        return 0;
    // Each file's transcript changed once.
    QHash<QString, QVariantList> changed;
    int count = 0;
    for (const auto &fix : fixes) {
        const Where &w = where[fix.first];
        auto it = changed.find(w.path);
        if (it == changed.end())
            it = changed.insert(w.path, m_transcriber->transcriptOf(w.path));
        if (transcript::fixWordInSegments(*it, w.segment, w.word, fix.second))
            ++count;
    }
    for (auto it = changed.cbegin(); it != changed.cend(); ++it)
        m_transcriber->replaceTranscript(it.key(), it.value());
    return count;
}

bool TranscriptTools::exportWordList(const QString &path, const QStringList &list) const
{
    QSaveFile file(path);
    // LF on every system (text mode writes CRLF on Windows): the same file
    // from any of them; the import reads either.
    if (!file.open(QIODevice::WriteOnly))
        return false;
    for (const QString &w : list)
        if (!w.trimmed().isEmpty())
            file.write(w.trimmed().toUtf8() + '\n');
    return file.commit();
}

QStringList TranscriptTools::importWordList(const QString &path) const
{
    QFile file(path);
    QStringList out;
    QSet<QString> seen;
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    // One a line; commas split too, so a pasted list works.
    for (const QString &line : QString::fromUtf8(file.readAll()).split(QRegularExpression("[\\r\\n,]+"), Qt::SkipEmptyParts))
        if (const QString w = line.trimmed(); !w.isEmpty() && out.size() < 5000 && !seen.contains(w.toLower())) {
            seen.insert(w.toLower());
            out.append(w);
        }
    return out;
}

QVariantList TranscriptTools::repeatedTakes(double threshold) const
{
    const qint64 pause = std::llround(m_timeline->state().fps() * 0.6);
    return transcript::repeatedTakes(words(), threshold, 2, pause);
}

QVariantList TranscriptTools::lowConfidence(double threshold) const
{
    return transcript::lowConfidence(words(), threshold);
}

QVariantList TranscriptTools::silences(double thresholdDb, double minSeconds, double padSeconds) const
{
    const SequenceSet scene = m_timeline->scene();
    const TimelineState &state = m_timeline->state();
    const double fps = std::max(1.0, state.fps());
    const silence::Levels levels = silence::measure(scene, 0, state.duration());
    QVariantList out;
    for (const silence::Range &r : silence::silentRanges(levels.rmsDb, 0, thresholdDb, std::llround(minSeconds * fps),
                                                         std::llround(padSeconds * fps)))
        out.append(QVariantMap{{"start", r.start}, {"end", r.end}});
    return out;
}

void TranscriptTools::findSilences(double thresholdDb, double minSeconds, double padSeconds)
{
    if (m_silenceBusy)
        return;
    m_silenceBusy = true;
    m_silenceProgress = 0;
    m_silenceCancel = std::make_shared<std::atomic<bool>>(false);
    emit silenceProgressChanged();
    const SequenceSet scene = m_timeline->scene();
    const TimelineState &state = m_timeline->state();
    const double fps = std::max(1.0, state.fps());
    const qint64 duration = state.duration();
    const auto cancel = m_silenceCancel;
    QPointer<TranscriptTools> self(this);
    (void)QtConcurrent::run([self, cancel, scene, duration, fps, thresholdDb, minSeconds, padSeconds] {
        const silence::Levels levels = silence::measure(scene, 0, duration, [self, cancel](double p) {
            QMetaObject::invokeMethod(qApp, [self, p] {
                if (self && self->m_silenceBusy) {
                    self->m_silenceProgress = p;
                    emit self->silenceProgressChanged();
                }
            }, Qt::QueuedConnection);
            return !cancel->load();
        });
        QVariantList out;
        if (!cancel->load())
            for (const silence::Range &r : silence::silentRanges(levels.rmsDb, 0, thresholdDb, std::llround(minSeconds * fps),
                                                                 std::llround(padSeconds * fps)))
                out.append(QVariantMap{{"start", r.start}, {"end", r.end}});
        QMetaObject::invokeMethod(qApp, [self, cancel, out] {
            if (!self)
                return;
            self->m_silenceBusy = false;
            self->m_silenceProgress = 0;
            emit self->silenceProgressChanged();
            if (!cancel->load())
                emit self->silencesFound(out);
        }, Qt::QueuedConnection);
    });
}

int TranscriptTools::alignScript(const QString &script, int maxChars, bool replaceExisting)
{
    const qint64 pause = std::llround(m_timeline->state().fps());
    const QVariantList captions = transcript::alignScript(words(), script, maxChars, pause);
    if (captions.isEmpty())
        return 0;
    m_timeline->editWith(tr("Align Script"), [&](TimelineState &state) {
        if (replaceExisting)
            while (!state.captions.isEmpty())
                state.removeCaption(state.captions.first().id);
        for (const QVariant &v : captions) {
            const QVariantMap c = v.toMap();
            const qint64 start = c.value("start").toLongLong();
            state.addCaption(start, qMax<qint64>(1, c.value("end").toLongLong() - start), c.value("text").toString());
        }
    });
    return int(captions.size());
}

bool TranscriptTools::cutWords(int from, int to)
{
    const QVariantList all = words();
    if (all.isEmpty() || from < 0 || from >= all.size())
        return false;
    return deleteRanges({transcript::span(all, from, to)}, tr("Cut Words")) > 0;
}

int TranscriptTools::deleteRanges(const QVariantList &ranges, const QString &label)
{
    const int n = m_transcriber->deleteRanges(ranges, label);
    if (n > 0)
        clearPreview();
    return n;
}

bool TranscriptTools::fixWord(int index, const QString &text)
{
    const QVariantList all = words();
    if (index < 0 || index >= all.size() || text.trimmed().isEmpty())
        return false;
    const QVariantMap word = all[index].toMap();
    const QString path = word.value("path").toString();
    QVariantList segments = m_transcriber->transcriptOf(path);
    const QString old = word.value("text").toString();
    if (!transcript::fixWordInSegments(segments, word.value("segment").toInt(), word.value("word").toInt(), text))
        return false;
    m_transcriber->replaceTranscript(path, segments);
    // Captions made from it say the same word at the same time: fix them
    // too, as one undo step.
    const qint64 a = word.value("start").toLongLong(), b = word.value("end").toLongLong();
    m_timeline->editWith(tr("Fix Word"), [&](TimelineState &state) {
        for (Caption &c : state.captions)
            if (c.start < b && c.end() > a) {
                c.text = transcript::replaceWord(c.text, old, text);
                // Word timings riding on the caption keep their times.
                QJsonArray timed = c.words;
                for (int i = 0; i < timed.size(); ++i) {
                    QJsonObject w = timed[i].toObject();
                    if (qint64(w.value("start").toDouble()) + c.start < b && qint64(w.value("end").toDouble()) + c.start > a) {
                        w.insert("text", text.trimmed());
                        timed[i] = w;
                    }
                }
                c.words = timed;
            }
    });
    return true;
}

QVariantMap TranscriptTools::speakerNames() const
{
    return m_project ? m_project->settings().value("speakerNames").toMap() : QVariantMap();
}

QString TranscriptTools::speakerName(const QVariant &speaker) const
{
    return transcript::speakerName(speakerNames(), speaker);
}

bool TranscriptTools::renameSpeaker(const QVariant &speaker, const QString &name)
{
    if (!m_project)
        return false;
    QVariantMap names = speakerNames();
    const QString key = speaker.toString().isEmpty() ? QStringLiteral("1") : speaker.toString();
    if (name.trimmed().isEmpty())
        names.remove(key);
    else
        names.insert(key, name.trimmed().left(60));
    m_project->setSettings({{"speakerNames", names}});
    emit speakersChanged();
    return true;
}

int TranscriptTools::transcribeScope(const QString &scope, int bin, const QVariantMap &options)
{
    QStringList paths;
    const TimelineState &state = m_timeline->state();
    auto add = [&](const QString &path) {
        if (!path.isEmpty() && !path.contains("://") && !paths.contains(path) && !m_transcriber->hasTranscript(path))
            paths.append(path);
    };
    if (scope == "selection") {
        for (const QVariant &id : m_timeline->selection())
            if (const Clip *c = state.find(id.toInt()))
                add(c->path);
    } else if (scope == "inout") {
        const qint64 in = state.inPoint >= 0 ? state.inPoint : 0;
        const qint64 out = state.outPoint >= 0 ? state.outPoint : state.duration();
        for (const Clip &c : state.clips)
            if (!c.video && c.start < out && c.end() > in)
                add(c.path);
    } else if (scope == "bin" && m_timeline->pool()) {
        MediaPool *pool = m_timeline->pool();
        for (const QString &path : pool->paths())
            if (pool->isInside(pool->binOf(path), bin))
                add(path);
    } else if (options.isEmpty()) {
        return m_transcriber->transcribeSequence();
    } else {
        paths = m_transcriber->sequencePathsWithout();
    }
    if (options.isEmpty())
        m_transcriber->transcribe(paths);
    else
        m_transcriber->transcribeWith(paths, options);
    return int(paths.size());
}

void TranscriptTools::setPreview(const QVariantList &ranges, const QString &kind)
{
    m_preview = ranges;
    m_previewKind = kind;
    emit previewChanged();
}

int TranscriptTools::applyPreview()
{
    if (m_preview.isEmpty())
        return 0;
    const QString label = m_previewKind == "silence" ? tr("Remove Silences")
                        : m_previewKind == "takes" ? tr("Remove Repeated Takes")
                        : m_previewKind == "fillers" ? tr("Delete Filler Words") : tr("Delete Ranges");
    return deleteRanges(m_preview, label);
}

QStringList TranscriptTools::speakers() const
{
    QStringList out;
    for (const QVariant &v : m_transcriber->sequenceTranscript()) {
        const QString key = v.toMap().value("speaker").toString().isEmpty() ? QStringLiteral("1") : v.toMap().value("speaker").toString();
        if (!out.contains(key))
            out.append(key);
    }
    return out;
}

int TranscriptTools::deleteSpeaker(const QVariant &speaker)
{
    const QString key = speaker.toString().isEmpty() ? QStringLiteral("1") : speaker.toString();
    QVariantList ranges;
    for (const QVariant &v : m_transcriber->sequenceTranscript()) {
        const QVariantMap line = v.toMap();
        const QString who = line.value("speaker").toString().isEmpty() ? QStringLiteral("1") : line.value("speaker").toString();
        if (who != key)
            continue;
        // Touching lines become one range, so the cut is one stretch.
        const qint64 start = line.value("start").toLongLong(), end = line.value("end").toLongLong();
        if (!ranges.isEmpty() && ranges.last().toMap().value("end").toLongLong() >= start) {
            QVariantMap last = ranges.last().toMap();
            last["end"] = std::max(end, last.value("end").toLongLong());
            ranges.last() = last;
        } else if (end > start) {
            ranges.append(QVariantMap{{"start", start}, {"end", end}});
        }
    }
    if (ranges.isEmpty())
        return 0;
    return deleteRanges(ranges, tr("Delete %1").arg(speakerName(key)));
}

int TranscriptTools::replaceWords(const QString &find, const QString &replace, bool caseSensitive)
{
    static const QRegularExpression edge(QStringLiteral("^[^\\w']+|[^\\w']+$"));
    const QString needle = QString(find).remove(edge);
    if (needle.isEmpty() || replace.trimmed().isEmpty())
        return 0;
    const Qt::CaseSensitivity cs = caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    // Each file's transcript edited once, every hit in it.
    QHash<QString, QVariantList> files;
    QVector<std::pair<qint64, qint64>> spans;
    QStringList olds;
    int count = 0;
    for (const QVariant &v : words()) {
        const QVariantMap w = v.toMap();
        const QString text = w.value("text").toString();
        const QString bare = QString(text).trimmed().remove(edge);
        if (bare.compare(needle, cs) != 0)
            continue;
        const QString path = w.value("path").toString();
        if (!files.contains(path))
            files.insert(path, m_transcriber->transcriptOf(path));
        // The word's own punctuation stays around the new text.
        QString next = text.trimmed();
        next.replace(next.indexOf(bare), bare.size(), replace.trimmed());
        if (transcript::fixWordInSegments(files[path], w.value("segment").toInt(), w.value("word").toInt(), next)) {
            ++count;
            spans.append({w.value("start").toLongLong(), w.value("end").toLongLong()});
            olds.append(text.trimmed());
        }
    }
    if (count == 0)
        return 0;
    for (auto it = files.begin(); it != files.end(); ++it)
        m_transcriber->replaceTranscript(it.key(), it.value());
    m_timeline->editWith(tr("Replace in Transcript"), [&](TimelineState &state) {
        for (Caption &c : state.captions)
            for (int i = 0; i < spans.size(); ++i)
                if (c.start < spans[i].second && c.end() > spans[i].first)
                    c.text = transcript::replaceWord(c.text, olds[i], QString(olds[i]).replace(QString(olds[i]).remove(edge), replace.trimmed()));
    });
    return count;
}

QString TranscriptTools::transcriptText(const QString &format) const
{
    const QVariantList lines = m_transcriber->sequenceTranscript();
    const QString kind = format.toLower();
    const double fps = std::max(1.0, m_timeline->state().fps());
    auto clock = [fps](qint64 frame, bool srt) {
        const qint64 ms = qint64(std::llround(frame / fps * 1000));
        return QString("%1:%2:%3%4%5").arg(ms / 3'600'000, 2, 10, QChar('0')).arg(ms / 60'000 % 60, 2, 10, QChar('0'))
            .arg(ms / 1000 % 60, 2, 10, QChar('0')).arg(srt ? QChar(',') : QChar('.')).arg(ms % 1000, 3, 10, QChar('0'));
    };
    QString out;
    if (kind == "csv")
        out += QStringLiteral("Speaker,Start,End,Text\n");
    int index = 1;
    for (const QVariant &v : lines) {
        const QVariantMap line = v.toMap();
        const qint64 start = line.value("start").toLongLong(), end = line.value("end").toLongLong();
        const QString text = line.value("text").toString().simplified();
        const QString who = speakerName(line.value("speaker"));
        if (kind == "csv") {
            out += u'"' + QString(who).replace('"', QLatin1String("\"\"")) + QStringLiteral("\",") + clock(start, false) + u',' + clock(end, false)
                   + QStringLiteral(",\"") + QString(text).replace('"', QLatin1String("\"\"")) + QStringLiteral("\"\n");
        } else if (kind == "srt") {
            out += QString("%1\n%2 --> %3\n%4\n\n").arg(index++).arg(clock(start, true), clock(end, true), text);
        } else {
            out += who + QStringLiteral("  ") + clock(start, false) + u'\n' + text + QStringLiteral("\n\n");
        }
    }
    return out;
}

bool TranscriptTools::exportTranscript(const QString &path, const QString &format) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(transcriptText(format).toUtf8());
    return file.commit();
}
