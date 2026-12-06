#include "imageseq.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace imageseq {

namespace {

const QStringList &stillSuffixes()
{
    // GIF is left out: one file is already an animation.
    static const QStringList list{"png", "jpg", "jpeg", "tif", "tiff", "bmp", "webp", "exr", "dpx", "tga", "jp2", "psd", "dng"};
    return list;
}

// "%04d" or "%d" in a file name, split around it.
const QRegularExpression &patternToken()
{
    static const QRegularExpression re(QStringLiteral("^(.*)%(0(\\d+))?d(.*)$"));
    return re;
}

// The last run of digits right before the extension.
const QRegularExpression &numberedName()
{
    static const QRegularExpression re(QStringLiteral("^(.*?)(\\d+)(\\.[^.]+)$"));
    return re;
}

QRegularExpression matcher(const QString &prefix, int width, const QString &suffix)
{
    const QString digits = width > 0 ? QStringLiteral("(\\d{%1,})").arg(width) : QStringLiteral("(0|[1-9]\\d*)");
    return QRegularExpression("^" + QRegularExpression::escape(prefix) + digits + QRegularExpression::escape(suffix) + "$");
}

struct Cached {
    QDateTime modified;
    std::shared_ptr<const Run> run;
    qint64 checkedMs = 0; // when the folder's time was last looked at
};
QMutex mutex;
QHash<QString, Cached> cache;
QHash<QString, QPair<int, int>> rates;

}

QString Run::fileFor(qint64 index) const
{
    if (files.isEmpty())
        return {};
    const qint64 number = qBound(qint64(first), first + index, qint64(last));
    auto it = files.upperBound(int(number));
    if (it != files.begin())
        --it;
    return it.value();
}

bool isPattern(const QString &path)
{
    // Only names with a %d token can be patterns: the rest skip the regex
    // and the stat (this runs for every decoder and probe).
    if (!path.contains(u'%'))
        return false;
    const QString name = QFileInfo(path).fileName();
    return patternToken().match(name).hasMatch() && !QFileInfo::exists(path);
}

namespace {
// What group() remembers across its files: each folder's listing, and the
// pattern found for each kind of name (folder, prefix, suffix, digit width,
// padding), so N stills of one run cost one listing and one match pass,
// not N of each.
struct GroupMemo {
    QHash<QString, QStringList> listings;
    QHash<QString, QString> patterns;
};

QString patternIn(const QString &file, GroupMemo *memo)
{
    const QFileInfo info(file);
    if (!stillSuffixes().contains(info.suffix().toLower()))
        return {};
    const QRegularExpressionMatch m = numberedName().match(info.fileName());
    if (!m.hasMatch() || m.captured(1).contains('%'))
        return {};
    const QString prefix = m.captured(1), digits = m.captured(2), suffix = m.captured(3);
    const QString folder = info.absolutePath();
    const QString kind = folder + u'\n' + prefix + u'\n' + suffix + u'\n' + QString::number(digits.size())
                         + (digits.size() > 1 && digits.startsWith('0') ? u'0' : u'-');
    if (memo)
        if (const auto it = memo->patterns.constFind(kind); it != memo->patterns.constEnd())
            return *it;
    const QRegularExpression any = matcher(prefix, 1, suffix);
    QStringList others;
    QStringList names;
    if (memo && memo->listings.contains(folder)) {
        names = memo->listings.value(folder);
    } else {
        names = info.dir().entryList(QDir::Files | QDir::Readable);
        if (memo)
            memo->listings.insert(folder, names);
    }
    for (const QString &name : names)
        if (const QRegularExpressionMatch o = any.match(name); o.hasMatch())
            others.append(o.captured(1));
    if (others.size() < 2) {
        if (memo)
            memo->patterns.insert(kind, QString());
        return {};
    }
    // Zero padding when the name has it, or when every number shares its
    // width; plain %d when the widths grow (1, 2 ... 10).
    int width = 0;
    if (digits.size() > 1 && digits.startsWith('0'))
        width = int(digits.size());
    else if (std::all_of(others.begin(), others.end(), [&](const QString &d) { return d.size() == digits.size(); }) && digits.size() > 1)
        width = int(digits.size());
    const QString token = width ? QLatin1String("%0") + QString::number(width) + QLatin1Char('d') : QStringLiteral("%d");
    const QString pattern = info.dir().absoluteFilePath(prefix + token + suffix);
    const QString found = scan(pattern)->files.size() >= 2 ? pattern : QString();
    if (memo)
        memo->patterns.insert(kind, found);
    return found;
}
}

QString patternFor(const QString &file)
{
    return patternIn(file, nullptr);
}

bool matches(const QString &pattern, const QString &fileName)
{
    const QRegularExpressionMatch m = patternToken().match(QFileInfo(pattern).fileName());
    return m.hasMatch() && matcher(m.captured(1), m.captured(3).toInt(), m.captured(4)).match(fileName).hasMatch();
}

std::shared_ptr<const Run> scan(const QString &pattern)
{
    const QFileInfo info(pattern);
    // Within half a second of the last look the run is taken as it was
    // (every decoder made for a sequence asked, a folder stat each).
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        QMutexLocker lock(&mutex);
        const auto it = cache.constFind(pattern);
        if (it != cache.constEnd() && now - it->checkedMs < 500)
            return it->run;
    }
    const QDateTime modified = QFileInfo(info.absolutePath()).lastModified();
    {
        QMutexLocker lock(&mutex);
        const auto it = cache.find(pattern);
        if (it != cache.end() && it->modified == modified) {
            it->checkedMs = now;
            return it->run;
        }
    }
    auto run = std::make_shared<Run>();
    run->pattern = pattern;
    const QRegularExpressionMatch m = patternToken().match(info.fileName());
    if (m.hasMatch()) {
        const int width = m.captured(3).toInt();
        const QRegularExpression re = matcher(m.captured(1), width, m.captured(4));
        const QDir dir = info.dir();
        const QStringList names = dir.entryList(QDir::Files | QDir::Readable);
        for (const QString &name : names) {
            const QRegularExpressionMatch n = re.match(name);
            if (!n.hasMatch())
                continue;
            const QString digits = n.captured(1);
            if (width && digits.size() > width && digits.startsWith('0'))
                continue;
            bool ok = false;
            const int number = digits.toInt(&ok);
            if (ok)
                run->files.insert(number, dir.absoluteFilePath(name));
        }
        if (!run->files.isEmpty()) {
            run->first = run->files.firstKey();
            run->last = run->files.lastKey();
        }
    }
    QMutexLocker lock(&mutex);
    cache.insert(pattern, {modified, run, now});
    return run;
}

QStringList group(const QStringList &files)
{
    QStringList out;
    QSet<QString> seen;
    GroupMemo memo;
    for (const QString &file : files) {
        const QString pattern = patternIn(file, &memo);
        const QString key = pattern.isEmpty() ? file : pattern;
        if (seen.contains(key))
            continue;
        seen.insert(key);
        out.append(key);
    }
    return out;
}

QHash<QString, QString> patternsFor(const QStringList &files)
{
    QHash<QString, QString> out;
    GroupMemo memo;
    for (const QString &file : files)
        out.insert(file, patternIn(file, &memo));
    return out;
}

void rememberRate(const QString &pattern, int num, int den)
{
    QMutexLocker lock(&mutex);
    if (num > 0 && den > 0)
        rates.insert(pattern, {num, den});
}

double rate(const QString &pattern, double fallback)
{
    QMutexLocker lock(&mutex);
    const auto it = rates.constFind(pattern);
    return it == rates.constEnd() ? fallback : double(it->first) / it->second;
}

}
