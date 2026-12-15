#pragma once
#include <atomic>
#include "compositor.h"
#include <QColor>
#include <QHash>
#include <QMatrix4x4>
#include <QRectF>
#include <rhi/qshader.h>
#include <rhi/qrhi.h>
#include <array>
#include <memory>
#include <deque>
#include <vector>
class GpuRenderer {
public:
    static void setTransitionFamilies(int families) { g_transitionFamilies.store(families, std::memory_order_relaxed); }
    explicit GpuRenderer(QRhi *rhi); ~GpuRenderer(); GpuRenderer(const GpuRenderer &) = delete; GpuRenderer &operator=(const GpuRenderer &) = delete;
    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }
    struct Overlay {
        QRectF rect;
        QColor color;
    };
    bool render(QRhiCommandBuffer *cb, QRhiRenderTarget *target, const FrameLayers &frame, const QRectF &viewport,
                const QColor &background, const QVector<Overlay> &overlays = {});
    int failedRenders() const { return m_failedRenders; }
    void trim();
    static void requestTrimAll();
    static quint64 trimSerial();
    static qint64 shareOf(qint64 most, qint64 vramMb, int live);
    static constexpr qint64 kFxBandReads = 32LL << 20;
    static void setFxBandReads(qint64 reads) { g_fxBandReads.store(reads > 0 ? reads : kFxBandReads, std::memory_order_relaxed); }
    static int fxBands(QSize size, int readsPerPixel);
    static bool failSwitch(const char *name);
    struct Compiling {
        Compiling(); ~Compiling(); Compiling(const Compiling &) = delete; Compiling &operator=(const Compiling &) = delete;
    };
    static bool compiling();
    void setKeepWorking(bool on) { m_keepWorking = on; }
    QRhiTexture *workingCopy() const { return m_workingCopy; }
    int workingTransfer() const { return m_working; }
    QRhiTexture *scopeCopy(QRhiCommandBuffer *cb, QRhiTexture *source, const QRectF &part, QSize size, float gamma);
    static QMatrix4x4 yuvMatrix(int colorspace, bool fullRange, int bits = 8);
    qint64 uploadedBytes() const { return m_uploadedBytes; }
    int reusedUploads() const { return m_reusedUploads; }
    int pooledTextures() const { return int(m_textures.size()); }
private:
    struct Texture {
        QRhiTexture *texture = nullptr;
        QRhiTextureRenderTarget *target = nullptr;
        QRhiRenderPassDescriptor *pass = nullptr;
        QSize size;
        QRhiTexture::Format format = QRhiTexture::RGBA8;
        bool renderTarget = false;
        bool used = false;
        bool pinned = false;
        quint64 lastUsed = 0;
    };
    struct Draw {
        QRhiBuffer *uniforms = nullptr;
        QRhiShaderResourceBindings *bindings = nullptr;
        std::array<QRhiTexture *, 5> bound{};
        quint64 generation = 0;
        QRhiBuffer *meshVertices = nullptr;
        QRhiBuffer *meshIndices = nullptr;
    };
    struct UploadKey {
        quint8 tag = 0; quint64 a = 0, b = 0;
        bool operator==(const UploadKey &) const = default;
    };
    friend size_t qHash(const UploadKey &k, size_t seed) { return qHashMulti(seed, k.tag, k.a, k.b); }
    struct Upload {
        Texture *texture = nullptr;
        qint64 bytes = 0;
        std::weak_ptr<const void> owner;
        bool owned = false;
        int hits = 0;
    };
    QHash<UploadKey, Upload> m_uploads;
    qint64 m_uploadBytesKept = 0;
    static constexpr qint64 kUploadBudget = 192LL << 20;
    quint64 m_frameSerial = 0;
    qint64 m_uploadedBytes = 0;
    int m_reusedUploads = 0;
    Texture *keptUpload(const UploadKey &key);
    Texture *keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, const QImage &image,
                        QRhiTexture::Format format = QRhiTexture::RGBA8, std::weak_ptr<const void> owner = {});
    Texture *keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, QSize size, QRhiTexture::Format format,
                        const QRhiTextureUploadDescription &description, qint64 bytes, std::weak_ptr<const void> owner = {});
    void trimPool();
    QRhiGraphicsPipeline *framePipeline(QRhiRenderPassDescriptor *pass, int kind) const { return m_pipelineByPass.value({pass, kind}); }
    void rememberPipeline(QRhiRenderPassDescriptor *pass, int kind, QRhiGraphicsPipeline *ps) { m_pipelineByPass.insert({pass, kind}, ps); }
    QRhiTexture *maskTexture(QRhiResourceUpdateBatch *updates, const QImage &red, const QImage &green);
    static quint64 bucketOf(QSize size, QRhiTexture::Format format, bool renderTarget) {
        return (quint64(size.width()) << 34) | (quint64(size.height()) << 20) | (quint64(format) << 1) | (renderTarget ? 1 : 0);
    }
    QHash<quint64, std::vector<Texture *>> m_buckets;
    quint64 m_generation = 1; void destroy(Texture *texture);
    static qint64 bytesOf(const Texture *texture);
    QHash<QPair<const void *, int>, QRhiGraphicsPipeline *> m_pipelineByPass;
    struct alignas(16) Uniforms {
        float mvp[16];
        float model[16];
        float yuv[16];
        float crop[4];
        float c1[4];
        float c2[4];
        float c3[4];
        float tintBlack[4];
        float tintWhite[4];
        float misc[4];
        float wipe[4];
        float solid[4];
        float blur[4];
        float seq[4];
        float fx1[4];
        float fx2[4];
        float keyColor[4];
        float fx3[4];
        float fx4[4];
        float mask1[4];
        float mask2[4];
        float fx5[4];
        float fx6[4];
        float fx7[4];
        float fx8[4];
        float fx9[4];
        float fx10[4];
        float fx11[4];
        float fx12[4];
        float fx13[4];
        float fx14[4];
        float fx15[4];
        float fx16[4];
    };
    bool ensureBase(QRhiResourceUpdateBatch *updates);
    Texture *acquire(QSize size, QRhiTexture::Format format, bool renderTarget); Draw *nextDraw();
    QRhiGraphicsPipeline *pipeline(QRhiRenderPassDescriptor *pass, int blend);
    void bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1 = nullptr, QRhiTexture *t2 = nullptr, QRhiTexture *t3 = nullptr, QRhiTexture *t4 = nullptr);
    Uniforms baseUniforms(const QMatrix4x4 &projection, const QMatrix4x4 &model) const;
    Texture *prepare(QRhiCommandBuffer *cb, const Layer &layer, double scale);
    Texture *renderNested(QRhiCommandBuffer *cb, const FrameLayers &frame, QSize size);
    Texture *motionBlur(QRhiCommandBuffer *cb, const Layer &layer, Texture *source, const QRectF &viewport, double scale, QSize targetSize, bool linear);
    Texture *stylize(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer, QSizeF padFraction);
    QShader m_styleVertex;
    QShader m_styleFragment;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_stylePipelines;
    std::array<Texture *, 3> prepareTransition(QRhiCommandBuffer *cb, const Layer &layer, QSize size);
    bool m_deepTextures = false;
    bool m_halfFloatTargets = false;
    bool m_rgTextures = true;
    int m_maxTextureSize = 8192;
    bool m_failed = false;
    int m_failedRenders = 0;
    int m_working = 0;
    int m_outputConversion = 0;
    hdr::ToneMap m_outputMap;
    QRhiRenderTarget *m_finalTarget = nullptr;
    bool m_keepWorking = false;
    QRhiTexture *m_workingCopy = nullptr;
    QRhiTexture::Format targetFormat() const { return m_working && m_halfFloatTargets ? QRhiTexture::RGBA16F : QRhiTexture::RGBA8; }
    void composite(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiRenderPassDescriptor *pass,
                   const FrameLayers &frame, const QRectF &viewport, const QColor &background, bool clearAll,
                   const QVector<Overlay> &overlays, QSize targetSize);
    void drawQuad(QRhiCommandBuffer *cb, QRhiRenderPassDescriptor *pass, int blend, Draw *draw, QSize targetSize);
    Texture *applyFx(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer);
    QShader m_fxVertex;
    QShader m_fxFragment;
    QShader m_fxModernFragment;
    QShader m_puppetVertex;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_fxPipelines;
    QRhi *m_rhi;
    bool m_valid = false;
    bool m_baseReady = false;
    QString m_error;
    QShader m_vertex;
    QShader m_fragment;
    QShader m_compositeFragment;
    QShader m_transitionFragment[3];
    QRhiBuffer *m_quad = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiTexture *m_dummy = nullptr;
    QRhiBuffer *m_layoutBuffer = nullptr;
    QRhiShaderResourceBindings *m_layout = nullptr;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_pipelines;
    int m_transitionWarm = 0;
    static inline std::atomic<int> g_transitionFamilies{0};
    static qint64 budget(qint64 most);
    static inline std::atomic<qint64> g_fxBandReads{kFxBandReads};
    static inline std::atomic<int> g_live{0};
    std::vector<Texture *> m_textures;
    std::deque<Draw> m_draws;
    size_t m_drawIndex = 0;
    std::vector<QRhiResourceUpdateBatch *> m_pending;
};
