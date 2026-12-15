#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <atomic>
class QQuickWindow;
class Player;
class PerfProbe : public QObject {
    Q_OBJECT
public:
    PerfProbe(QQuickWindow *window, Player *program, QObject *parent = nullptr);
    static bool wanted();
    Q_INVOKABLE void reset();
    Q_INVOKABLE QVariantMap stats() const;
    Q_INVOKABLE QString report() const;
    Q_INVOKABLE double threadCpuMs() const;
    Q_INVOKABLE QString uiReport() const;
    Q_INVOKABLE QString paceReport() const;
    Q_INVOKABLE double guiCpuMs() const;
    Q_INVOKABLE double renderCpuMs() const;
    Q_INVOKABLE double nowS() const;
    Q_INVOKABLE void markChange();
    Q_INVOKABLE QVariantMap dragStart() const;
protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    void tick();
    QPointer<QQuickWindow> m_window;
    QPointer<Player> m_program;
    QTimer m_timer;
    QTimer m_print;
    QElapsedTimer m_clock;
    qint64 m_lastTick = -1;
    double m_stallMax = 0;
    int m_stalls50 = 0;
    int m_stalls100 = 0;
    std::atomic<qint64> m_lastSwapNs{-1};
    std::atomic<qint64> m_swapGapMaxNs{0};
    std::atomic<int> m_swaps{0};
    std::atomic<qint64> m_syncAtNs{-1};
    std::atomic<qint64> m_drawMaxNs{0};
    std::atomic<qint64> m_drawSumNs{0};
    std::atomic<int> m_draws{0};
    std::atomic<int> m_longGaps{0};
    std::atomic<bool> m_playing{false};
    std::atomic<qint64> m_periodNs{33'333'333};
    std::atomic<qint64> m_refreshNs{16'666'667};
    std::atomic<int> m_uiFrames{0};
    std::atomic<int> m_uiMissed{0};
    std::atomic<qint64> m_uiGapMaxNs{0};
    std::atomic<qint64> m_uiGapSumNs{0};
    std::atomic<qint64> m_uiDrawMaxNs{0};
    std::atomic<qint64> m_animAtNs{-1};
    std::atomic<qint64> m_guiFrameMaxNs{0};
    std::atomic<qint64> m_lastGuiFrameNs{0};
    std::atomic<qint64> m_guiFrameSumNs{0};
    std::atomic<int> m_guiFrames{0};
    std::atomic<bool> m_newPicture{false};
    std::atomic<bool> m_pictureInFrame{false};
    std::atomic<qint64> m_lastPictureNs{-1};
    std::atomic<int> m_pictureGaps[6] = {};
    std::atomic<qint64> m_pictureGapSumNs{0};
    std::atomic<qint64> m_pictureGapSqUs{0};
    std::atomic<int> m_pictures{0};
    qint64 m_guiCpuAtReset = 0;
    std::atomic<qint64> m_pressNs{-1};
    qint64 m_firstMoveNs = -1;
    qint64 m_lastInputNs = -1;
    std::atomic<qint64> m_causeNs{-1};
    std::atomic<qint64> m_earlyGapMaxNs{0};
    std::atomic<qint64> m_changeNs{-1};
    std::atomic<qint64> m_changeFrameNs{-1};
    std::atomic<qint64> m_pictureFrameNs{-1};
    std::atomic<qint64> m_renderCpuNs{-1};
    std::atomic<qint64> m_renderCpuAtReset{-1};
};
