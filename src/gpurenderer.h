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

// Draws a layer list on the GPU through QRhi (Vulkan, OpenGL, Metal or
// Direct3D, whatever the caller's QRhi runs on). The monitors use it inside
// Qt Quick; export uses it on an offscreen QRhi and reads the frames back,
// so both paths render the same pixels.
//
// Each layer takes two passes: its source (YUV planes, NV12, RGBA, a title,
// or a nested sequence rendered first) is converted, cropped and graded into
// a layer texture, optionally blurred, then composited into the target with
// its transform, opacity and blend mode. A transition draws both of its
// sides that way into textures the size of the frame, and transition.frag
// mixes them.
class GpuRenderer {
public:
    // Which transition shaders the open sequences use (the GUI thread says):
    // bit 1 << transitions::shaderFamily(kind) for each. Only their
    // pipelines are compiled ahead.
    static void setTransitionFamilies(int families) { g_transitionFamilies.store(families, std::memory_order_relaxed); }
    explicit GpuRenderer(QRhi *rhi);
    ~GpuRenderer();

    GpuRenderer(const GpuRenderer &) = delete;
    GpuRenderer &operator=(const GpuRenderer &) = delete;

    bool isValid() const { return m_valid; }
    QString error() const { return m_error; }

    struct Overlay {
        QRectF rect; // target pixels
        QColor color;
    };

    // Records into `cb` the passes that draw `frame` fitted into `viewport`
    // (target pixels, top-left origin). The rest of the target is cleared to
    // `background`. Must be called outside any pass.
    // False when something couldn't be drawn (a texture or render target
    // that wasn't created, a pipeline the driver refused): the picture in
    // `target` is then missing layers, and the caller should use the CPU
    // compositor for this frame instead of showing or exporting it.
    bool render(QRhiCommandBuffer *cb, QRhiRenderTarget *target, const FrameLayers &frame, const QRectF &viewport,
                const QColor &background, const QVector<Overlay> &overlays = {});
    // Renders in a row that failed; a monitor switches to the CPU after a few.
    int failedRenders() const { return m_failedRenders; }
    // Frees every pooled texture and kept upload not in use right now
    // (memory pressure). Call on the renderer's thread, outside a frame.
    void trim();
    // Asks every renderer in the process (monitors, HDR window, export) to
    // trim before its next frame; each compares the serial with the last
    // one it acted on. Any thread.
    static void requestTrimAll();
    static quint64 trimSerial();
    // One cache budget for every live renderer (#94): a third of the
    // drawing adapter's memory, split evenly between the renderers alive,
    // as a share of `most` (a renderer's figure for a 4 GB card), never
    // under a sixth of it. vramMb <= 0: unknown, `most`.
    static qint64 shareOf(qint64 most, qint64 vramMb, int live);
    // Heavy effect passes (Camera Blur's 96 taps, Glow's up to 161, Bokeh)
    // are drawn as horizontal bands of at most this many texture reads
    // each (#92): one full-frame quad at 8K could run past Windows' 2 s GPU
    // timeout on GPUs that can't preempt mid-draw (pre-Gen9 Intel, GCN1),
    // and the reset takes Qt Quick's device with it. Tests lower it to
    // force many bands.
    static constexpr qint64 kFxBandReads = 32LL << 20;
    static void setFxBandReads(qint64 reads) { g_fxBandReads.store(reads > 0 ? reads : kFxBandReads, std::memory_order_relaxed); }
    // How many bands a pass of `size` doing about `readsPerPixel` texture
    // reads a pixel is drawn in: 1 when it fits the budget, never more than
    // one per 8 rows.
    static int fxBands(QSize size, int readsPerPixel);
    // Test switches (A1EDIT_GPU_FAIL, a comma list): "half-float" (no
    // RGBA16F targets), "float" (no RGBA32F ones for 16-bit exports),
    // "rg" (no R8/RG8), "size" (a 4096 texture limit),
    // "target" (render targets fail to create), "gl2" (an OpenGL 2
    // context), so the fallbacks have regression tests on CI's software
    // renderers. The same variable reaches hardware decoding (ffmpeg.cpp,
    // videodecoder.cpp): "hw-create" (no device), "hw-hang" (making it
    // never returns), "hw-decode" (every hardware frame is refused).
    static bool failSwitch(const char *name);
    // Lives around the making of a pipeline, where the driver compiles and
    // links its shaders: seconds each on a first start. compiling() tells
    // the hang watchdog, so a long compile isn't taken for a stuck driver.
    struct Compiling {
        Compiling();
        ~Compiling();
        Compiling(const Compiling &) = delete;
        Compiling &operator=(const Compiling &) = delete;
    };
    static bool compiling();
    // HDR scopes (A1 144): with this on, the next render of an HDR
    // sequence also copies its composite in the working space (PQ or HLG
    // code values, before any conversion for the screen) into an 8-bit
    // texture the size of the target; workingCopy() hands it out until the
    // next render, null otherwise. One extra full-frame pass.
    void setDeepOutput(bool value) { m_deepOutput = value; }
    // 16-bit exports in 32-bit floats where the GPU can draw to and blend
    // them: half floats keep 11 bits, about 1,700 of a 1,920-step ramp.
    // Asked per render; on with setDeepOutput(true) only.
    void setDeepFloat(bool value) { m_deepFloat = value; }
    bool floatTargets();
    void setKeepWorking(bool on) { m_keepWorking = on; }
    QRhiTexture *workingCopy() const { return m_workingCopy; }
    int workingTransfer() const { return m_working; }
    // The scopes' picture: `part` of `source` (fractions, top-left origin)
    // drawn into a `size` texture with the monitor's Viewer Gamma undone
    // (each channel raised to 1 / `gamma`), so a small copy is read back
    // instead of the whole monitor and no per-pixel pass runs on the CPU.
    // Valid until the next render; null when it can't be made. Call after
    // render(), outside any pass.
    QRhiTexture *scopeCopy(QRhiCommandBuffer *cb, QRhiTexture *source, const QRectF &part, QSize size, float gamma);

    // YUV to R'G'B' for `bits`-deep samples read as fractions of their code
    // range (0..1023 for 10-bit).
    static QMatrix4x4 yuvMatrix(int colorspace, bool fullRange, int bits = 8);
    // Backends whose beginPass()/resourceUpdate() copies uploaded texture
    // bytes synchronously into a staging buffer or driver texture while the
    // caller's decoded frame is alive on the stack. OpenGL defers
    // glTexSubImage2D until endFrame()/endOffscreenFrame(), so it must keep
    // an owning QByteArray copy instead of QByteArray::fromRawData().
    static bool canBorrowUploadData(QRhi::Implementation backend);
    // Deterministic upload-cache variant key for Layer::Image so HDR
    // inverseGraphics uploads hit the GPU cache on the source QImage's
    // cacheKey() before running hdrsoft::sdrToWorking().
    static quint64 imageUploadVariantKey(bool lifted, int working, const hdr::ToneMap &map, float hdrWhite, bool full);

    // What the last render() uploaded to the GPU (texture bytes) and how
    // many source textures it found already there; for tests and perf runs.
    qint64 uploadedBytes() const { return m_uploadedBytes; }
    int reusedUploads() const { return m_reusedUploads; }
    // Nested FrameLayers renders and within-frame cache hits in the last render().
    int nestedRenders() const { return m_nestedRenders; }
    int nestedReuses() const { return m_nestedReuses; }
    // Source-pass FBO draws (fx.frag) executed in the last render().
    int sourcePasses() const { return m_sourcePasses; }
    // Textures alive in the pool (render targets and kept uploads).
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
        // Held by the upload cache (a source picture still on the GPU):
        // not handed out by acquire() until the cache lets it go.
        bool pinned = false;
        quint64 lastUsed = 0; // m_frameSerial when last handed out or sampled
    };
    struct Draw {
        QRhiBuffer *uniforms = nullptr;
        QRhiShaderResourceBindings *bindings = nullptr;
        // What the bindings were last made with, and the pool generation
        // then: the same textures again skip setBindings() + create().
        std::array<QRhiTexture *, 5> bound{};
        quint64 generation = 0;
        // Puppet's mesh for this draw (gpurenderer_fx.cpp), made on first
        // use and kept, grown when a mesh needs more.
        QRhiBuffer *meshVertices = nullptr;
        QRhiBuffer *meshIndices = nullptr;
    };
    // Source pictures kept on the GPU across frames: a title, still or
    // caption image (by QImage::cacheKey()), a decoded frame's planes (by
    // the frame object, checked alive), a colour table (by the table
    // object), a mask coverage (by its images' cache keys). A paused
    // redraw, or a title shown for many frames, uploads nothing.
    struct UploadKey {
        quint8 tag = 0;
        quint64 a = 0, b = 0;
        bool operator==(const UploadKey &) const = default;
    };
    friend size_t qHash(const UploadKey &k, size_t seed) { return qHashMulti(seed, k.tag, k.a, k.b); }
    struct Upload {
        Texture *texture = nullptr;
        qint64 bytes = 0;
        std::weak_ptr<const void> owner; // when keyed by an object's address
        bool owned = false;
        int hits = 0; // renders that found it here: a moving picture has none
    };
    QHash<UploadKey, Upload> m_uploads;
    struct NestedKey {
        const FrameLayers *frame = nullptr;
        int width = 0;
        int height = 0;
        QRhiTexture::Format format = QRhiTexture::RGBA8;
        bool operator==(const NestedKey &) const = default;
    };
    friend size_t qHash(const NestedKey &k, size_t seed)
    {
        return qHashMulti(seed, quintptr(k.frame), k.width, k.height, int(k.format));
    }
    // Memoized renderNested() results within a single render() call, so
    // stacked partial-opacity/masked adjustment layers sharing a `below`
    // FrameLayers don't explode into 2^K nested renders.
    QHash<NestedKey, Texture *> m_nestedCache;
    int m_nestedRenders = 0;
    int m_nestedReuses = 0;
    int m_sourcePasses = 0;
    qint64 m_uploadBytesKept = 0;
    static constexpr qint64 kUploadBudget = 192LL << 20;
    quint64 m_frameSerial = 0;
    qint64 m_uploadedBytes = 0;
    int m_reusedUploads = 0;
    // The kept texture for `key`, or null; marks it used this render.
    Texture *keptUpload(const UploadKey &key);
    // Uploads `image` (RGBA8888 or premultiplied, or ARGB32 premultiplied
    // into BGRA8) into a pooled texture kept under `key`.
    Texture *keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, const QImage &image,
                        QRhiTexture::Format format = QRhiTexture::RGBA8, std::weak_ptr<const void> owner = {});
    // A 3D colour table (half floats; 8 bits where the GPU can't sample
    // those), kept while `lut` lives.
    QRhiTexture *lutTexture(QRhiResourceUpdateBatch *updates, const std::shared_ptr<const ColorLut> &lut);
    // The same from raw rows (`description` holds them).
    Texture *keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, QSize size, QRhiTexture::Format format,
                        const QRhiTextureUploadDescription &description, qint64 bytes, std::weak_ptr<const void> owner = {});
    // End of a render: kept uploads whose owner is gone, that went unused
    // too long, or past the budget go back to the pool; pooled textures
    // unused for a while are freed.
    void trimPool();
    // Pipelines found this render, by render pass and kind (blend, or
    // 1000 + an fx shader, 2000 stylize), in front of the serialized-format
    // lookup; cleared each render, as the target's pass may change.
    QRhiGraphicsPipeline *framePipeline(QRhiRenderPassDescriptor *pass, int kind) const
    {
        return m_pipelineByPass.value({pass, kind});
    }
    void rememberPipeline(QRhiRenderPassDescriptor *pass, int kind, QRhiGraphicsPipeline *ps) { m_pipelineByPass.insert({pass, kind}, ps); }
    // A layer's or effect's coverage as a red (and green) texture, kept by
    // the coverage images' identity.
    QRhiTexture *maskTexture(QRhiResourceUpdateBatch *updates, const QImage &red, const QImage &green);
    // Free pooled textures by (size, format, render target), so acquire()
    // doesn't scan every texture.
    static quint64 bucketOf(QSize size, QRhiTexture::Format format, bool renderTarget)
    {
        return (quint64(size.width()) << 34) | (quint64(size.height()) << 20) | (quint64(format) << 1) | (renderTarget ? 1 : 0);
    }
    QHash<quint64, std::vector<Texture *>> m_buckets;
    // Bumped whenever a pooled texture is destroyed: bindings remembered by
    // texture pointer are only trusted within one generation.
    quint64 m_generation = 1;
    void destroy(Texture *texture);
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
    Texture *acquire(QSize size, QRhiTexture::Format format, bool renderTarget);
    Draw *nextDraw();
    QRhiGraphicsPipeline *pipeline(QRhiRenderPassDescriptor *pass, int blend);
    void bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1 = nullptr, QRhiTexture *t2 = nullptr, QRhiTexture *t3 = nullptr, QRhiTexture *t4 = nullptr);
    Uniforms baseUniforms(const QMatrix4x4 &projection, const QMatrix4x4 &model) const;

    // Produces the texture a layer composites from, recording its passes.
    Texture *prepare(QRhiCommandBuffer *cb, const Layer &layer, double scale);
    Texture *renderNested(QRhiCommandBuffer *cb, const FrameLayers &frame, QSize size);
    // A motion-blurred layer (Layer::motionSamples): its prepared texture
    // drawn at every sample into a target-sized texture, each at an equal
    // share, in motionblur_gpu.cpp. Composited in place of the layer.
    Texture *motionBlur(QRhiCommandBuffer *cb, const Layer &layer, Texture *source, const QRectF &viewport, double scale,
                        QSize targetSize, bool linear);
    // The layer's stylize passes (fx_stylize.h) over its prepared texture,
    // in gpustylize.cpp. Returns the texture holding the result.
    Texture *stylize(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer, QSizeF padFraction);
    QShader m_styleVertex;
    QShader m_styleFragment;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_stylePipelines;
    // A transition's outgoing and incoming pictures and its gradient (or null).
    std::array<Texture *, 3> prepareTransition(QRhiCommandBuffer *cb, const Layer &layer, QSize size);
    bool m_deepTextures = false; // R16 and RG16 sample on this backend
    bool m_halfFloatTargets = false; // RGBA16F can be rendered to, not only sampled
    bool m_floatTargets = false;     // RGBA32F too (not OpenGL ES, whose float blending is optional)
    bool m_floatProbed = false;
    bool m_deepFloat = false;
    bool m_rgTextures = true;    // R8 and RG8 exist (not on GL 2.1 without ARB_texture_rg)
    int m_maxTextureSize = 8192; // the device's limit, 8192 at most
    bool m_failed = false;       // this render() couldn't draw something
    int m_failedRenders = 0;
    // HDR timelines: the frame's working space (0 when SDR or when this
    // backend has no half-float targets), the final pass's conversion
    // (fx.frag's wipe.z) and tone map, and the target that pass draws to.
    bool m_deepOutput = false;
    int m_working = 0;
    int m_outputConversion = 0;
    hdr::ToneMap m_outputMap;
    QRhiRenderTarget *m_finalTarget = nullptr;
    bool m_keepWorking = false;
    QRhiTexture *m_workingCopy = nullptr;
    // What layers, nests and effects render into: half floats in an HDR
    // sequence, so PQ's steps don't band.
    QRhiTexture::Format deepFormat() const
    {
        return m_deepOutput && m_deepFloat && m_floatTargets ? QRhiTexture::RGBA32F : QRhiTexture::RGBA16F;
    }
    QRhiTexture::Format targetFormat() const { return (m_working || m_deepOutput) && m_halfFloatTargets ? deepFormat() : QRhiTexture::RGBA8; }
    void composite(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiRenderPassDescriptor *pass,
                   const FrameLayers &frame, const QRectF &viewport, const QColor &background, bool clearAll,
                   const QVector<Overlay> &overlays, QSize targetSize);
    void drawQuad(QRhiCommandBuffer *cb, QRhiRenderPassDescriptor *pass, int blend, Draw *draw, QSize targetSize);

    // Layer effects after the source pass (layerfx.h), one pass each with
    // shaders/layerfx.frag; in gpurenderer_fx.cpp.
    // The layer's passes first..last-1 over its picture.
    Texture *applyFx(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer, int first, int last);
    QShader m_fxVertex;
    QShader m_fxFragment;
    QShader m_fxModernFragment; // modernfx.frag, for pass kinds 100 and up (fx_modern.h)
    QShader m_puppetVertex;     // puppet.vert: Puppet's mesh, with layerfx.frag
    QHash<QByteArray, QRhiGraphicsPipeline *> m_fxPipelines;

    QRhi *m_rhi;
    bool m_valid = false;
    bool m_baseReady = false;
    QString m_error;
    QShader m_vertex;
    QShader m_fragment;          // fx.frag: a layer's source, converted and graded
    QShader m_compositeFragment; // fx_composite.frag: every other pass
    QShader m_transitionFragment[3]; // by transitions::shaderFamily()
    QRhiBuffer *m_quad = nullptr;
    QRhiSampler *m_sampler = nullptr;
    QRhiTexture *m_dummy = nullptr;
    QRhiBuffer *m_layoutBuffer = nullptr;
    QRhiShaderResourceBindings *m_layout = nullptr;
    QHash<QByteArray, QRhiGraphicsPipeline *> m_pipelines;
    // Transition pipelines made ahead of their first use: per shader family
    // (two bits each, from bit 2 * family) 1 for RGBA8 targets, 2 half-float.
    int m_transitionWarm = 0;
    static inline std::atomic<int> g_transitionFamilies{0};
    static qint64 budget(qint64 most);
    static inline std::atomic<qint64> g_fxBandReads{kFxBandReads};
    static inline std::atomic<int> g_live{0}; // renderers alive, for the shared budget
    std::vector<Texture *> m_textures;
    // A deque, so pointers handed out by nextDraw() stay valid while a
    // frame keeps adding draws (a vector would move them on growth).
    std::deque<Draw> m_draws;
    size_t m_drawIndex = 0;
    std::vector<QRhiResourceUpdateBatch *> m_pending;
};
