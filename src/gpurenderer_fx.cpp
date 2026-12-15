#include "gpurenderer.h"
#include "colorlut.h"
#include "fx_modern.h"
#include "fx_puppet.h"
#include "layerfx.h"
#include <QFile>
#include <algorithm>
#include <cstring>
namespace {
struct alignas(16) FxUniforms {
    float mvp[16];
    float info[4];
    float info2[4];
    float sil[4];
    float p[96];
};
QShader loadFxShader(const QString &name) {
    QFile file(":/shaders/" + name + ".qsb");
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

int readsPerPixel(const layerfx::Pass &pass) {
    switch (pass.kind) {
    case 17: return 96;
    case 19: case 20: case 21: case 22: case 23: case 24: case 25: case 26: case 27: case 28:
    case 29: case 31: case 32: return 48;
    case 33: case 34: return 2 * std::clamp(int(pass.p[2] + 0.5f), 0, 80) + 2;
    case 100: return 64;
    case 101: return 99;
    case 102: case 103: case 104: case 105: return 33;
    case 120: case 121: case 126: case 131: case 141: return 40;
    default: return 4;
    }
}
}

int GpuRenderer::fxBands(QSize size, int readsPerPixel) {
    const qint64 reads = qint64(size.width()) * size.height() * std::max(1, readsPerPixel);
    const qint64 budget = std::max<qint64>(1, g_fxBandReads.load(std::memory_order_relaxed));
    const int most = std::max(1, size.height() / 8);
    return int(std::clamp<qint64>((reads + budget - 1) / budget, 1, most));
}

GpuRenderer::Texture *GpuRenderer::applyFx(QRhiCommandBuffer *cb, Texture *layerTexture, const Layer &layer) {
    static_assert(sizeof(FxUniforms) <= sizeof(Uniforms), "the per-draw buffers hold the main uniforms");
    if (!layerTexture) return layerTexture;
    if (!m_fxVertex.isValid()) { m_fxVertex = loadFxShader("layerfx.vert"); m_fxFragment = loadFxShader("layerfx.frag"); }
    if (!m_fxVertex.isValid() || !m_fxFragment.isValid()) return layerTexture;
    const QSize size = layerTexture->size;
    QMatrix4x4 projection = m_rhi->clipSpaceCorrMatrix();
    projection.ortho(0, size.width(), size.height(), 0, -1, 1);
    QMatrix4x4 model;
    model.translate(size.width() / 2.0f, size.height() / 2.0f); model.scale(size.width(), size.height());
    const QMatrix4x4 mvp = projection * model;
    const bool flip = m_rhi->isYUpInFramebuffer();
    Texture *current = layerTexture; Texture *previous = nullptr;
    for (int i = 0; i < layer.fx.size(); ++i) {
        const layerfx::Pass &pass = layer.fx[i];
        Texture *target = acquire(size, targetFormat(), true);
        if (!target) break;
        QRhiTexture *picture = nullptr;
        bool pictureFlipped = false;
        if (pass.input) {
            if (Texture *input = renderNested(cb, *pass.input, size)) { picture = input->texture; pictureFlipped = flip; }
        }
        QRhiResourceUpdateBatch *updates = m_rhi->nextResourceUpdateBatch();
        if (!pass.image.isNull()) {
            const UploadKey key{7, quint64(pass.image.cacheKey()), 0};
            Texture *uploaded = keptUpload(key);
            if (!uploaded) uploaded = keepUpload(updates, key, pass.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied));
            if (uploaded) picture = uploaded->texture;
        }
        QRhiTexture *maskTexture = nullptr, *lutTexture = nullptr;
        const bool ownMasks = !pass.channels.isEmpty();
        if (pass.lut && !pass.lut->isNull()) {
            const UploadKey key{4, quint64(quintptr(pass.lut.get())), 0};
            Texture *uploaded = keptUpload(key);
            if (!uploaded) uploaded = keepUpload(updates, key, pass.lut->image, QRhiTexture::RGBA8, pass.lut);
            if (uploaded) lutTexture = uploaded->texture;
        }
        if (ownMasks) {
            quint64 keys[4] = {0, 0, 0, 0};
            for (int k = 0; k < std::min<int>(4, pass.channels.size()); ++k)
                if (pass.channels[k].shape > 0) keys[k] = quint64(layerfx::maskCoverage(pass.channels[k], size).cacheKey());
            const auto turned = [](quint64 v) { return (v << 21) | (v >> 43); };
            const UploadKey key{8, keys[0] ^ turned(keys[1]) ^ (quint64(size.width()) << 48), keys[2] ^ turned(keys[3]) ^ quint64(size.height())};
            Texture *uploaded = keptUpload(key);
            if (!uploaded) uploaded = keepUpload(updates, key, layerfx::channelCoverage(pass, size));
            if (uploaded) maskTexture = uploaded->texture;
        } else if (pass.mask.shape > 0 && !pass.intermediate) {
            maskTexture = GpuRenderer::maskTexture(updates, layerfx::maskCoverage(pass.mask, size), QImage());
        }
        const bool modern = modernfx::isModernKind(pass.kind);
        if (modern && !m_fxModernFragment.isValid()) m_fxModernFragment = loadFxShader("modernfx.frag");
        if (modern && !m_fxModernFragment.isValid()) { updates->release(); continue; }
        const puppet::Warp *warp = pass.kind == layerfx::kPuppetKind ? pass.warp.get() : nullptr;
        if (warp && !m_puppetVertex.isValid()) m_puppetVertex = loadFxShader("puppet.vert");
        if (warp && (!m_puppetVertex.isValid() || warp->indices.empty())) { updates->release(); continue; }
        const int kind = warp ? 1002 : modern ? 1001 : 1000;
        QRhiGraphicsPipeline *pipeline = framePipeline(target->pass, kind);
        QByteArray key;
        if (!pipeline) {
            const QVector<quint32> format = target->pass->serializedFormat();
            key = QByteArray(reinterpret_cast<const char *>(format.constData()), format.size() * sizeof(quint32));
            key.append(warp ? 'p' : modern ? 'm' : 'l'); pipeline = m_fxPipelines.value(key);
        }
        if (!pipeline) {
            const Compiling compilingNow;
            pipeline = m_rhi->newGraphicsPipeline();
            QRhiGraphicsPipeline::TargetBlend blend;
            blend.enable = false; pipeline->setTargetBlends({blend});
            pipeline->setTopology(warp ? QRhiGraphicsPipeline::Triangles : QRhiGraphicsPipeline::TriangleStrip);
            if (!warp) pipeline->setFlags(QRhiGraphicsPipeline::UsesScissor);
            pipeline->setShaderStages({{QRhiShaderStage::Vertex, warp ? m_puppetVertex : m_fxVertex},
                                       {QRhiShaderStage::Fragment, modern ? m_fxModernFragment : m_fxFragment}});
            QRhiVertexInputLayout input;
            if (warp) {
                input.setBindings({{4 * sizeof(float)}});
                input.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}, {0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float)}});
            } else { input.setBindings({{2 * sizeof(float)}}); input.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}}); }
            pipeline->setVertexInputLayout(input); pipeline->setShaderResourceBindings(m_layout); pipeline->setRenderPassDescriptor(target->pass);
            if (!pipeline->create()) { delete pipeline; updates->release(); return current; }
            m_fxPipelines.insert(key, pipeline);
        }
        rememberPipeline(target->pass, kind, pipeline); FxUniforms u{};
        std::memcpy(u.mvp, mvp.constData(), sizeof(u.mvp));
        const float info[4] = {float(pass.kind), float(size.width()) / qMax(1, size.height()), 1.0f / qMax(1, size.width()), 1.0f / qMax(1, size.height())};
        std::memcpy(u.info, info, sizeof(info));
        u.info2[0] = flip ? 1 : 0; u.info2[1] = layer.silhouette && !pass.intermediate ? 1 : 0;
        u.info2[2] = pictureFlipped ? 1 : 0; u.info2[3] = maskTexture && !ownMasks && !warp ? 1 : 0;
        u.sil[0] = float(layer.silhouetteColor.redF()); u.sil[1] = float(layer.silhouetteColor.greenF());
        u.sil[2] = float(layer.silhouetteColor.blueF()); u.sil[3] = 1;
        std::memcpy(u.p, pass.p, sizeof(u.p));
        Draw *draw = nextDraw(); updates->updateDynamicBuffer(draw->uniforms, 0, sizeof(FxUniforms), &u);
        const bool wideIndices = m_rhi->isFeatureSupported(QRhi::ElementIndexUint);
        std::vector<quint16> narrow;
        if (warp) {
            const quint32 vertexBytes = quint32(warp->vertices.size() * sizeof(float));
            if (!wideIndices) {
                quint32 most = 0;
                for (quint32 i : warp->indices) most = std::max(most, i);
                if (most > 0xFFFF) { updates->release(); continue; }
                narrow.assign(warp->indices.begin(), warp->indices.end());
            }
            const quint32 indexBytes = quint32(warp->indices.size() * (wideIndices ? sizeof(quint32) : sizeof(quint16)));
            auto fit = [&](QRhiBuffer *&buffer, QRhiBuffer::UsageFlags usage, quint32 bytes) {
                if (buffer && quint32(buffer->size()) >= bytes) return true;
                if (buffer) buffer->deleteLater();
                buffer = m_rhi->newBuffer(QRhiBuffer::Dynamic, usage, bytes + bytes / 2);
                if (buffer->create()) return true;
                delete buffer; buffer = nullptr;
                return false;
            };
            if (!fit(draw->meshVertices, QRhiBuffer::VertexBuffer, vertexBytes) || !fit(draw->meshIndices, QRhiBuffer::IndexBuffer, indexBytes)) {
                updates->release(); continue;
            }
            updates->updateDynamicBuffer(draw->meshVertices, 0, vertexBytes, warp->vertices.data());
            if (wideIndices)
                updates->updateDynamicBuffer(draw->meshIndices, 0, indexBytes, warp->indices.data());
            else updates->updateDynamicBuffer(draw->meshIndices, 0, indexBytes, narrow.data());
        }
        bind(draw, current->texture, picture, maskTexture, lutTexture, pass.original && previous ? previous->texture : nullptr);
        cb->beginPass(target->target, Qt::transparent, {1.0f, 0}, updates); cb->setGraphicsPipeline(pipeline);
        cb->setViewport(QRhiViewport(0, 0, size.width(), size.height())); cb->setShaderResources(draw->bindings);
        if (warp) {
            const QRhiCommandBuffer::VertexInput vertices(draw->meshVertices, 0);
            cb->setVertexInput(0, 1, &vertices, draw->meshIndices, 0, wideIndices ? QRhiCommandBuffer::IndexUInt32 : QRhiCommandBuffer::IndexUInt16);
            cb->drawIndexed(quint32(warp->indices.size()));
        } else {
            const QRhiCommandBuffer::VertexInput vertices(m_quad, 0);
            cb->setVertexInput(0, 1, &vertices);
            const int bands = fxBands(size, readsPerPixel(pass));
            for (int band = 0; band < bands; ++band) {
                const int top = size.height() * band / bands, bottom = size.height() * (band + 1) / bands;
                cb->setScissor(QRhiScissor(0, top, size.width(), bottom - top)); cb->draw(4);
            }
        }
        cb->endPass(); previous = current; current = target;
    }
    return current;
}
