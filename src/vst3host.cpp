#include "vst3host.h"
#include "vst3processor.h"

#include "audiorack.h"
#include "effects.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QProcess>
#include <QMutex>
#include <algorithm>
#include <cmath>
#include <vector>

namespace vst3 {

namespace {

QMutex &storeMutex()
{
    static QMutex m;
    return m;
}

QHash<QString, Plugin> &pluginStore()
{
    static QHash<QString, Plugin> s;
    return s;
}

QVector<Failure> &failureStore()
{
    static QVector<Failure> f;
    return f;
}

// Native modules can crash or hang in a static initializer, even before
// GetPluginFactory runs. Probe one binary per child and bound the wait.
QString probeFailure(const QString &binary)
{
    QProcess probe;
    probe.setStandardOutputFile(QProcess::nullDevice());
    probe.setStandardErrorFile(QProcess::nullDevice());
    probe.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--probe-vst3"), binary});
    if (!probe.waitForStarted(5000))
        return QObject::tr("Could not start the VST3 scanner.");
    if (!probe.waitForFinished(10000)) {
        probe.kill();
        probe.waitForFinished();
        return QObject::tr("VST3 scan timed out.");
    }
    if (probe.exitStatus() == QProcess::CrashExit)
        return QObject::tr("Plug-in crashed during scanning.");
    if (probe.exitCode() != 0)
        return QObject::tr("Could not load the VST3 binary or find GetPluginFactory.");
    return {};
}

QString findBundleBinary(const QString &bundlePath)
{
#if defined(Q_OS_MACOS)
    const QString macDir = bundlePath + QStringLiteral("/Contents/MacOS");
    const QFileInfoList entries = QDir(macDir).entryInfoList(QDir::Files);
    if (!entries.isEmpty())
        return entries.first().absoluteFilePath();
#elif defined(Q_OS_WIN)
    const QString winDir = bundlePath + QStringLiteral("/Contents/x86_64-win");
    const QFileInfoList entries = QDir(winDir).entryInfoList({"*.vst3", "*.dll"}, QDir::Files);
    if (!entries.isEmpty())
        return entries.first().absoluteFilePath();
#else
    for (const char *sub : {"/Contents/x86_64-linux", "/Contents/aarch64-linux"}) {
        const QFileInfoList entries = QDir(bundlePath + QLatin1String(sub)).entryInfoList({"*.so"}, QDir::Files);
        if (!entries.isEmpty())
            return entries.first().absoluteFilePath();
    }
#endif
    return {};
}

// AudioNode for a hosted VST3 audio effect: supports mono/stereo processing,
// bypass, wet/dry mix, gain, delay with latency compensation, and safe passthrough
// when the plug-in is missing on another machine (#108).
class Vst3Node final : public AudioNode {
public:
    explicit Vst3Node(Plugin info) : m_info(std::move(info)), m_processor(m_info) {}

    void process(const Effect &e, double time, float *samples, int frames, int rate) override
    {
        if (!samples || frames <= 0 || rate <= 0)
            return;
        if (e.param(QStringLiteral("bypass"), time) >= 0.5)
            return;
        const double gainDb = e.param(QStringLiteral("gain"), time);
        const float gain = float(std::pow(10.0, gainDb / 20.0));
        const float mix = float(std::clamp(e.param(QStringLiteral("mix"), time) / 100.0, 0.0, 1.0));
        const double delayMs = std::clamp(e.param(QStringLiteral("delay"), time), 0.0, 500.0);
        const int delayFrames = int(std::lround(delayMs * rate / 1000.0));
        const float *wet = samples;
        int latency = m_info.latencySamples;
        if (!m_info.binary.isEmpty()) {
            m_processed.resize(size_t(frames) * 2);
            if (!m_processor.render(samples, m_processed.data(), frames, rate)) {
                m_lastLatency = 0;
                return;
            }
            wet = m_processed.data();
            latency = m_processor.latency();
        }
        m_lastLatency = latency + delayFrames;

        if (delayFrames > 0) {
            const size_t need = size_t(delayFrames + 1) * 2;
            if (m_delayBuf.size() < need) {
                m_delayBuf.assign(need, 0.0f);
                m_writePos = 0;
            }
            const size_t ringFrames = m_delayBuf.size() / 2;
            for (int i = 0; i < frames; ++i) {
                const float dryL = samples[i * 2];
                const float dryR = samples[i * 2 + 1];
                const size_t readPos = (m_writePos + ringFrames - size_t(delayFrames)) % ringFrames;
                const float wetL = m_delayBuf[readPos * 2] * gain;
                const float wetR = m_delayBuf[readPos * 2 + 1] * gain;
                m_delayBuf[m_writePos * 2] = wet[i * 2];
                m_delayBuf[m_writePos * 2 + 1] = wet[i * 2 + 1];
                m_writePos = (m_writePos + 1) % ringFrames;
                samples[i * 2] = dryL * (1.0f - mix) + wetL * mix;
                samples[i * 2 + 1] = dryR * (1.0f - mix) + wetR * mix;
            }
        } else {
            for (int i = 0; i < frames * 2; ++i)
                samples[i] = samples[i] * (1.f - mix) + wet[i] * gain * mix;
        }
    }

    void reset() override
    {
        m_processor.reset();
        std::fill(m_delayBuf.begin(), m_delayBuf.end(), 0.0f);
        m_writePos = 0;
    }

    int latency() const override { return m_lastLatency; }

private:
    Plugin m_info;
    Processor m_processor;
    std::vector<float> m_delayBuf, m_processed;
    size_t m_writePos = 0;
    int m_lastLatency = 0;
};

} // namespace

QStringList folders(const QStringList &extra)
{
    QStringList list;
    auto add = [&](const QString &dir) {
        const QString clean = QDir::cleanPath(dir);
        if (!clean.isEmpty() && QFileInfo(clean).isDir() && !list.contains(clean))
            list.append(clean);
    };
    for (const QString &d : extra)
        add(d);
    for (const QString &d : qEnvironmentVariable("VST3_PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        add(d);
#if defined(Q_OS_MACOS)
    add(QDir::homePath() + QStringLiteral("/Library/Audio/Plug-Ins/VST3"));
    add(QStringLiteral("/Library/Audio/Plug-Ins/VST3"));
#elif defined(Q_OS_WIN)
    add(qEnvironmentVariable("COMMONPROGRAMFILES") + QStringLiteral("/VST3"));
#else
    add(QDir::homePath() + QStringLiteral("/.vst3"));
    add(QStringLiteral("/usr/local/lib/vst3"));
    add(QStringLiteral("/usr/lib/vst3"));
#endif
    return list;
}

QVector<EffectDef> scan(const QStringList &dirs, QVector<Plugin> *found)
{
    QVector<EffectDef> defs;
    QVector<Failure> newFailures;
    QSet<QString> seenCids, seenBundles;
    QHash<QString, Plugin> scanned;

    for (const QString &root : dirs) {
        if (!QFileInfo(root).isDir())
            continue;
        QDirIterator it(root, {"*.vst3"}, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        bool direct = root.endsWith(QStringLiteral(".vst3"), Qt::CaseInsensitive);
        while (direct || it.hasNext()) {
            const QString bundlePath = QDir::cleanPath(direct ? root : it.next());
            direct = false;
            if (seenBundles.contains(bundlePath))
                continue;
            seenBundles.insert(bundlePath);
            const QFileInfo fi(bundlePath);
            // Windows bundles contain a second .vst3 file inside Contents.
            if (bundlePath.contains(QStringLiteral(".vst3/Contents/"), Qt::CaseInsensitive))
                continue;
            if (!fi.isDir()) {
                newFailures.append({bundlePath, QObject::tr("Not a valid VST3 bundle directory.")});
                continue;
            }
            const QString infoPath = bundlePath + QStringLiteral("/Contents/Resources/moduleinfo.json");
            const QString binPath = findBundleBinary(bundlePath);
            QFile infoFile(infoPath);
            if (!infoFile.exists()) {
                // Probe binary GetPluginFactory entrypoint safely if moduleinfo.json is absent.
                if (binPath.isEmpty()) {
                    newFailures.append({bundlePath, QObject::tr("Missing moduleinfo.json and native VST3 binary.")});
                    continue;
                }
                if (const QString failure = probeFailure(binPath); !failure.isEmpty()) {
                    newFailures.append({bundlePath, failure});
                    continue;
                }
                Plugin p;
                p.bundle = bundlePath;
                p.binary = binPath;
                p.useFirstClass = true;
                p.name = fi.completeBaseName();
                p.vendor = QObject::tr("VST3");
                p.cid = QString::fromLatin1(QCryptographicHash::hash(bundlePath.toUtf8(), QCryptographicHash::Md5).toHex());
                p.subCategory = QStringLiteral("Fx");
                if (!seenCids.contains(p.cid)) {
                    seenCids.insert(p.cid);
                    if (found) found->append(p);
                    scanned.insert(QStringLiteral("vst3:") + p.cid, p);
                    EffectDef def;
                    def.type = QStringLiteral("vst3:") + p.cid;
                    def.name = p.name;
                    def.category = QStringLiteral("Audio Effects/Plugins/VST3/%1").arg(p.vendor);
                    def.video = false;
                    def.params = {
                        {"gain", QObject::tr("Gain"), 0.0, -48.0, 24.0, 0.1, 1, QStringLiteral(" dB")},
                        {"delay", QObject::tr("Delay"), 0.0, 0.0, 500.0, 0.5, 1, QStringLiteral(" ms")},
                        {"mix", QObject::tr("Mix"), 100.0, 0.0, 100.0, 1.0, 0, QStringLiteral(" %")},
                        {"bypass", QObject::tr("Bypass"), 0.0, 0.0, 1.0, 1.0, 0, QString(), {}, false}
                    };
                    defs.append(std::move(def));
                }
                continue;
            }
            if (!infoFile.open(QIODevice::ReadOnly)) {
                newFailures.append({bundlePath, QObject::tr("Could not read moduleinfo.json.")});
                continue;
            }
            QJsonParseError parseErr;
            const QJsonDocument doc = QJsonDocument::fromJson(infoFile.readAll(), &parseErr);
            if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
                newFailures.append({bundlePath, QObject::tr("Invalid moduleinfo.json: %1").arg(parseErr.errorString())});
                continue;
            }
            const QJsonObject rootObj = doc.object();
            const QString factoryVendor = rootObj.value("Factory Info").toObject().value("Vendor").toString();
            const QJsonArray classes = rootObj.value("Classes").toArray();
            if (classes.isEmpty()) {
                newFailures.append({bundlePath, QObject::tr("No VST3 classes declared in moduleinfo.json.")});
                continue;
            }
            // Validate native binary symbol if a binary exists inside the bundle.
            if (!binPath.isEmpty()) {
                if (const QString failure = probeFailure(binPath); !failure.isEmpty()) {
                    newFailures.append({bundlePath, failure});
                    continue;
                }
            }
            for (const QJsonValue &cv : classes) {
                const QJsonObject cls = cv.toObject();
                if (cls.value("Category").toString() != QLatin1String("Audio Module Class"))
                    continue;
                QStringList subs;
                for (const QJsonValue &sv : cls.value("Sub Categories").toArray())
                    subs.append(sv.toString());
                // Exclude instruments and MIDI-only modules (#108).
                const bool isFx = subs.isEmpty() || std::any_of(subs.cbegin(), subs.cend(), [](const QString &s) {
                    return s.startsWith(QLatin1String("Fx"), Qt::CaseInsensitive);
                });
                const bool isInstrument = std::any_of(subs.cbegin(), subs.cend(), [](const QString &s) {
                    return s.contains(QLatin1String("Instrument"), Qt::CaseInsensitive)
                           || s.contains(QLatin1String("Synth"), Qt::CaseInsensitive);
                });
                if (!isFx || isInstrument)
                    continue;
                const QString cid = cls.value("CID").toString().trimmed();
                const QString name = cls.value("Name").toString().trimmed();
                if (cid.isEmpty() || name.isEmpty() || seenCids.contains(cid))
                    continue;
                seenCids.insert(cid);
                Plugin p;
                p.bundle = bundlePath;
                p.binary = binPath;
                p.cid = cid;
                p.name = name;
                p.vendor = cls.value("Vendor").toString(factoryVendor);
                if (p.vendor.isEmpty())
                    p.vendor = QObject::tr("Unknown");
                p.version = cls.value("Version").toString();
                p.subCategory = subs.join(QStringLiteral(" | "));
                p.latencySamples = cls.value("Latency").toInt(0);
                if (found)
                    found->append(p);
                const QString type = QStringLiteral("vst3:") + cid;
                scanned.insert(type, p);
                EffectDef def;
                def.type = type;
                def.name = p.name;
                def.category = QStringLiteral("Audio Effects/Plugins/VST3/%1").arg(p.vendor);
                def.video = false;
                def.params = {
                    {"gain", QObject::tr("Gain"), 0.0, -48.0, 24.0, 0.1, 1, QStringLiteral(" dB")},
                    {"delay", QObject::tr("Delay"), 0.0, 0.0, 500.0, 0.5, 1, QStringLiteral(" ms")},
                    {"mix", QObject::tr("Mix"), 100.0, 0.0, 100.0, 1.0, 0, QStringLiteral(" %")},
                    {"bypass", QObject::tr("Bypass"), 0.0, 0.0, 1.0, 1.0, 0, QString(), {}, false}
                };
                defs.append(std::move(def));
            }
        }
    }

    {
        QMutexLocker lock(&storeMutex());
        pluginStore() = std::move(scanned);
        failureStore() = std::move(newFailures);
    }
    return defs;
}

bool isPlugin(const QString &type)
{
    return type.startsWith(QLatin1String("vst3:"));
}

bool isMissing(const QString &type)
{
    if (!isPlugin(type))
        return false;
    QMutexLocker lock(&storeMutex());
    return !pluginStore().contains(type);
}

std::unique_ptr<AudioNode> makeNode(const QString &type)
{
    QMutexLocker lock(&storeMutex());
    const auto it = pluginStore().constFind(type);
    if (it == pluginStore().constEnd())
        return nullptr;
    const Plugin plugin = *it;
    lock.unlock();
    return std::make_unique<Vst3Node>(plugin);
}

QVector<Plugin> known()
{
    QMutexLocker lock(&storeMutex());
    return pluginStore().values().toVector();
}

QVector<Failure> failures()
{
    QMutexLocker lock(&storeMutex());
    return failureStore();
}

} // namespace vst3
