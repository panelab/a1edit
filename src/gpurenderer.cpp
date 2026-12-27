#include "gpurenderer.h"
#include <atomic>
#include <chrono>
#include <QtGui/qtguiglobal.h>
#if QT_CONFIG(opengl)
#include <QOpenGLContext>
#endif
#include "gpuinfo.h"
#include "hdrsoft.h"

#include <QElapsedTimer>

#include "colorlut.h"
#include "maskshape.h"

#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int kModeRgba = 0, kModeYuv = 1, kModeNv12 = 2, kModeSolid = 3, kModeBlur = 4, kModeComposite = 5;
constexpr int kModeScopeCopy = 7;
constexpr int kBlendReplace = 4;
constexpr int kBlendTransition = 8; // normal blending, drawn by transition.frag
constexpr int kBlendAccumulate = 9; // adds color and alpha: motion blur's samples (motionblur_gpu.cpp)
// The modern transitions' two shaders, blended as kBlendTransition.
constexpr int kBlendTransitionMt1 = 10; // transition_mt1.frag
constexpr int kBlendTransitionMt2 = 11; // transition_mt2.frag
// Or'd into a blend: drawn by fx.frag (a layer's source converted and
// graded) rather than fx_composite.frag (every other pass), #99.
constexpr int kSourceShader = 16;
constexpr int transitionBlend(int family) { return family == 2 ? kBlendTransitionMt2 : family == 1 ? kBlendTransitionMt1 : kBlendTransition; }
constexpr int transitionFamilyOf(int blend)
{
    return blend == kBlendTransition ? 0 : blend == kBlendTransitionMt1 ? 1 : blend == kBlendTransitionMt2 ? 2 : -1;
}

// transition.frag's view of the uniform buffer: the vertex shader's two
// matrices, then transitions::pack()'s numbers and where the frame sits,
// then HDR Graphics White (values[36]).
struct alignas(16) TransitionUniforms {
    float mvp[16];
    float model[16];
    float values[40];
};

QShader loadShader(const QString &name)
{
    QFile file(":/shaders/" + name + ".qsb");
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

void put(float *target, const QMatrix4x4 &matrix) { std::memcpy(target, matrix.constData(), 16 * sizeof(float)); }
void put(float *target, float a, float b = 0, float c = 0, float d = 0)
{
    target[0] = a;
    target[1] = b;
    target[2] = c;
    target[3] = d;
}

// The device's texture size limit for the renderer at work on this thread
// (set by render()): 4096 on Intel Gen4-6, VMware and VirtualBox, where an
// 8192 texture just fails to create.
thread_local int t_textureLimit = 8192;

QSize boundedSize(QSizeF wanted, QSizeF limit)
{
    if (limit.width() > 0 && limit.height() > 0 && (wanted.width() > limit.width() || wanted.height() > limit.height()))
        wanted.scale(limit, Qt::KeepAspectRatio);
    return QSize(qBound(1, int(std::ceil(wanted.width())), t_textureLimit), qBound(1, int(std::ceil(wanted.height())), t_textureLimit));
}

// True when prepare()'s source pass (fx.frag) and post-source passes
// (stylize, blur, layer fx, motion blur) have nothing to apply to a layer's
// already-ready premultiplied texture.
bool isPlainSourceLayer(const Layer &layer)
{
    return !layer.color.active && !layer.color.lut && !layer.source.active() && layer.crop.isNull()
           && layer.maskShape == 0 && layer.colorMask.shape == 0 && layer.pad <= 0 && !layer.silhouette
           && layer.styles.isEmpty() && layer.fx.isEmpty() && layer.blur <= 0.5 && layer.motionSamples.isEmpty();
}

}

static std::atomic<int> g_pipelinesCompiling{0};
static std::atomic<qint64> g_compiledAt{0};

static qint64 steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

GpuRenderer::Compiling::Compiling()
{
    ++g_pipelinesCompiling;
}

GpuRenderer::Compiling::~Compiling()
{
    g_compiledAt = steadyMs();
    --g_pipelinesCompiling;
}

bool GpuRenderer::compiling()
{
    // Still true for 5 s after the last one: the frame it held up has yet
    // to reach the screen, and the GUI thread to answer again.
    if (g_pipelinesCompiling.load(std::memory_order_relaxed) > 0)
        return true;
    const qint64 at = g_compiledAt.load(std::memory_order_relaxed);
    return at > 0 && steadyMs() - at < 5000;
}

bool GpuRenderer::failSwitch(const char *name)
{
    static const QList<QByteArray> switches = qgetenv("A1EDIT_GPU_FAIL").split(',');
    return switches.contains(QByteArray(name));
}

GpuRenderer::GpuRenderer(QRhi *rhi)
    : m_rhi(rhi)
{
    g_live.fetch_add(1, std::memory_order_relaxed);
    m_vertex = loadShader("quad.vert");
    m_fragment = loadShader("fx.frag");
    m_compositeFragment = loadShader("fx_composite.frag");
    m_transitionFragment[0] = loadShader("transition.frag");
    m_transitionFragment[1] = loadShader("transition_mt1.frag");
    m_transitionFragment[2] = loadShader("transition_mt2.frag");
    if (!m_rhi) {
        m_error = "no graphics device";
        return;
    }
    if (!m_vertex.isValid() || !m_fragment.isValid() || !m_compositeFragment.isValid() || !m_transitionFragment[0].isValid() || !m_transitionFragment[1].isValid()
        || !m_transitionFragment[2].isValid()) {
        m_error = "the shaders are missing from this build";
        return;
    }
#if QT_CONFIG(opengl)
    // OpenGL 2 and OpenGL ES 2 contexts get the 120 and 100 es shaders,
    // which the larger effects don't fit in: said here and drawn by the
    // CPU compositor, rather than a pipeline the driver refuses mid-frame.
    if (m_rhi->backend() == QRhi::OpenGLES2) {
        const auto *handles = static_cast<const QRhiGles2NativeHandles *>(m_rhi->nativeHandles());
        if (handles && handles->context && (handles->context->format().majorVersion() < 3 || failSwitch("gl2"))) {
            m_error = QStringLiteral("OpenGL %1.%2 is older than the monitors need (OpenGL 3 or OpenGL ES 3)")
                          .arg(handles->context->format().majorVersion()).arg(handles->context->format().minorVersion());
            return;
        }
    }
#endif
    m_valid = true;
}

GpuRenderer::~GpuRenderer()
{
    g_live.fetch_sub(1, std::memory_order_relaxed);
    for (Texture *texture : m_textures) {
        delete texture->target;
        delete texture->pass;
        delete texture->texture;
        delete texture;
    }
    for (Draw &draw : m_draws) {
        delete draw.bindings;
        delete draw.uniforms;
        delete draw.meshVertices;
        delete draw.meshIndices;
    }
    qDeleteAll(m_pipelines);
    qDeleteAll(m_stylePipelines);
    qDeleteAll(m_fxPipelines);
    delete m_layout;
    delete m_layoutBuffer;
    delete m_dummy;
    delete m_sampler;
    delete m_quad;
}

QMatrix4x4 GpuRenderer::yuvMatrix(int colorspace, bool fullRange, int bits)
{
    const double kr = colorspace == 601 ? 0.299 : colorspace == 2020 ? 0.2627 : 0.2126;
    const double kb = colorspace == 601 ? 0.114 : colorspace == 2020 ? 0.0593 : 0.0722;
    const double kg = 1 - kr - kb;
    // Limited range scales with depth: black 16 at 8 bits is 64 at 10.
    const double unit = double(1 << (qBound(8, bits, 16) - 8)), top = double((1 << qBound(8, bits, 16)) - 1);
    const double ys = fullRange ? 1.0 : top / (219.0 * unit), yo = fullRange ? 0.0 : -16.0 * unit / top;
    const double cs = fullRange ? 1.0 : top / (224.0 * unit), co = -128.0 * unit / top;
    const double rv = 2 * (1 - kr), gu = 2 * kb * (1 - kb) / kg, gv = 2 * kr * (1 - kr) / kg, bu = 2 * (1 - kb);
    return QMatrix4x4(float(ys), 0, float(rv * cs), float(ys * yo + rv * cs * co),
                      float(ys), float(-gu * cs), float(-gv * cs), float(ys * yo - (gu + gv) * cs * co),
                      float(ys), float(bu * cs), 0, float(ys * yo + bu * cs * co),
                      0, 0, 0, 1);
}

bool GpuRenderer::canBorrowUploadData(QRhi::Implementation backend)
{
    return backend == QRhi::Vulkan || backend == QRhi::Metal || backend == QRhi::D3D11;
}

quint64 GpuRenderer::imageUploadVariantKey(bool lifted, int working, const hdr::ToneMap &map, float hdrWhite, bool full)
{
    if (!lifted)
        return full ? 1u : 0u;
    auto floatBits = [](float v) -> quint32 {
        if (v == 0.0f)
            v = 0.0f; // canonicalize -0.0f
        quint32 bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        return bits;
    };
    quint64 h = 0x9e3779b97f4a7c15ULL;
    auto mix = [&](quint64 v) {
        v += 0x9e3779b97f4a7c15ULL;
        v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
        v = (v ^ (v >> 27)) * 0x94d049bb133111ebULL;
        v ^= (v >> 31);
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    };
    mix(quint64(quint32(working)));
    mix(quint64(full ? 1u : 0u));
    mix(quint64(quint32(map.method)));
    mix(quint64(floatBits(map.gain)));
    mix(quint64(floatBits(map.contrast)));
    mix(quint64(floatBits(map.knee)));
    mix(quint64(floatBits(map.highlightSat)));
    mix(quint64(map.gamutCompress ? 1u : 0u));
    mix(quint64(map.inverseGraphics ? 1u : 0u));
    mix(quint64(floatBits(hdrWhite)));
    // High bit distinguishes lifted HDR keys from non-lifted {0, 1}.
    return h | (quint64(1) << 63);
}

bool GpuRenderer::ensureBase(QRhiResourceUpdateBatch *updates)
{
    if (m_baseReady)
        return true;
    static const float quad[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    m_quad = m_rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, sizeof(quad));
    m_sampler = m_rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                  QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
    m_dummy = m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1));
    m_layoutBuffer = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms));
    if (!m_quad->create() || !m_sampler->create() || !m_dummy->create() || !m_layoutBuffer->create()) {
        m_error = "couldn't create GPU buffers";
        m_valid = false;
        return false;
    }
    m_layout = m_rhi->newShaderResourceBindings();
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    m_layout->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, m_layoutBuffer),
                           QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(2, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(3, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(4, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler),
                           QRhiShaderResourceBinding::sampledTexture(5, QRhiShaderResourceBinding::FragmentStage, m_dummy, m_sampler)});
    m_layout->create();
    m_deepTextures = m_rhi->isTextureFormatSupported(QRhiTexture::R16) && m_rhi->isTextureFormatSupported(QRhiTexture::RG16);
    m_rgTextures = m_rhi->isTextureFormatSupported(QRhiTexture::R8) && m_rhi->isTextureFormatSupported(QRhiTexture::RG8)
                && !failSwitch("rg");
    m_maxTextureSize = qBound(1024, m_rhi->resourceLimit(QRhi::TextureSizeMax), 8192);
    if (failSwitch("size"))
        m_maxTextureSize = qMin(m_maxTextureSize, 4096);
    // isTextureFormatSupported(RGBA16F) only says it can be sampled. On
    // OpenGL ES 3.0 without EXT_color_buffer_half_float, or GL 2.1, a
    // half-float target fails to create and HDR, linear colour, blend
    // modes and motion blur rendered black: make one once to find out.
    m_halfFloatTargets = false;
    if (m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F) && !failSwitch("half-float")) {
        std::unique_ptr<QRhiTexture> probe(m_rhi->newTexture(QRhiTexture::RGBA16F, QSize(16, 16), 1, QRhiTexture::RenderTarget));
        if (probe->create()) {
            std::unique_ptr<QRhiTextureRenderTarget> target(m_rhi->newTextureRenderTarget({QRhiColorAttachment(probe.get())}));
            std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
            target->setRenderPassDescriptor(pass.get());
            m_halfFloatTargets = target->create();
        }
    }
    if (!m_halfFloatTargets || !m_rgTextures || m_maxTextureSize < 8192)
        qInfo("GPU renderer on %s: half-float targets %s, R8/RG8 %s, textures up to %d", m_rhi->backendName(),
              m_halfFloatTargets ? "yes" : "no", m_rgTextures ? "yes" : "no", m_maxTextureSize);
    updates->uploadStaticBuffer(m_quad, quad);
    QImage black(1, 1, QImage::Format_RGBA8888);
    black.fill(Qt::transparent);
    updates->uploadTexture(m_dummy, black);
    m_baseReady = true;
    return true;
}

GpuRenderer::Texture *GpuRenderer::acquire(QSize size, QRhiTexture::Format format, bool renderTarget)
{
    // Only the textures of this size and kind are looked at.
    std::vector<Texture *> &bucket = m_buckets[bucketOf(size, format, renderTarget)];
    for (Texture *texture : bucket)
        if (!texture->used && !texture->pinned) {
            texture->used = true;
            texture->lastUsed = m_frameSerial;
            return texture;
        }
    // Past the device's limit (a 12k photo, a zoomed 4K transition on a
    // 4096 device) the create would fail anyway; said here, once.
    if (size.width() > m_maxTextureSize || size.height() > m_maxTextureSize || size.isEmpty()) {
        m_failed = true;
        return nullptr;
    }
    auto *texture = new Texture;
    texture->size = size;
    texture->format = format;
    texture->renderTarget = renderTarget;
    texture->texture = m_rhi->newTexture(format, size, 1,
                                         renderTarget ? QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource
                                                      : QRhiTexture::Flags());
    if (!texture->texture->create()) {
        delete texture->texture;
        delete texture;
        m_failed = true;
        return nullptr;
    }
    if (renderTarget) {
        texture->target = m_rhi->newTextureRenderTarget({QRhiColorAttachment(texture->texture)});
        texture->pass = texture->target->newCompatibleRenderPassDescriptor();
        texture->target->setRenderPassDescriptor(texture->pass);
        // A target that doesn't create draws nothing, silently: the layer
        // or the whole blend came out black.
        if (!texture->target->create() || failSwitch("target")) {
            delete texture->target;
            delete texture->pass;
            delete texture->texture;
            delete texture;
            m_failed = true;
            return nullptr;
        }
    }
    texture->used = true;
    texture->lastUsed = m_frameSerial;
    m_textures.push_back(texture);
    bucket.push_back(texture);
    return texture;
}

void GpuRenderer::destroy(Texture *texture)
{
    std::vector<Texture *> &bucket = m_buckets[bucketOf(texture->size, texture->format, texture->renderTarget)];
    bucket.erase(std::remove(bucket.begin(), bucket.end(), texture), bucket.end());
    delete texture->target;
    delete texture->pass;
    delete texture->texture;
    delete texture;
    ++m_generation;
}

qint64 GpuRenderer::bytesOf(const Texture *texture)
{
    int bpp = 4;
    switch (texture->format) {
    case QRhiTexture::R8: bpp = 1; break;
    case QRhiTexture::RG8: case QRhiTexture::R16: bpp = 2; break;
    case QRhiTexture::RGBA16F: bpp = 8; break;
    case QRhiTexture::RGBA32F: bpp = 16; break;
    default: break;
    }
    return qint64(texture->size.width()) * texture->size.height() * bpp;
}

GpuRenderer::Texture *GpuRenderer::keptUpload(const UploadKey &key)
{
    auto it = m_uploads.find(key);
    if (it == m_uploads.end())
        return nullptr;
    if (it->owned && it->owner.expired()) {
        // Keyed by an object that is gone; the address may be another's now.
        it->texture->pinned = false;
        m_uploadBytesKept -= it->bytes;
        m_uploads.erase(it);
        return nullptr;
    }
    if (it->texture->lastUsed != m_frameSerial)
        ++it->hits;
    it->texture->lastUsed = m_frameSerial;
    ++m_reusedUploads;
    return it->texture;
}

GpuRenderer::Texture *GpuRenderer::keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, QSize size,
                                              QRhiTexture::Format format, const QRhiTextureUploadDescription &description,
                                              qint64 bytes, std::weak_ptr<const void> owner)
{
    Texture *texture = acquire(size, format, false);
    if (!texture)
        return nullptr;
    updates->uploadTexture(texture->texture, description);
    m_uploadedBytes += bytes;
    auto old = m_uploads.find(key);
    if (old != m_uploads.end()) {
        old->texture->pinned = false;
        m_uploadBytesKept -= old->bytes;
        m_uploads.erase(old);
    }
    texture->pinned = true;
    Upload upload;
    upload.texture = texture;
    upload.bytes = bytes;
    upload.owned = !owner.expired();
    upload.owner = std::move(owner);
    m_uploads.insert(key, upload);
    m_uploadBytesKept += bytes;
    return texture;
}

bool GpuRenderer::floatTargets()
{
    if (m_floatProbed)
        return m_floatTargets;
    m_floatProbed = true;
    // Made once, as the half-float probe in ensureBase() does. Not on
    // OpenGL ES, where blending and filtering 32-bit floats are extensions.
    bool gles = false;
#if QT_CONFIG(opengl)
    if (m_rhi->backend() == QRhi::OpenGLES2) {
        const auto *handles = static_cast<const QRhiGles2NativeHandles *>(m_rhi->nativeHandles());
        gles = !handles || !handles->context || handles->context->isOpenGLES();
    }
#endif
    if (!gles && m_rhi->isTextureFormatSupported(QRhiTexture::RGBA32F) && !failSwitch("float")) {
        std::unique_ptr<QRhiTexture> probe(m_rhi->newTexture(QRhiTexture::RGBA32F, QSize(16, 16), 1, QRhiTexture::RenderTarget));
        if (probe->create()) {
            std::unique_ptr<QRhiTextureRenderTarget> target(m_rhi->newTextureRenderTarget({QRhiColorAttachment(probe.get())}));
            std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
            target->setRenderPassDescriptor(pass.get());
            m_floatTargets = target->create();
        }
    }
    return m_floatTargets;
}

QRhiTexture *GpuRenderer::lutTexture(QRhiResourceUpdateBatch *updates, const std::shared_ptr<const ColorLut> &lut)
{
    // The bake cache hands out the same table while the grade stands.
    const UploadKey key{4, quint64(quintptr(lut.get())), 0};
    Texture *texture = keptUpload(key);
    if (!texture) {
        // Half floats (the table is 16-bit): an 8-bit one, through the GPU's
        // filter, left a 16-bit export's 1,920-step ramp with about 300 steps.
        if (m_rhi->isTextureFormatSupported(QRhiTexture::RGBA16F))
            texture = keepUpload(updates, key, lut->image.convertToFormat(QImage::Format_RGBA16FPx4), QRhiTexture::RGBA16F, lut);
        else
            texture = keepUpload(updates, key, lut->image.convertToFormat(QImage::Format_RGBA8888), QRhiTexture::RGBA8, lut);
    }
    return texture ? texture->texture : nullptr;
}

GpuRenderer::Texture *GpuRenderer::keepUpload(QRhiResourceUpdateBatch *updates, const UploadKey &key, const QImage &image,
                                              QRhiTexture::Format format, std::weak_ptr<const void> owner)
{
    if (image.width() > m_maxTextureSize || image.height() > m_maxTextureSize) {
        // A photo larger than the device's textures (12k on a 4096 device)
        // is scaled down here; uploaded as it was, it vanished.
        const QImage fitted = image.scaled(QSize(m_maxTextureSize, m_maxTextureSize), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return keepUpload(updates, key, fitted.size(), format, QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(fitted)}),
                          fitted.sizeInBytes(), std::move(owner));
    }
    return keepUpload(updates, key, image.size(), format, QRhiTextureUploadDescription({0, 0, QRhiTextureSubresourceUploadDescription(image)}),
                      image.sizeInBytes(), std::move(owner));
}

// What a renderer may keep, out of `most` (the figure for a 4 GB card). Up
// to four monitors, the HDR window and the export device each keep their
// own uploads and idle targets: at 192 + 256 MB apiece that was more than
// a 1 GB card or a virtual machine's 128-256 MB has. So all of them share
// one budget, a third of the drawing adapter's memory: one monitor open
// may keep more than when four are, and the export device's share comes
// out of the monitors'.
qint64 GpuRenderer::shareOf(qint64 most, qint64 vramMb, int live)
{
    if (vramMb <= 0)
        return most;
    const qint64 all = (vramMb << 20) / 3;
    const qint64 share = all / std::max(1, live) * most / ((192LL + 256LL) << 20);
    return std::clamp(share, most / 6, most);
}

qint64 GpuRenderer::budget(qint64 most)
{
    static std::atomic<qint64> vramMb{0}; // 0 not asked yet, -1 unknown
    qint64 mb = vramMb.load(std::memory_order_relaxed);
    if (mb == 0) {
        if (!gpuinfo::drawingKnown())
            return most; // before the first frame: nothing to go by yet
        mb = gpuinfo::drawing().usableMb();
        if (mb <= 0)
            mb = -1;
        vramMb.store(mb, std::memory_order_relaxed);
    }
    return shareOf(most, mb, g_live.load(std::memory_order_relaxed));
}

QRhiTexture *GpuRenderer::maskTexture(QRhiResourceUpdateBatch *updates, const QImage &red, const QImage &green)
{
    // Coverage pictures come from layerfx::maskCoverage()'s cache, the same
    // picture while the mask stands still, so their cache keys name them.
    const UploadKey key{5, red.isNull() ? 0 : quint64(red.cacheKey()), green.isNull() ? 0 : quint64(green.cacheKey())};
    if (Texture *kept = keptUpload(key))
        return kept->texture;
    const QImage &any = red.isNull() ? green : red;
    if (green.isNull() && any.format() == QImage::Format_Grayscale8 && m_rhi->isTextureFormatSupported(QRhiTexture::R8)) {
        // Red alone goes up as it is, a byte a pixel.
        QRhiTextureSubresourceUploadDescription rows(any.constBits(), quint32(any.sizeInBytes()));
        rows.setDataStride(quint32(any.bytesPerLine()));
        rows.setSourceSize(any.size());
        Texture *t = keepUpload(updates, key, any.size(), QRhiTexture::R8, QRhiTextureUploadDescription({0, 0, rows}), any.sizeInBytes());
        return t ? t->texture : nullptr;
    }
    const QSize size = any.size();
    QImage mask(size, QImage::Format_RGBA8888);
    for (int y = 0; y < size.height(); ++y) {
        const uchar *r = red.isNull() ? nullptr : red.constScanLine(y);
        const uchar *g = green.isNull() ? nullptr : green.constScanLine(y);
        uchar *line = mask.scanLine(y);
        for (int x = 0; x < size.width(); ++x) {
            line[x * 4] = r ? r[x] : 0;
            line[x * 4 + 1] = g ? g[x] : 0;
            line[x * 4 + 2] = 0;
            line[x * 4 + 3] = 255;
        }
    }
    Texture *t = keepUpload(updates, key, mask);
    return t ? t->texture : nullptr;
}

void GpuRenderer::trimPool()
{
    // Kept uploads: gone owners, pictures never shown twice (playing video,
    // a title animating) after a couple of renders, still ones after about
    // five seconds unused; then the least recently used past the budget.
    for (auto it = m_uploads.begin(); it != m_uploads.end();) {
        const quint64 idle = m_frameSerial - it->texture->lastUsed;
        const bool drop = idle > 0 && ((it->owned && it->owner.expired()) || (it->hits == 0 && idle >= 2) || idle > 300);
        if (drop) {
            it->texture->pinned = false;
            m_uploadBytesKept -= it->bytes;
            it = m_uploads.erase(it);
        } else {
            ++it;
        }
    }
    const qint64 uploadBudget = budget(kUploadBudget);
    if (m_uploadBytesKept > uploadBudget) {
        std::vector<std::pair<quint64, UploadKey>> order;
        for (auto it = m_uploads.cbegin(); it != m_uploads.cend(); ++it)
            if (it->texture->lastUsed != m_frameSerial)
                order.push_back({it->texture->lastUsed, it.key()});
        std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &entry : order) {
            if (m_uploadBytesKept <= uploadBudget)
                break;
            auto it = m_uploads.find(entry.second);
            it->texture->pinned = false;
            m_uploadBytesKept -= it->bytes;
            m_uploads.erase(it);
        }
    }
    // Pooled textures: freed after about two seconds unused (textures that
    // alternate between frames, a transition's or a nest's, stay), and the
    // oldest first while the idle ones pass their own budget (a window
    // being resized leaves a size behind at every step).
    const qint64 kIdleBudget = budget(256LL << 20);
    qint64 idleBytes = 0;
    std::vector<Texture *> idle;
    for (auto it = m_textures.begin(); it != m_textures.end();) {
        Texture *t = *it;
        if (!t->pinned && !t->used && m_frameSerial - t->lastUsed > 120) {
            destroy(t);
            it = m_textures.erase(it);
            continue;
        }
        if (!t->pinned && !t->used) {
            idleBytes += bytesOf(t);
            idle.push_back(t);
        }
        ++it;
    }
    if (idleBytes > kIdleBudget) {
        std::sort(idle.begin(), idle.end(), [](const Texture *a, const Texture *b) { return a->lastUsed < b->lastUsed; });
        for (Texture *t : idle) {
            if (idleBytes <= kIdleBudget)
                break;
            idleBytes -= bytesOf(t);
            m_textures.erase(std::find(m_textures.begin(), m_textures.end(), t));
            destroy(t);
        }
    }
}

GpuRenderer::Draw *GpuRenderer::nextDraw()
{
    if (m_drawIndex >= m_draws.size()) {
        Draw draw;
        draw.uniforms = m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(Uniforms));
        draw.uniforms->create();
        draw.bindings = m_rhi->newShaderResourceBindings();
        m_draws.push_back(draw);
    }
    return &m_draws[m_drawIndex++];
}

void GpuRenderer::bind(Draw *draw, QRhiTexture *t0, QRhiTexture *t1, QRhiTexture *t2, QRhiTexture *t3, QRhiTexture *t4)
{
    const std::array<QRhiTexture *, 5> textures{t0 ? t0 : m_dummy, t1 ? t1 : m_dummy, t2 ? t2 : m_dummy, t3 ? t3 : m_dummy,
                                                t4 ? t4 : m_dummy};
    // The same textures as this draw slot had last time (a redraw, or the
    // pooled targets coming round in the same order): the bindings stand.
    if (draw->generation == m_generation && draw->bound == textures)
        return;
    const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
    const auto fragment = QRhiShaderResourceBinding::FragmentStage;
    draw->bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, draw->uniforms),
                                 QRhiShaderResourceBinding::sampledTexture(1, fragment, textures[0], m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(2, fragment, textures[1], m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(3, fragment, textures[2], m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(4, fragment, textures[3], m_sampler),
                                 QRhiShaderResourceBinding::sampledTexture(5, fragment, textures[4], m_sampler)});
    draw->bindings->create();
    draw->bound = textures;
    draw->generation = m_generation;
}

QRhiGraphicsPipeline *GpuRenderer::pipeline(QRhiRenderPassDescriptor *pass, int blend)
{
    if (QRhiGraphicsPipeline *found = framePipeline(pass, blend))
        return found;
    const QVector<quint32> format = pass->serializedFormat();
    QByteArray key(reinterpret_cast<const char *>(format.constData()), format.size() * sizeof(quint32));
    key.append(char(blend));
    if (QRhiGraphicsPipeline *existing = m_pipelines.value(key)) {
        rememberPipeline(pass, blend, existing);
        return existing;
    }

    const Compiling compilingNow;
    const QShader &fragment = transitionFamilyOf(blend) >= 0 ? m_transitionFragment[transitionFamilyOf(blend)]
                              : (blend & kSourceShader) ? m_fragment : m_compositeFragment;
    const int blending = blend & ~kSourceShader;
    QRhiGraphicsPipeline *ps = m_rhi->newGraphicsPipeline();
    QRhiGraphicsPipeline::TargetBlend b;
    b.enable = blending != kBlendReplace;
    b.srcAlpha = QRhiGraphicsPipeline::One;
    b.dstAlpha = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    switch (blending) {
    case 1: // add
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::One;
        break;
    case 2: // multiply
        b.srcColor = QRhiGraphicsPipeline::DstColor;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
        break;
    case 3: // screen
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcColor;
        break;
    case kBlendAccumulate:
        b.srcColor = b.srcAlpha = QRhiGraphicsPipeline::One;
        b.dstColor = b.dstAlpha = QRhiGraphicsPipeline::One;
        break;
    default:
        b.srcColor = QRhiGraphicsPipeline::One;
        b.dstColor = QRhiGraphicsPipeline::OneMinusSrcAlpha;
    }
    ps->setTargetBlends({b});
    ps->setTopology(QRhiGraphicsPipeline::TriangleStrip);
    ps->setShaderStages({{QRhiShaderStage::Vertex, m_vertex},
                         {QRhiShaderStage::Fragment, fragment}});
    QRhiVertexInputLayout layout;
    layout.setBindings({{2 * sizeof(float)}});
    layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
    ps->setVertexInputLayout(layout);
    ps->setShaderResourceBindings(m_layout);
    ps->setRenderPassDescriptor(pass);
    if (!ps->create()) {
        delete ps;
        m_failed = true;
        return nullptr;
    }
    m_pipelines.insert(key, ps);
    rememberPipeline(pass, blend, ps);
    return ps;
}

GpuRenderer::Uniforms GpuRenderer::baseUniforms(const QMatrix4x4 &projection, const QMatrix4x4 &model) const
{
    Uniforms u{};
    put(u.mvp, projection * model);
    put(u.model, model);
    put(u.yuv, QMatrix4x4());
    put(u.c3, 100, 0, 0, 0);
    put(u.misc, kModeRgba, 0, 1, 0);
    put(u.fx3, 0, 1, 0, 0.5f);
    return u;
}

void GpuRenderer::drawQuad(QRhiCommandBuffer *cb, QRhiRenderPassDescriptor *pass, int blend, Draw *draw, QSize targetSize)
{
    QRhiGraphicsPipeline *ps = pipeline(pass, blend);
    if (!ps)
        return;
    cb->setGraphicsPipeline(ps);
    cb->setViewport(QRhiViewport(0, 0, targetSize.width(), targetSize.height()));
    cb->setShaderResources(draw->bindings);
    const QRhiCommandBuffer::VertexInput input(m_quad, 0);
    cb->setVertexInput(0, 1, &input);
    cb->draw(4);
}

static QMatrix4x4 projectionFor(QRhi *rhi, QSize size)
{
    QMatrix4x4 projection = rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    return projection;
}

static QMatrix4x4 fullQuad(QSize size)
{
    QMatrix4x4 model;
    model.translate(size.width() / 2.0f, size.height() / 2.0f);
    model.scale(size.width(), size.height());
    return model;
}

GpuRenderer::Texture *GpuRenderer::prepare(QRhiCommandBuffer *cb, const Layer &layer, double scale)
{
    if (layer.kind == Layer::Solid)
        return nullptr;
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    const QSizeF shown = layer.size * scale;

    QSize size;
    int mode = kModeRgba;
    bool flip = false;
    bool premultiplied = false;
    bool lifted = false;
    QMatrix4x4 yuv;
    QRhiTexture *t0 = nullptr, *t1 = nullptr, *t2 = nullptr;
    float transfer = 0, sampleScale = 1;
    bool turned = false;

    const bool compensate = m_working && m_outputMap.inverseGraphics && layer.kind == Layer::Frame
                            && layer.frame && layer.frame->transfer == VideoFrame::Sdr;
    const bool planesMissing = layer.kind == Layer::Frame && layer.frame
        && (compensate || (layer.frame->format == VideoFrame::RGBA64 || (layer.frame->deep() && !m_deepTextures)) || (!m_rgTextures && layer.frame->format != VideoFrame::RGBA)
            || layer.frame->width > m_maxTextureSize || layer.frame->height > m_maxTextureSize);
    if (planesMissing) {
        // No 16-bit textures here (OpenGL ES 2, say), no R8/RG8 ones for
        // the planes (GL 2.1 without ARB_texture_rg: old Intel GMA,
        // VirtualBox), or a frame past the texture limit: the frame comes
        // up as 8-bit RGBA, converted and tone-mapped on the CPU like the
        // software renderer does it.
        const VideoFrame &frame = *layer.frame;
        turned = frame.rotation == 90 || frame.rotation == 270;
        // Converted once per frame and tone map, and kept on the GPU while
        // the frame lives: a paused redraw doesn't convert it again.
        const hdr::ToneMap &map = layer.toneMap;
        const bool premulRgba = frame.format == VideoFrame::RGBA || frame.format == VideoFrame::RGBA64;
        lifted = compensate;
        premultiplied = compensate || premulRgba;
        const UploadKey key{3, quint64(quintptr(layer.frame.get())),
                            quint64(qHashMulti(0, map.method, map.gain, map.contrast, map.knee, map.highlightSat, map.gamutCompress,
                                               compensate, m_working, m_outputMap.method, m_outputMap.knee, colorpipe::options().hdrWhite.load()))};
        Texture *texture = keptUpload(key);
        if (!texture) {
            // Converted as stored: the composite turns it, like the planes.
            VideoFrame stored = frame;
            stored.rotation = 0;
            if (turned)
                stored.display = frame.display.transposed();
            if (compensate) {
                const QImage deep = hdrsoft::sdrToWorking(stored.toSignal({}), m_working, false, m_outputMap);
                texture = keepUpload(updates, key, deep.convertToFormat(QImage::Format_RGBA16FPx4_Premultiplied),
                                     QRhiTexture::RGBA16F, layer.frame);
            } else if (frame.format == VideoFrame::RGBA64 && m_halfFloatTargets) {
                // A 16-bit export's frames go up whole, in premultiplied floats
                // so bilinear sampling never creates dark fringes on transparent edges.
                const bool full = deepFormat() == QRhiTexture::RGBA32F;
                const QImage deep = stored.toSignal({}).convertToFormat(full ? QImage::Format_RGBA32FPx4_Premultiplied
                                                                             : QImage::Format_RGBA16FPx4_Premultiplied);
                texture = keepUpload(updates, key, deep, full ? QRhiTexture::RGBA32F : QRhiTexture::RGBA16F, layer.frame);
            } else {
                QImage image = stored.toImage({}, map);
                const QImage::Format want = premulRgba ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_RGBA8888;
                if (image.format() != want)
                    image = std::move(image).convertToFormat(want);
                texture = keepUpload(updates, key, image, QRhiTexture::RGBA8, layer.frame);
            }
        }
        if (!texture) {
            updates->release();
            return nullptr;
        }
        const QSizeF unrotatedShown = turned ? shown.transposed() : shown;
        size = boundedSize(unrotatedShown, texture->size);
        t0 = texture->texture;
    } else if (layer.kind == Layer::Frame && layer.frame) {
        const VideoFrame &frame = *layer.frame;
        turned = frame.rotation == 90 || frame.rotation == 270;
        const QSizeF unrotatedShown = turned ? shown.transposed() : shown;
        const QSizeF unrotatedDisplay = turned ? QSizeF(frame.display).transposed() : QSizeF(frame.display);
        size = boundedSize(unrotatedShown, unrotatedDisplay);
        const QSize full(frame.width, frame.height), half((frame.width + 1) / 2, (frame.height + 1) / 2);
        // A frame shown again (a paused redraw, the same frame on two
        // layers) keeps its planes on the GPU while it lives.
        auto upload = [&](QSize planeSize, QRhiTexture::Format format, int plane, int bytesPerPixel) {
            Q_UNUSED(bytesPerPixel)
            const UploadKey key{2, quint64(quintptr(layer.frame.get())), quint64(plane)};
            Texture *texture = keptUpload(key);
            if (!texture) {
                const qint64 bytes = qint64(frame.stride(plane)) * planeSize.height();
                // Vulkan, Metal, and D3D11 copy into a staging buffer or driver
                // texture synchronously when beginPass()/resourceUpdate() runs
                // while `frame` is still alive on the stack. OpenGL defers
                // glTexSubImage2D until endFrame()/endOffscreenFrame(), so it
                // must keep an owning QByteArray copy.
                const auto *data = reinterpret_cast<const char *>(frame.data(plane));
                const QByteArray pixels = canBorrowUploadData(m_rhi->backend())
                    ? QByteArray::fromRawData(data, bytes) : QByteArray(data, bytes);
                QRhiTextureSubresourceUploadDescription description(pixels);
                description.setDataStride(quint32(frame.stride(plane)));
                description.setSourceSize(planeSize);
                texture = keepUpload(updates, key, planeSize, format, QRhiTextureUploadDescription({0, 0, description}), bytes,
                                     layer.frame);
            }
            return texture ? texture->texture : nullptr;
        };
        if (frame.format == VideoFrame::YUV420P) {
            mode = kModeYuv;
            t0 = upload(full, QRhiTexture::R8, 0, 1);
            t1 = upload(half, QRhiTexture::R8, 1, 1);
            t2 = upload(half, QRhiTexture::R8, 2, 1);
        } else if (frame.format == VideoFrame::NV12) {
            mode = kModeNv12;
            t0 = upload(full, QRhiTexture::R8, 0, 1);
            t1 = upload(half, QRhiTexture::RG8, 1, 2);
        } else if (frame.format == VideoFrame::YUV420P16) {
            mode = kModeYuv;
            t0 = upload(full, QRhiTexture::R16, 0, 2);
            t1 = upload(half, QRhiTexture::R16, 1, 2);
            t2 = upload(half, QRhiTexture::R16, 2, 2);
        } else if (frame.format == VideoFrame::P010) {
            mode = kModeNv12;
            t0 = upload(full, QRhiTexture::R16, 0, 2);
            t1 = upload(half, QRhiTexture::RG16, 1, 4);
        } else {
            // Premultiply straight VideoFrame::RGBA once on GPU upload so
            // hardware bilinear filtering never creates dark fringes along
            // transparent edges (matches Layer::Image; shader unpremultiplies
            // via wipe.w == 1).
            const UploadKey key{2, quint64(quintptr(layer.frame.get())), 0};
            Texture *texture = keptUpload(key);
            if (!texture) {
                const QImage straight(frame.data(0), frame.width, frame.height, frame.stride(0), QImage::Format_RGBA8888);
                const QImage premul = straight.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
                texture = keepUpload(updates, key, premul, QRhiTexture::RGBA8, layer.frame);
            }
            t0 = texture ? texture->texture : nullptr;
            premultiplied = true;
        }
        yuv = yuvMatrix(frame.colorspace, frame.fullRange, frame.bits);
        sampleScale = frame.sampleScale();
        transfer = frame.format == VideoFrame::RGBA ? 0 : frame.transfer;
        if (!t0) {
            updates->release();
            return nullptr;
        }
    } else if (layer.kind == Layer::Image && !layer.image.isNull()) {
        // Titles, stills and captions are the same QImage frame after frame:
        // kept on the GPU by its cache key, and ARGB32 premultiplied goes up
        // as BGRA8 with no swizzled copy. Check the upload cache before
        // running hdrsoft::sdrToWorking() so lifted HDR graphics stay cached
        // across frames instead of reconverting and re-uploading every frame.
        lifted = m_working && m_outputMap.inverseGraphics;
        const bool deep = lifted || layer.image.depth() > 32;
        const bool full = deep && deepFormat() == QRhiTexture::RGBA32F;
        const UploadKey key{1, quint64(layer.image.cacheKey()),
                            imageUploadVariantKey(lifted, m_working, m_outputMap,
                                                  colorpipe::options().hdrWhite.load(), full)};
        Texture *texture = keptUpload(key);
        if (!texture) {
            const QImage picture = lifted ? hdrsoft::sdrToWorking(layer.image, m_working, true, m_outputMap) : layer.image;
            if (full) // a 16-bit export's 16-bit stills, whole
                texture = keepUpload(updates, key, picture.convertToFormat(QImage::Format_RGBA32FPx4_Premultiplied), QRhiTexture::RGBA32F);
            else if (picture.depth() > 32 && m_halfFloatTargets)
                texture = keepUpload(updates, key, picture.convertToFormat(QImage::Format_RGBA16FPx4_Premultiplied), QRhiTexture::RGBA16F);
            else if (layer.image.format() == QImage::Format_ARGB32_Premultiplied && QSysInfo::ByteOrder == QSysInfo::LittleEndian
                && m_rhi->isTextureFormatSupported(QRhiTexture::BGRA8))
                texture = keepUpload(updates, key, layer.image, QRhiTexture::BGRA8);
            else
                texture = keepUpload(updates, key, layer.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied));
        }
        if (!texture) {
            updates->release();
            return nullptr;
        }
        size = boundedSize(shown, texture->size);
        t0 = texture->texture;
        premultiplied = true;
        // A plain picture (no grade, crop, mask, key, effects, blur or room
        // around it) in an SDR sequence is composited straight from its
        // texture: the source pass would copy it unchanged.
        if (!m_working && isPlainSourceLayer(layer)) {
            if (updates)
                cb->resourceUpdate(updates);
            return texture;
        }
    } else if (layer.kind == Layer::Nested && layer.nested) {
        const QSize nestedSize = boundedSize(shown, QSizeF(layer.nested->width, layer.nested->height));
        updates->release();
        Texture *nested = renderNested(cb, *layer.nested, nestedSize);
        if (!nested)
            return nullptr;
        // `nested` is already a premultiplied render-target texture in
        // `m_working` color space. When the nest clip has no source-pass
        // grade, crop, mask, effects, styles, blur, pad or motion blur,
        // composite it directly and skip a redundant full-res FBO copy pass.
        if (isPlainSourceLayer(layer))
            return nested;
        updates = m_rhi->nextResourceUpdateBatch();
        size = nestedSize;
        t0 = nested->texture;
        flip = flipRt;
        premultiplied = true;
    } else {
        updates->release();
        return nullptr;
    }

    // Room around the layer, as a fraction of the padded texture per side.
    QSizeF padFraction;
    if (layer.pad > 0 && !layer.size.isEmpty()) {
        QSizeF grow((layer.size.width() + 2 * layer.pad) / layer.size.width(),
                    (layer.size.height() + 2 * layer.pad) / layer.size.height());
        if (turned)
            grow.transpose();
        size = QSize(qBound(1, int(std::ceil(size.width() * grow.width())), 8192),
                     qBound(1, int(std::ceil(size.height() * grow.height())), 8192));
        padFraction = QSizeF((1 - 1 / grow.width()) / 2, (1 - 1 / grow.height()) / 2);
    }
    Texture *target = acquire(size, targetFormat(), true);
    if (!target) {
        updates->release();
        return nullptr;
    }
    Draw *draw = nextDraw();
    Uniforms u = baseUniforms(projectionFor(m_rhi, size), fullQuad(size));
    put(u.yuv, yuv);
    put(u.crop, layer.crop.left(), layer.crop.top(), layer.crop.right(), layer.crop.bottom());
    const ColorParams &c = layer.color;
    put(u.c1, c.exposure, c.contrast, c.highlights, c.shadows);
    put(u.c2, c.whites, c.blacks, c.temperature, c.tint);
    put(u.c3, c.saturation, c.vibrance, c.bw, c.invert);
    put(u.tintBlack, c.tintBlack.redF(), c.tintBlack.greenF(), c.tintBlack.blueF(), c.tintAmount);
    QRhiTexture *lutTexture = nullptr;
    if (c.lut && !c.lut->isNull())
        lutTexture = this->lutTexture(updates, c.lut);
    put(u.tintWhite, c.tintWhite.redF(), c.tintWhite.greenF(), c.tintWhite.blueF(), lutTexture ? c.lut->size : 0);
    put(u.misc, mode, flip ? 1 : 0, 1, c.active ? 1 : 0);
    // A picture made in SDR is lifted into an HDR sequence's working space;
    // decoded frames are converted by their transfer, nests already are.
    const bool sdrSource = layer.kind == Layer::Image || (layer.kind == Layer::Frame && mode == kModeRgba);
    put(u.wipe, float(m_working), sdrSource && !lifted ? 1 : 0, 0, premultiplied ? 1 : 0);
    const SourceParams &sp = layer.source;
    put(u.fx1, sp.mosaicX, sp.mosaicY, (sp.flipH ? 1 : 0) + (sp.flipV ? 2 : 0), sp.sharpen);
    put(u.fx2, sp.key ? 1 : 0, sp.keyTolerance, sp.keySoftness, sp.keySpill);
    const QColor &k = sp.keyColor;
    put(u.keyColor, k.redF(), k.greenF(), k.blueF(), k.greenF() >= k.redF() && k.greenF() >= k.blueF() ? 1 : k.blueF() >= k.redF() ? 2 : 0);
    put(u.fx3, c.brightness, c.gamma, c.vignette, c.vignetteMid);
    const QSize sourceSize = layer.kind == Layer::Frame && layer.frame ? QSize(layer.frame->width, layer.frame->height)
                           : layer.kind == Layer::Image ? layer.image.size() : size;
    // w: a Lumetri mask's opacity (negative inverted), 0 for none.
    const Layer::ColorMask &colorMask = layer.colorMask;
    // The coverage is drawn inverted and faded (layerfx::maskCoverage), so
    // the shader takes it as it is.
    const float colorMasked = colorMask.shape > 0 && c.active ? 1.0f : 0.0f;
    put(u.fx4, c.vignetteFeather, 1.0f / qMax(1, sourceSize.width()), 1.0f / qMax(1, sourceSize.height()), colorMasked);
    put(u.fx5, sp.mirror ? 1 : 0, sp.mirrorX, sp.mirrorY, sp.mirrorAngle);
    put(u.fx6, sp.noise, sp.noiseColor ? 1 : 0, sp.noiseSeed, sp.lens);
    put(u.fx7, sp.unsharpAmount, sp.unsharpRadius, sp.unsharpThreshold, float(qDegreesToRadians(layer.maskRotation)));
    put(u.fx9, transfer, sampleScale, colorpipe::options().tetrahedral ? 1 : 0, colorpipe::options().hdrWhite);
    // A shadow with stylize passes takes its color after them (gpustylize.cpp).
    const bool tintNow = layer.silhouette && layer.styles.isEmpty();
    put(u.fx10, float(padFraction.width()), float(padFraction.height()), tintNow ? 1 : 0, colorpipe::options().linearEffects ? 1 : 0);
    put(u.fx11, layer.silhouetteColor.redF(), layer.silhouetteColor.greenF(), layer.silhouetteColor.blueF(), sp.fields);
    put(u.fx12, layer.toneMap.method, layer.toneMap.gain, layer.toneMap.contrast, layer.toneMap.knee);
    put(u.fx13, layer.toneMap.highlightSat, layer.toneMap.gamutCompress ? 1 : 0, c.vignetteRound,
        c.hdrWhite > 0 ? c.hdrWhite : colorpipe::options().hdrWhite.load());
    u.blur[2] = c.hdrPeak;
    u.blur[3] = c.hdrSpecular;
    put(u.fx14, c.styleVigX, c.styleVigY, c.styleVigAngle, c.styleVigAspect);
    put(u.fx15, c.styleVig, c.styleVigSize, c.styleVigFeather, c.styleVigRound);
    put(u.fx16, c.styleVigColor, c.styleVigSoftness, c.styleVigOpacity, 0);
    // Render every opacity mask (ellipse, rectangle, rounded rect, polygon,
    // bezier, and multi-mask combinations) through layerfx::maskCoverage so
    // expansion, Gaussian feather, aspect-correct rotation, 0% opacity, and
    // blend modes match CPU/export pixel-for-pixel (and hit maskCoverage's LRU cache).
    if (layer.maskShape > 0) {
        put(u.mask1, maskshape::Polygon, 1, 0, 0);
        put(u.mask2, layer.maskRect.x(), layer.maskRect.y(), layer.maskRect.width(), layer.maskRect.height());
    }
    // Red: Opacity mask(s); green: Lumetri/color mask(s).
    QRhiTexture *maskTexture = nullptr;
    const bool opacityDrawn = layer.maskShape > 0;
    if ((opacityDrawn || colorMasked != 0) && !layer.size.isEmpty()) {
        const QSize maskSize = layer.size.toSize().scaled(1024, 1024, Qt::KeepAspectRatio).boundedTo(layer.size.toSize()).expandedTo(QSize(8, 8));
        QImage red;
        if (opacityDrawn) {
            layerfx::Pass::Mask all;
            all.shape = layer.maskShape;
            all.rect = layer.maskRect;
            all.rotation = layer.maskRotation;
            all.roundness = layer.maskRoundness;
            all.expansion = layer.maskExpansion;
            all.feather = layer.maskFeather;
            all.opacity = layer.maskOpacity;
            all.invert = layer.maskInvert;
            all.points = layer.maskPoints;
            all.handles = layer.maskHandles;
            all.layerSize = layer.size;
            all.more = layer.maskMore;
            red = layerfx::maskCoverage(all, maskSize);
        }
        QImage green;
        if (colorMasked != 0) {
            Layer::ColorMask sized = colorMask;
            sized.layerSize = layer.size;
            green = layerfx::maskCoverage(sized, maskSize);
        }
        maskTexture = GpuRenderer::maskTexture(updates, red, green);
    }
    updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
    bind(draw, t0, t1, t2, lutTexture, maskTexture);
    ++m_sourcePasses;
    cb->beginPass(target->target, Qt::transparent, {1.0f, 0}, updates);
    drawQuad(cb, target->pass, kBlendReplace | kSourceShader, draw, size);
    cb->endPass();

    if (!layer.styles.isEmpty())
        target = stylize(cb, target, layer, padFraction);

    // Passes placed before the blur (Particles under a Gaussian Blur).
    const int blurAt = layer.blur > 0.5 ? std::clamp(layer.blurAfter, 0, int(layer.fx.size())) : 0;
    if (blurAt > 0)
        target = applyFx(cb, target, layer, 0, blurAt);
    if (layer.blur > 0.5 && target) {
        // Separable Gaussian: across into a scratch texture, then down back.
        const float radius = float(layer.blur * size.width() / qMax(1.0, (turned ? layer.size.height() : layer.size.width()) + 2 * layer.pad));
        Texture *scratch = acquire(size, targetFormat(), true);
        if (scratch) {
            for (int direction = 0; direction < 2; ++direction) {
                Texture *from = direction == 0 ? target : scratch;
                Texture *to = direction == 0 ? scratch : target;
                QRhiResourceUpdateBatch *blurUpdates = m_rhi->nextResourceUpdateBatch();
                Draw *blurDraw = nextDraw();
                Uniforms b = baseUniforms(projectionFor(m_rhi, size), fullQuad(size));
                put(b.misc, kModeBlur, flipRt ? 1 : 0, 1, 0);
                if (layer.blurAngle >= 0) {
                    // Directional: both passes along the angle, each half as long.
                    const double a = qDegreesToRadians(layer.blurAngle);
                    put(b.blur, float(std::cos(a) / size.width()), float(std::sin(a) / size.height()), radius * 0.7f, 0);
                } else {
                    put(b.blur, direction == 0 ? 1.0f / size.width() : 0, direction == 1 ? 1.0f / size.height() : 0, radius, 0);
                }
                blurUpdates->updateDynamicBuffer(blurDraw->uniforms, 0, sizeof(Uniforms), &b);
                bind(blurDraw, from->texture);
                cb->beginPass(to->target, Qt::transparent, {1.0f, 0}, blurUpdates);
                drawQuad(cb, to->pass, kBlendReplace, blurDraw, size);
                cb->endPass();
            }
            scratch->used = true;
        }
    }
    if (layer.fx.size() > blurAt)
        target = applyFx(cb, target, layer, blurAt, int(layer.fx.size()));
    return target;
}

std::array<GpuRenderer::Texture *, 3> GpuRenderer::prepareTransition(QRhiCommandBuffer *cb, const Layer &layer, QSize size)
{
    std::array<Texture *, 3> side{nullptr, nullptr, nullptr};
    FrameLayers empty;
    empty.transparent = true;
    side[0] = renderNested(cb, layer.from ? *layer.from : empty, size);
    side[1] = renderNested(cb, layer.to ? *layer.to : empty, size);
    const QImage &gradient = layer.transition.gradient;
    if (!gradient.isNull()) {
        // The same picture for the whole transition: kept by its cache key.
        const UploadKey key{6, quint64(gradient.cacheKey()), 0};
        if (!(side[2] = keptUpload(key))) {
            QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
            side[2] = keepUpload(updates, key, gradient.convertToFormat(QImage::Format_RGBA8888));
            cb->resourceUpdate(updates);
        }
    }
    return side;
}

GpuRenderer::Texture *GpuRenderer::renderNested(QRhiCommandBuffer *cb, const FrameLayers &frame, QSize size)
{
    const QRhiTexture::Format format = targetFormat();
    const bool cacheable = !frame.layers.isEmpty();
    const NestedKey key{&frame, size.width(), size.height(), format};
    if (cacheable) {
        if (Texture *cached = m_nestedCache.value(key, nullptr)) {
            ++m_nestedReuses;
            return cached;
        }
    }
    Texture *target = acquire(size, format, true);
    if (!target)
        return nullptr;
    ++m_nestedRenders;
    composite(cb, target->target, target->pass, frame, QRectF(QPointF(0, 0), QSizeF(size)),
              frame.transparent ? QColor(Qt::transparent) : QColor(Qt::black), true, {}, size);
    if (cacheable)
        m_nestedCache.insert(key, target);
    return target;
}

void GpuRenderer::composite(QRhiCommandBuffer *cb, QRhiRenderTarget *target, QRhiRenderPassDescriptor *pass,
                            const FrameLayers &frame, const QRectF &viewport, const QColor &background, bool clearAll,
                            const QVector<Overlay> &overlays, QSize targetSize)
{
    Q_UNUSED(clearAll)
    const double scale = viewport.width() / qMax(1, frame.width);
    QVector<Texture *> prepared, mattes;
    QVector<Texture *> blurred(frame.layers.size(), nullptr); // motion blur's averages, by layer
    QVector<std::array<Texture *, 3>> sides(frame.layers.size(), {nullptr, nullptr, nullptr});
    prepared.reserve(frame.layers.size());
    // Transition sides and mattes are looked up by position (0 to 1 across
    // the viewport), so they need the viewport's shape and not its size.
    // Zoomed in, the viewport is many times the frame: a 4K sequence at
    // 400% on a HiDPI screen asked for 15360x8640 half-float targets, about
    // 1 GB each and past most texture limits. The sequence's own size (or
    // the target's, when that is larger) holds all the detail there is.
    QSize viewportSize = viewport.size().toSize().expandedTo(QSize(1, 1));
    {
        const QSize most = QSize(frame.width, frame.height).expandedTo(targetSize).expandedTo(QSize(16, 16))
                               .boundedTo(QSize(m_maxTextureSize, m_maxTextureSize));
        if (viewportSize.width() > most.width() || viewportSize.height() > most.height())
            viewportSize = viewportSize.scaled(most, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    }
    for (const Layer &layer : frame.layers) {
        if (layer.kind == Layer::Transition) {
            // Both sides of a transition, drawn alone the size of the frame.
            std::array<Texture *, 3> &side = sides[prepared.size()];
            side = prepareTransition(cb, layer, viewportSize);
            prepared.append(side[0] && side[1] ? side[1] : nullptr);
            mattes.append(nullptr);
            continue;
        }
        prepared.append(prepare(cb, layer, scale));
        if (!layer.motionSamples.isEmpty() && (prepared.last() || layer.kind == Layer::Solid))
            blurred[prepared.size() - 1] = motionBlur(cb, layer, prepared.last(), viewport, scale, targetSize, frame.linear);
        // A Track Matte Key's matte, drawn the size of this frame's viewport
        // so the composite can look it up by position.
        mattes.append(layer.matte ? renderNested(cb, *layer.matte, viewportSize) : nullptr);
    }
    const QColor frameColor = frame.transparent ? QColor(Qt::transparent) : QColor(Qt::black);
    // Composite in Linear Color: SDR through gamma 2.2; an HDR sequence as
    // light relative to HDR Graphics White (A1 143).
    const bool linear = frame.linear;

    const QMatrix4x4 projection = projectionFor(m_rhi, targetSize);
    const bool flipRt = m_rhi->isYUpInFramebuffer();
    struct Pending { Draw *draw; int blend; };

    // Draws for one layer composited normally into a target of targetSize.
    auto layerDraw = [&](QRhiResourceUpdateBatch *updates, int index) -> Draw * {
        const Layer &layer = frame.layers[index];
        Texture *texture = prepared[index];
        Draw *draw = nextDraw();
        if (layer.kind == Layer::Transition) {
            QMatrix4x4 model;
            model.translate(float(viewport.center().x()), float(viewport.center().y()));
            model.scale(float(viewport.width()), float(viewport.height()));
            TransitionUniforms u{};
            put(u.mvp, projection * model);
            put(u.model, model);
            const transitions::Packed packed = transitions::pack(layer.transition, QSizeF(frame.width, frame.height), viewport.size());
            std::copy(packed.begin(), packed.end(), u.values);
            // Its own slot: frame.z is the modern transitions' "e" (Slide's
            // motion style), which this used to overwrite with 203 nits.
            u.values[36] = float(colorpipe::options().hdrWhite);
            put(u.values + 28, float(viewport.x()), float(viewport.y()), flipRt ? 1 : 0, linear ? 1 + m_working : 0);
            updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(TransitionUniforms), &u);
            const std::array<Texture *, 3> &side = sides[index];
            bind(draw, side[0]->texture, side[1]->texture, side[2] ? side[2]->texture : nullptr);
            return draw;
        }
        if (Texture *average = blurred[index]) {
            // Motion blur: the samples' average, already placed in a
            // target-sized texture, goes in with the layer's opacity and matte.
            Uniforms u = baseUniforms(projection, fullQuad(targetSize));
            put(u.misc, kModeComposite, flipRt ? 1 : 0, float(layer.opacity), 0);
            put(u.seq, float(viewport.x()), float(viewport.y()), float(viewport.width()), float(viewport.height()));
            // (already linear light when compositing in linear: the samples were)
            put(u.fx8, layer.matte ? 1 : 0, layer.matteLuma ? 1 : 0, layer.matteInvert ? 1 : 0, 0);
            updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
            Texture *matte = mattes[index];
            bind(draw, average->texture, matte ? matte->texture : nullptr);
            return draw;
        }
        const int turn = layer.kind == Layer::Frame && layer.frame ? layer.frame->rotation : 0;
        const QSizeF unrotated = ((turn == 90 || turn == 270) ? layer.size.transposed() : layer.size)
                                 + QSizeF(2 * layer.pad, 2 * layer.pad);
        QMatrix4x4 model;
        const QPointF pivot = viewport.topLeft() + (layer.center + layer.anchor) * scale;
        model.translate(float(pivot.x()), float(pivot.y()));
        model.rotate(float(layer.rotation + (layer.kind == Layer::Solid ? 0 : turn)), 0, 0, 1);
        model.translate(float(-layer.anchor.x() * scale), float(-layer.anchor.y() * scale));
        model.scale(float(unrotated.width() * scale), float(unrotated.height() * scale));
        Uniforms u = baseUniforms(projection, model);
        if (layer.kind == Layer::Solid) {
            put(u.misc, kModeSolid, 0, float(layer.opacity), 0);
            const bool lift = m_working && m_outputMap.inverseGraphics;
            const QColor solid = lift ? hdrsoft::colorToWorking(layer.solid, m_working, m_outputMap) : layer.solid;
            put(u.solid, solid.redF(), solid.greenF(), solid.blueF(), solid.alphaF());
            put(u.wipe, float(m_working), lift ? 1 : 0, 0, 0);
            put(u.fx9, 0, 1, 0, colorpipe::options().hdrWhite);
        } else {
            // Render targets come upside down where framebuffers have y up;
            // a picture composited straight from its upload doesn't.
            const bool upright = texture && !texture->renderTarget;
            put(u.misc, kModeComposite, flipRt && !upright ? 1 : 0, float(layer.opacity), 0);
            // Linear light in an HDR sequence decodes its working space.
            put(u.wipe, float(m_working), 0, 0, 0);
            put(u.fx9, 0, 1, 0, colorpipe::options().hdrWhite);
        }
        put(u.seq, float(viewport.x()), float(viewport.y()), float(viewport.width()), float(viewport.height()));
        Texture *matte = mattes[index];
        put(u.fx8, layer.matte ? 1 : 0, layer.matteLuma ? 1 : 0, layer.matteInvert ? 1 : 0, linear ? 1 : 0);
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        // A matte that couldn't render still hides the layer, as an empty one would.
        bind(draw, texture ? texture->texture : nullptr, matte ? matte->texture : nullptr);
        return draw;
    };
    auto solidDraw = [&](QRhiResourceUpdateBatch *updates, const QRectF &rect, const QColor &color) -> Draw * {
        Draw *draw = nextDraw();
        QMatrix4x4 model;
        model.translate(float(rect.center().x()), float(rect.center().y()));
        model.scale(float(rect.width()), float(rect.height()));
        Uniforms u = baseUniforms(projection, model);
        put(u.misc, kModeSolid, 0, 1, 0);
        put(u.solid, color.redF(), color.greenF(), color.blueF(), color.alphaF());
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        bind(draw, nullptr);
        return draw;
    };
    auto fullDraw = [&](QRhiResourceUpdateBatch *updates, int mode, QRhiTexture *t0, QRhiTexture *t1, int blend,
                        int toGamma = 0, bool toOutput = false) -> Draw * {
        Draw *draw = nextDraw();
        Uniforms u = baseUniforms(projection, fullQuad(targetSize));
        put(u.misc, mode, flipRt ? 1 : 0, 1, 0);
        put(u.fx4, 0, 0, 0, float(blend));
        put(u.fx8, 0, 0, 0, toGamma ? 2 : 0);
        if (toGamma) {
            // Back from linear light into the working space.
            put(u.wipe, float(m_working), 0, 0, 0);
            put(u.fx9, 0, 1, 0, colorpipe::options().hdrWhite);
        }
        if (toOutput && m_outputConversion) {
            // The HDR composite to the output: the monitors' SDR (tone
            // mapped as the sequence says) or an export's HDR transfer.
            put(u.wipe, float(m_working), 0, float(m_outputConversion), 0);
            put(u.fx9, 0, 1, 0, colorpipe::options().hdrWhite);
            put(u.fx12, m_outputMap.method, m_outputMap.gain, m_outputMap.contrast, m_outputMap.knee);
            put(u.fx13, m_outputMap.highlightSat, m_outputMap.gamutCompress ? 1 : 0, 0, 0);
        }
        updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
        bind(draw, t0, t1);
        return draw;
    };
    auto drawable = [&](int i) { return frame.layers[i].kind == Layer::Solid || prepared[i] || blurred[i]; };
    auto pipelineFor = [&](int i) {
        const Layer &layer = frame.layers[i];
        return layer.kind == Layer::Transition ? transitionBlend(transitions::shaderFamily(layer.transition.kind)) : 0;
    };

    // Composite in Linear Color goes the accumulating way below, in half
    // floats where there are some: each layer goes in as linear light and
    // the sum comes back to gamma at the end.
    // So does an HDR sequence, in half floats, with the conversion to the
    // output at the end.
    bool advanced = linear || m_working;
    for (int i = 0; i < frame.layers.size(); ++i)
        advanced |= drawable(i) && frame.layers[i].blend != effects::Normal;

    if (!advanced) {
        // Everything is Normal: one pass straight into the target.
        QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
        QVector<Pending> draws;
        if (!frame.transparent)
            draws.append({solidDraw(updates, viewport, Qt::black), kBlendReplace});
        for (int i = 0; i < frame.layers.size(); ++i)
            if (drawable(i))
                draws.append({layerDraw(updates, i), pipelineFor(i)});
        for (const Overlay &overlay : overlays)
            draws.append({solidDraw(updates, overlay.rect, overlay.color), 0});
        cb->beginPass(target, background, {1.0f, 0}, updates);
        for (const Pending &p : draws)
            drawQuad(cb, pass, p.blend, p.draw, targetSize);
        cb->endPass();
        return;
    }

    // Blend modes need the backdrop: accumulate into a texture; each
    // blended layer renders alone, then a shader pass mixes it in.
    const QRhiTexture::Format accumulation = (linear || m_working || m_deepOutput) && m_halfFloatTargets
                                                 ? deepFormat() : QRhiTexture::RGBA8;
    Texture *accumulate = acquire(targetSize, accumulation, true);
    Texture *spare = acquire(targetSize, accumulation, true);
    Texture *single = acquire(targetSize, accumulation, true);
    if (!accumulate || !spare || !single) {
        // Returning without a pass left the last frame's pixels on the
        // monitor and handed an export the previous frame as this one.
        // Cleared and marked failed: the caller composites on the CPU.
        m_failed = true;
        for (Texture *texture : {accumulate, spare, single})
            if (texture)
                texture->used = false;
        cb->beginPass(target, background, {1.0f, 0});
        cb->endPass();
        return;
    }
    QVector<Pending> run;
    QRhiResourceUpdateBatch *runUpdates = m_rhi->nextResourceUpdateBatch();
    bool first = true;
    auto flushRun = [&] {
        if (run.isEmpty() && !first)
            return;
        // The first pass clears; later ones redraw the accumulated image
        // as their base, since a pass starts from a cleared target.
        Texture *into = first ? accumulate : spare;
        QVector<Pending> draws;
        if (first) {
            draws.append({solidDraw(runUpdates, QRectF(QPointF(0, 0), QSizeF(targetSize)), background), kBlendReplace});
            draws.append({solidDraw(runUpdates, viewport, frameColor), kBlendReplace});
        } else {
            draws.append({fullDraw(runUpdates, kModeComposite, accumulate->texture, nullptr, 0), kBlendReplace});
        }
        draws += run;
        cb->beginPass(into->target, Qt::transparent, {1.0f, 0}, runUpdates);
        for (const Pending &p : draws)
            drawQuad(cb, into->pass, p.blend, p.draw, targetSize);
        cb->endPass();
        if (!first)
            std::swap(accumulate, spare);
        first = false;
        run.clear();
        runUpdates = m_rhi->nextResourceUpdateBatch();
    };
    for (int i = 0; i < frame.layers.size(); ++i) {
        if (!drawable(i))
            continue;
        const Layer &layer = frame.layers[i];
        if (layer.blend == effects::Normal) {
            run.append({layerDraw(runUpdates, i), pipelineFor(i)});
            continue;
        }
        flushRun();
        // The layer alone, then blended onto the backdrop.
        QRhiResourceUpdateBatch *u1 = m_rhi->nextResourceUpdateBatch();
        Draw *alone = layerDraw(u1, i);
        cb->beginPass(single->target, Qt::transparent, {1.0f, 0}, u1);
        drawQuad(cb, single->pass, pipelineFor(i), alone, targetSize);
        cb->endPass();
        QRhiResourceUpdateBatch *u2 = m_rhi->nextResourceUpdateBatch();
        Draw *mix = fullDraw(u2, 6, accumulate->texture, single->texture, layer.blend);
        cb->beginPass(spare->target, Qt::transparent, {1.0f, 0}, u2);
        drawQuad(cb, spare->pass, kBlendReplace, mix, targetSize);
        cb->endPass();
        std::swap(accumulate, spare);
    }
    flushRun();
    runUpdates->release();

    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    QVector<Pending> draws;
    if (target == m_finalTarget && m_working && m_keepWorking) {
        // The scopes' copy, in the working space (no conversion to the
        // screen, no overlays).
        if (Texture *copy = acquire(targetSize, QRhiTexture::RGBA8, true)) {
            QRhiResourceUpdateBatch *u = m_rhi->nextResourceUpdateBatch();
            Draw *plain = fullDraw(u, kModeComposite, accumulate->texture, nullptr, 0, linear ? 1 : 0, false);
            cb->beginPass(copy->target, Qt::black, {1.0f, 0}, u);
            drawQuad(cb, copy->pass, kBlendReplace, plain, targetSize);
            cb->endPass();
            m_workingCopy = copy->texture;
        }
    }
    draws.append({fullDraw(updates, kModeComposite, accumulate->texture, nullptr, 0, linear ? 1 : 0, target == m_finalTarget),
                  kBlendReplace});
    for (const Overlay &overlay : overlays)
        draws.append({solidDraw(updates, overlay.rect, overlay.color), 0});
    cb->beginPass(target, background, {1.0f, 0}, updates);
    for (const Pending &p : draws)
        drawQuad(cb, pass, p.blend, p.draw, targetSize);
    cb->endPass();
}

QRhiTexture *GpuRenderer::scopeCopy(QRhiCommandBuffer *cb, QRhiTexture *source, const QRectF &part, QSize size, float gamma)
{
    if (!m_valid || !cb || !source || size.isEmpty())
        return nullptr;
    Texture *copy = acquire(size, QRhiTexture::RGBA8, true);
    if (!copy)
        return nullptr;
    QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
    Draw *draw = nextDraw();
    Uniforms u = baseUniforms(projectionFor(m_rhi, size), fullQuad(size));
    put(u.misc, kModeScopeCopy, m_rhi->isYUpInFramebuffer() ? 1 : 0, 1, 0);
    put(u.crop, float(part.x()), float(part.y()), float(part.width()), float(part.height()));
    put(u.fx3, 0, std::max(0.001f, gamma), 0, 0);
    updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(Uniforms), &u);
    bind(draw, source);
    cb->beginPass(copy->target, Qt::black, {1.0f, 0}, updates);
    drawQuad(cb, copy->pass, kBlendReplace, draw, size);
    cb->endPass();
    return copy->texture;
}

namespace {
std::atomic<quint64> g_trimSerial{0};
}

void GpuRenderer::requestTrimAll()
{
    g_trimSerial.fetch_add(1, std::memory_order_relaxed);
}

quint64 GpuRenderer::trimSerial()
{
    return g_trimSerial.load(std::memory_order_relaxed);
}

void GpuRenderer::trim()
{
    for (auto it = m_uploads.begin(); it != m_uploads.end(); ++it)
        it->texture->pinned = false;
    m_uploads.clear();
    m_uploadBytesKept = 0;
    for (auto it = m_textures.begin(); it != m_textures.end();) {
        if (!(*it)->used) {
            destroy(*it);
            it = m_textures.erase(it);
        } else {
            ++it;
        }
    }
}

bool GpuRenderer::render(QRhiCommandBuffer *cb, QRhiRenderTarget *target, const FrameLayers &frame,
                         const QRectF &viewport, const QColor &background, const QVector<Overlay> &overlays)
{
    if (!m_valid || !cb || !target)
        return false;
    QRhiResourceUpdateBatch *base = m_rhi->nextResourceUpdateBatch();
    if (!ensureBase(base)) {
        base->release();
        ++m_failedRenders;
        return false;
    }
    cb->resourceUpdate(base);
    m_failed = false;
    t_textureLimit = m_maxTextureSize;

    m_drawIndex = 0;
    ++m_frameSerial;
    m_uploadedBytes = 0;
    m_reusedUploads = 0;
    m_nestedCache.clear();
    m_nestedRenders = 0;
    m_nestedReuses = 0;
    m_sourcePasses = 0;
    m_pipelineByPass.clear();
    for (Texture *texture : m_textures)
        texture->used = false;

    // HDR timelines need half-float targets; without them the sequence
    // composites in SDR as before.
    m_working = frame.working > 0 && m_halfFloatTargets ? frame.working : 0;
    m_outputConversion = m_working && frame.output != m_working ? frame.output + 1 : 0;
    m_outputMap = frame.toneMap;
    m_finalTarget = target;
    m_workingCopy = nullptr;

    // A transition's shader is by far the largest here, and its pipeline
    // (with the one that draws each side into its own picture) was made
    // the first time playback reached a transition: the picture held while
    // the driver compiled it. Made on the second frame drawn instead,
    // before anything plays through one.
    // Only when a sequence has a transition (most first starts don't, and
    // the compile is 14.5 s on NVIDIA's Vulkan driver, 2.3 s on Metal), and
    // again in the working format once an HDR sequence draws: its nests
    // render to half-float targets, another pass format to the driver.
    // Each of the three transition shaders only for the kinds in use (#98).
    const int families = g_transitionFamilies.load(std::memory_order_relaxed);
    int warmWanted = 0;
    for (int family = 0; family < 3; ++family)
        if (families & (1 << family))
            warmWanted |= (targetFormat() == QRhiTexture::RGBA8 ? 1 : 3) << (2 * family);
    if ((m_transitionWarm & warmWanted) != warmWanted && m_frameSerial >= 2) {
        const int missing = warmWanted & ~m_transitionWarm;
        m_transitionWarm |= warmWanted;
        QElapsedTimer timer;
        timer.start();
        for (int family = 0; family < 3; ++family) {
            const int bits = (missing >> (2 * family)) & 3;
            if (bits & 1)
                pipeline(target->renderPassDescriptor(), transitionBlend(family));
            for (const QRhiTexture::Format format : {QRhiTexture::RGBA8, QRhiTexture::RGBA16F}) {
                if (!(bits & (format == QRhiTexture::RGBA8 ? 1 : 2)))
                    continue;
                if (Texture *side = acquire(QSize(16, 16), format, true)) {
                    pipeline(side->pass, kBlendReplace | kSourceShader);
                    pipeline(side->pass, kBlendReplace);
                    pipeline(side->pass, 0);
                    pipeline(side->pass, transitionBlend(family)); // a transition inside a nest
                    side->used = false;
                }
            }
        }
        // Worth a line when the driver had to compile (about 2.3 s on Metal
        // the first time after an install; its own cache serves it after).
        if (timer.elapsed() >= 50)
            qInfo("Transition pipelines compiled in %lld ms", static_cast<long long>(timer.elapsed()));
    }

    composite(cb, target, target->renderPassDescriptor(), frame, viewport, background, true, overlays,
              target->pixelSize());

    m_nestedCache.clear();
    // Textures left over from bigger frames or more layers are freed once
    // they have sat unused for a while; the rest are reused next frame.
    trimPool();
    m_failedRenders = m_failed ? m_failedRenders + 1 : 0;
    return !m_failed;
}
