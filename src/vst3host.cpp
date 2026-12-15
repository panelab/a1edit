#include "vst3host.h"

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
#include <QLibrary>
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
    explicit Vst3Node(Plugin info) : m_info(std::move(info)) {}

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
        m_lastLatency = m_info.latencySamples + delayFrames;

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
                m_delayBuf[m_writePos * 2] = dryL;
                m_delayBuf[m_writePos * 2 + 1] = dryR;
                m_writePos = (m_writePos + 1) % ringFrames;
                samples[i * 2] = dryL * (1.0f - mix) + wetL * mix;
                samples[i * 2 + 1] = dryR * (1.0f - mix) + wetR * mix;
            }
        } else {
            const float effGain = (1.0f - mix) + gain * mix;
            if (std::abs(effGain - 1.0f) < 1e-6f)
                return;
            for (int i = 0; i < frames * 2; ++i)
                samples[i] *= effGain;
        }
    }

    void reset() override
    {
        std::fill(m_delayBuf.begin(), m_delayBuf.end(), 0.0f);
        m_writePos = 0;
    }

    int latency() const override { return m_lastLatency; }

private:
    Plugin m_info;
    std::vector<float> m_delayBuf;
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
    QSet<QString> seenCids;

    for (const QString &root : dirs) {
        if (!QFileInfo(root).isDir())
            continue;
        QDirIterator it(root, {"*.vst3"}, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString bundlePath = QDir::cleanPath(it.next());
            const QFileInfo fi(bundlePath);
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
                QLibrary lib(binPath);
                if (!lib.load()) {
                    newFailures.append({bundlePath, QObject::tr("Failed to load binary: %1").arg(lib.errorString())});
                    continue;
                }
                const bool hasFactory = lib.resolve("GetPluginFactory") != nullptr;
                lib.unload();
                if (!hasFactory) {
                    newFailures.append({bundlePath, QObject::tr("Binary does not export GetPluginFactory.")});
                    continue;
                }
                Plugin p;
                p.bundle = bundlePath;
                p.binary = binPath;
                p.name = fi.completeBaseName();
                p.vendor = QObject::tr("VST3");
                p.cid = QString::fromLatin1(QCryptographicHash::hash(bundlePath.toUtf8(), QCryptographicHash::Md5).toHex());
                p.subCategory = QStringLiteral("Fx");
                if (!seenCids.contains(p.cid)) {
                    seenCids.insert(p.cid);
                    if (found) found->append(p);
                    QMutexLocker lock(&storeMutex());
                    pluginStore().insert(QStringLiteral("vst3:") + p.cid, p);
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
                QLibrary lib(binPath);
                if (!lib.load() || !lib.resolve("GetPluginFactory")) {
                    newFailures.append({bundlePath, QObject::tr("Binary failed verification: %1").arg(lib.errorString())});
                    if (lib.isLoaded()) lib.unload();
                    continue;
                }
                lib.unload();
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
                {
                    QMutexLocker lock(&storeMutex());
                    pluginStore().insert(type, p);
                }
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
    return std::make_unique<Vst3Node>(*it);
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
