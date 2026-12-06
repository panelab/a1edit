#include "cards.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QXmlStreamReader>

namespace cards {

namespace {

// Case varies between cameras and file systems (FAT shows what it stored).
QString child(const QString &folder, const QString &name)
{
    const QDir dir(folder);
    if (dir.exists(name))
        return dir.filePath(name);
    for (const QString &entry : dir.entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot))
        if (entry.compare(name, Qt::CaseInsensitive) == 0)
            return dir.filePath(entry);
    return {};
}

QString path(const QString &root, const QStringList &parts)
{
    QString at = root;
    for (const QString &part : parts) {
        at = child(at, part);
        if (at.isEmpty())
            return {};
    }
    return at;
}

QStringList files(const QString &folder, const QString &suffix)
{
    QStringList out;
    if (folder.isEmpty())
        return out;
    const QDir dir(folder);
    for (const QString &name : dir.entryList(QDir::Files | QDir::Readable, QDir::Name))
        if (QFileInfo(name).suffix().compare(suffix, Qt::CaseInsensitive) == 0)
            out.append(dir.filePath(name));
    return out;
}

bool isP2(const QString &root)
{
    return !path(root, {"CONTENTS", "CLIP"}).isEmpty() && !path(root, {"CONTENTS", "VIDEO"}).isEmpty();
}

QString xdcamClips(const QString &root)
{
    // Professional Disc and SxS cards in XAVC-I / XDCAM HD mode.
    if (const QString clips = path(root, {"XDROOT", "Clip"}); !clips.isEmpty())
        return clips;
    const QString clips = path(root, {"Clip"});
    if (!clips.isEmpty() && (!child(root, "MEDIAPRO.XML").isEmpty() || !child(root, "DISCMETA.XML").isEmpty()))
        return clips;
    return {};
}

bool hasLayout(const QString &root)
{
    return isP2(root) || !xdcamClips(root).isEmpty() || !path(root, {"BPAV", "CLPR"}).isEmpty()
        || !path(root, {"PRIVATE", "M4ROOT", "CLIP"}).isEmpty() || !path(root, {"PRIVATE", "AVCHD", "BDMV", "STREAM"}).isEmpty();
}

struct P2Xml {
    QString id, previous, next;
};

P2Xml readP2Xml(const QString &file)
{
    P2Xml out;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    QXmlStreamReader xml(&f);
    QStringList stack;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            stack.append(xml.name().toString());
            if (xml.name() == QLatin1String("GlobalClipID")) {
                const QString id = xml.readElementText().trimmed();
                stack.removeLast();
                if (stack.size() >= 1 && stack.last() == "ClipContent" && out.id.isEmpty())
                    out.id = id;
                else if (stack.contains("Connection") && stack.last() == "Previous")
                    out.previous = id;
                else if (stack.contains("Connection") && stack.last() == "Next")
                    out.next = id;
            }
        } else if (xml.isEndElement() && !stack.isEmpty()) {
            stack.removeLast();
        }
    }
    return out;
}

void scanP2(const QString &root, QVector<Clip> *out)
{
    const QString clipFolder = path(root, {"CONTENTS", "CLIP"});
    const QString videoFolder = path(root, {"CONTENTS", "VIDEO"});
    const QString audioFolder = path(root, {"CONTENTS", "AUDIO"});
    struct Part {
        QString name, video, previous, next;
        QStringList audio;
    };
    QHash<QString, Part> byId;
    QStringList order; // ids, in clip-name order
    // Audio files by clip name: <clip>NN.MXF, already in channel order.
    QHash<QString, QStringList> audioOf;
    for (const QString &audio : files(audioFolder, "MXF")) {
        const QString base = QFileInfo(audio).completeBaseName();
        if (base.size() > 2 && base.at(base.size() - 1).isDigit() && base.at(base.size() - 2).isDigit())
            audioOf[base.left(base.size() - 2).toUpper()].append(audio);
    }
    for (const QString &xmlFile : files(clipFolder, "XML")) {
        const QString name = QFileInfo(xmlFile).completeBaseName();
        Part part;
        part.name = name;
        part.video = child(videoFolder, name + ".MXF");
        if (part.video.isEmpty())
            continue; // an audio-only or broken clip: nothing to show
        part.audio = audioOf.value(name.toUpper());
        const P2Xml xml = readP2Xml(xmlFile);
        part.previous = xml.previous;
        part.next = xml.next;
        const QString id = xml.id.isEmpty() ? name : xml.id;
        byId.insert(id, part);
        order.append(id);
    }
    for (const QString &id : order) {
        const Part &first = byId[id];
        // A span whose previous part is on this card is picked up from there.
        if (!first.previous.isEmpty() && byId.contains(first.previous))
            continue;
        Clip clip;
        clip.name = first.name;
        clip.kind = "p2";
        QString at = id;
        QSet<QString> seen;
        while (byId.contains(at) && !seen.contains(at)) {
            seen.insert(at);
            const Part &part = byId[at];
            clip.video.append(part.video);
            for (int c = 0; c < part.audio.size(); ++c) {
                if (clip.audio.size() <= c)
                    clip.audio.append(QStringList{});
                clip.audio[c].append(part.audio[c]);
            }
            at = part.next;
        }
        // Channels some span lacks can't line up: keep the ones every span has.
        while (!clip.audio.isEmpty() && clip.audio.last().size() != clip.video.size())
            clip.audio.removeLast();
        out->append(clip);
    }
}

void addFiles(const QStringList &list, const QString &kind, QVector<Clip> *out)
{
    for (const QString &file : list) {
        Clip clip;
        clip.name = QFileInfo(file).completeBaseName();
        clip.kind = kind;
        clip.video = {file};
        out->append(clip);
    }
}

} // namespace

QString cardRoot(const QString &folder)
{
    const QFileInfo info(folder);
    if (!info.isDir())
        return {};
    const QString at = info.absoluteFilePath();
    if (hasLayout(at))
        return at;
    // The card's own top folder, picked instead of the card.
    static const QStringList tops = {"CONTENTS", "XDROOT", "BPAV", "PRIVATE"};
    for (const QString &top : tops)
        if (info.fileName().compare(top, Qt::CaseInsensitive) == 0) {
            const QString parent = info.absoluteDir().absolutePath();
            if (hasLayout(parent))
                return parent;
        }
    return {};
}

QVector<Clip> scan(const QString &root)
{
    QVector<Clip> out;
    if (isP2(root))
        scanP2(root, &out);
    addFiles(files(xdcamClips(root), "MXF"), "xdcam", &out);
    // XDCAM EX: one folder per clip, the MP4 inside named after it.
    if (const QString clpr = path(root, {"BPAV", "CLPR"}); !clpr.isEmpty())
        for (const QString &name : QDir(clpr).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            addFiles(files(QDir(clpr).filePath(name), "MP4"), "xdcamEx", &out);
    addFiles(files(path(root, {"PRIVATE", "M4ROOT", "CLIP"}), "MP4"), "xavc", &out);
    addFiles(files(path(root, {"PRIVATE", "AVCHD", "BDMV", "STREAM"}), "MTS"), "avchd", &out);
    return out;
}

QStringList joinArguments(const Clip &clip, const QString &output, const QString &listFolder)
{
    if (clip.video.isEmpty())
        return {};
    QStringList args{"-hide_banner", "-loglevel", "error", "-y"};
    int inputs = 0;
    auto input = [&](const QStringList &spans, const QString &tag) {
        if (spans.size() == 1) {
            args << "-i" << spans.first();
        } else {
            const QString list = QDir(listFolder).filePath(clip.name + "_" + tag + ".txt");
            QFile f(list);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                return false;
            for (const QString &span : spans)
                f.write("file '" + QString(span).replace('\'', "'\\''").toUtf8() + "'\n");
            args << "-f" << "concat" << "-safe" << "0" << "-i" << list;
        }
        ++inputs;
        return true;
    };
    if (!input(clip.video, "v"))
        return {};
    for (int c = 0; c < clip.audio.size(); ++c)
        if (!input(clip.audio[c], QString("a%1").arg(c)))
            return {};
    args << "-map" << "0:v:0";
    for (int i = 1; i < inputs; ++i)
        args << "-map" << QString("%1:a:0").arg(i);
    // The timecode and reel name come from the first span.
    args << "-map_metadata" << "0" << "-c" << "copy" << "-f" << "mov" << output;
    return args;
}

} // namespace cards
