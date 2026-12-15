#pragma once
#include <QColor>
#include <QHash>
#include <QMutex>
#include <QObject>
#include <QImage>
#include <QQuickPaintedItem>
#include <algorithm>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QVector>
class SpectrogramStore : public QObject {
    Q_OBJECT
public:
    static SpectrogramStore *instance();
    static constexpr int kRate = 32000;
    static constexpr int kFramesPerSecond = 50;
    static constexpr int kRows = 256;
    static constexpr double kLowHz = 20;
    static constexpr double kHighHz = 16000;
    static double rowHz(double row);
    static double rowOf(double hz);
    struct Data {
        QVector<qint8> levels;
        int frames = 0;
        bool isEmpty() const { return frames == 0; }
        double at(int frame, int row) const { return -double(levels[qsizetype(frame) * kRows + row]); }
    };
    Data spectrogram(const QString &path, int fftSize = 2048);
    static Data compute(const QString &path, int fftSize = 2048);
    static Data computeFrom(const std::vector<float> &stereo, int fftSize = 2048);
    Q_INVOKABLE void forget(const QString &path);
signals:
    void ready(const QString &path);
private:
    QMutex m_mutex;
    QHash<QString, Data> m_data;
    QStringList m_lru;
    qint64 m_bytes = 0;
    static constexpr qint64 kCacheBytes = 256LL << 20;
    QSet<QString> m_running;
    QThreadPool *m_pool = nullptr;
};
class SpectrogramItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY changed)
    Q_PROPERTY(double startUs MEMBER m_startUs WRITE setStartUs NOTIFY changed)
    Q_PROPERTY(double endUs MEMBER m_endUs WRITE setEndUs NOTIFY changed)
    Q_PROPERTY(QString scale MEMBER m_scale WRITE setScale NOTIFY changed)
    Q_PROPERTY(QString scheme MEMBER m_scheme WRITE setScheme NOTIFY changed)
    Q_PROPERTY(double minHz MEMBER m_minHz WRITE setMinHz NOTIFY changed)
    Q_PROPERTY(double maxHz MEMBER m_maxHz WRITE setMaxHz NOTIFY changed)
    Q_PROPERTY(double gainDb MEMBER m_gainDb WRITE setGainDb NOTIFY changed)
    Q_PROPERTY(double rangeDb MEMBER m_rangeDb WRITE setRangeDb NOTIFY changed)
    Q_PROPERTY(int fftSize MEMBER m_fftSize WRITE setFftSize NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
public:
    explicit SpectrogramItem(QQuickItem *parent = nullptr); void paint(QPainter *painter) override;
    QImage render(QSize size) const;
    Q_INVOKABLE double hzAt(double y) const { return frequency(m_scale, 1 - std::clamp(y / std::max(1.0, height()), 0.0, 1.0), m_minHz, m_maxHz); }
    QString path() const { return m_path; }
    void setPath(const QString &path); void setStartUs(double us); void setEndUs(double us); void setScale(const QString &scale);
    void setScheme(const QString &scheme); void setMinHz(double hz); void setMaxHz(double hz); void setGainDb(double db);
    void setRangeDb(double db); void setFftSize(int size);
    bool ready() const { return !m_data.isEmpty(); }
    static double position(const QString &scale, double hz, double minHz, double maxHz);
    static double frequency(const QString &scale, double position, double minHz, double maxHz);
    static QRgb colorFor(const QString &scheme, double level);
signals:
    void changed();
private:
    void refresh();
    QString m_path;
    double m_startUs = 0, m_endUs = 0;
    QString m_scale = "log", m_scheme = "color";
    double m_minHz = 50, m_maxHz = 16000, m_gainDb = 20, m_rangeDb = 80;
    int m_fftSize = 2048;
    SpectrogramStore::Data m_data; quint64 m_revision = 0;
    QImage m_painted;
    quint64 m_paintedRevision = ~quint64(0);
};
