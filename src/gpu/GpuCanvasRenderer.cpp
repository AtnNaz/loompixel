#include "gpu/GpuCanvasRenderer.h"

#include "core/Logger.h"

#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QMatrix4x4>
#include <rhi/qrhi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace loom {

struct GpuCanvasRenderer::TileTexture {
    std::unique_ptr<QRhiTexture> texture;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    bool filter = false;
    std::uint64_t lastUsed = 0;
};

namespace {

constexpr std::size_t kTextureCapacity = 768;

struct Vertex {
    float x, y;       // device pixels
    float u, v;       // texture coordinates
    float uMax, vMax; // centre of the last valid texel
};

/// Matches the std140 block "Frame" in the shaders.
struct FrameUniforms {
    float deviceToClip[16];
    float colorA[4];
    float colorB[4];
    float periods[4];
    float phases[4];
};
static_assert(sizeof(FrameUniforms) == 128);

QShader loadShader(const char* name)
{
    QFile file(QStringLiteral(":/loompixel/shaders/") + QLatin1String(name));
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

void storeColor(float (&out)[4], Rgba8 color)
{
    out[0] = static_cast<float>(color.r) / 255.0F;
    out[1] = static_cast<float>(color.g) / 255.0F;
    out[2] = static_cast<float>(color.b) / 255.0F;
    out[3] = static_cast<float>(color.a) / 255.0F;
}

/// Offset to add to a device coordinate so that multiples of `period` fall on
/// lines counted from `origin`. Reducing it here, in double precision, keeps
/// shader coordinates small at extreme zoom.
float phase(int origin, double period)
{
    const double p = std::fmod(-static_cast<double>(origin), period);
    return static_cast<float>(p < 0.0 ? p + period : p);
}

/// Two triangles for a rectangle in device space, clipped to the viewport.
/// Texture coordinates run from 0 to (u1, v1) over the unclipped rectangle.
bool appendQuad(std::vector<Vertex>& out, double x0, double y0, double x1, double y1, double u1, double v1,
                Size validTexels, Size viewport)
{
    const double cx0 = std::max(x0, 0.0);
    const double cy0 = std::max(y0, 0.0);
    const double cx1 = std::min(x1, static_cast<double>(viewport.width));
    const double cy1 = std::min(y1, static_cast<double>(viewport.height));
    if (cx0 >= cx1 || cy0 >= cy1)
        return false;
    const auto uMax = static_cast<float>((validTexels.width - 0.5) / kRenderTileSize);
    const auto vMax = static_cast<float>((validTexels.height - 0.5) / kRenderTileSize);
    const auto vertex = [&](double x, double y) {
        return Vertex{static_cast<float>(x),
                      static_cast<float>(y),
                      static_cast<float>((x - x0) / (x1 - x0) * u1),
                      static_cast<float>((y - y0) / (y1 - y0) * v1),
                      uMax,
                      vMax};
    };
    const Vertex topLeft = vertex(cx0, cy0);
    const Vertex topRight = vertex(cx1, cy0);
    const Vertex bottomLeft = vertex(cx0, cy1);
    const Vertex bottomRight = vertex(cx1, cy1);
    out.insert(out.end(), {topLeft, bottomLeft, topRight, topRight, bottomLeft, bottomRight});
    return true;
}

} // namespace

GpuCanvasRenderer::GpuCanvasRenderer() = default;
GpuCanvasRenderer::~GpuCanvasRenderer() = default;

bool GpuCanvasRenderer::initialize(QRhi* rhi, QRhiRenderTarget* target)
{
    releaseResources();
    if (!rhi || rhi->resourceLimit(QRhi::TextureSizeMax) < kRenderTileSize)
        return false;
    m_rhi = rhi;
    if (!createPipelines(target)) {
        log::warning("gpu", "could not create the canvas pipelines");
        releaseResources();
        return false;
    }
    return true;
}

void GpuCanvasRenderer::releaseResources()
{
    m_textures.clear();
    m_checkerPipeline.reset();
    m_tilePipeline.reset();
    m_gridPipeline.reset();
    m_checkerBindings.reset();
    m_tileLayout.reset();
    m_gridBindings.reset();
    m_layoutTexture.reset();
    m_nearest.reset();
    m_linear.reset();
    m_frameUniforms.reset();
    m_gridUniforms.reset();
    m_vertices.reset();
    m_rhi = nullptr;
}

bool GpuCanvasRenderer::createPipelines(QRhiRenderTarget* target)
{
    constexpr auto kBothStages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;

    m_vertices.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, 64 * 6 * sizeof(Vertex)));
    m_frameUniforms.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(FrameUniforms)));
    m_gridUniforms.reset(m_rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(FrameUniforms)));
    const auto newSampler = [&](QRhiSampler::Filter filter) {
        return m_rhi->newSampler(filter, filter, QRhiSampler::None, QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge);
    };
    m_nearest.reset(newSampler(QRhiSampler::Nearest));
    m_linear.reset(newSampler(QRhiSampler::Linear));
    m_layoutTexture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, QSize(1, 1)));
    if (!m_vertices->create() || !m_frameUniforms->create() || !m_gridUniforms->create() || !m_nearest->create()
        || !m_linear->create() || !m_layoutTexture->create())
        return false;

    m_checkerBindings.reset(m_rhi->newShaderResourceBindings());
    m_checkerBindings->setBindings(
        {QRhiShaderResourceBinding::uniformBuffer(0, kBothStages, m_frameUniforms.get())});
    m_gridBindings.reset(m_rhi->newShaderResourceBindings());
    m_gridBindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, kBothStages, m_gridUniforms.get())});
    m_tileLayout.reset(m_rhi->newShaderResourceBindings());
    m_tileLayout->setBindings(
        {QRhiShaderResourceBinding::uniformBuffer(0, kBothStages, m_frameUniforms.get()),
         QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, m_layoutTexture.get(),
                                                   m_nearest.get())});
    if (!m_checkerBindings->create() || !m_gridBindings->create() || !m_tileLayout->create())
        return false;

    const QShader vertexShader = loadShader("canvas.vert.qsb");
    const auto newPipeline = [&](const char* fragment, QRhiShaderResourceBindings* bindings,
                                 bool blend) -> std::unique_ptr<QRhiGraphicsPipeline> {
        const QShader fragmentShader = loadShader(fragment);
        if (!vertexShader.isValid() || !fragmentShader.isValid())
            return nullptr;
        std::unique_ptr<QRhiGraphicsPipeline> pipeline(m_rhi->newGraphicsPipeline());
        pipeline->setShaderStages(
            {{QRhiShaderStage::Vertex, vertexShader}, {QRhiShaderStage::Fragment, fragmentShader}});
        QRhiVertexInputLayout layout;
        layout.setBindings({{sizeof(Vertex)}});
        layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0},
                              {0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float)},
                              {0, 2, QRhiVertexInputAttribute::Float2, 4 * sizeof(float)}});
        pipeline->setVertexInputLayout(layout);
        QRhiGraphicsPipeline::TargetBlend targetBlend; // defaults are premultiplied source-over
        targetBlend.enable = blend;
        pipeline->setTargetBlends({targetBlend});
        pipeline->setSampleCount(target->sampleCount());
        pipeline->setShaderResourceBindings(bindings);
        pipeline->setRenderPassDescriptor(target->renderPassDescriptor());
        return pipeline->create() ? std::move(pipeline) : nullptr;
    };
    m_checkerPipeline = newPipeline("checker.frag.qsb", m_checkerBindings.get(), false);
    m_tilePipeline = newPipeline("tile.frag.qsb", m_tileLayout.get(), true);
    m_gridPipeline = newPipeline("grid.frag.qsb", m_gridBindings.get(), true);
    return m_checkerPipeline && m_tilePipeline && m_gridPipeline;
}

GpuCanvasRenderer::TileTexture* GpuCanvasRenderer::uploadTile(const RenderTileKey& key, TilePyramid& pyramid,
                                                              bool filter, QRhiResourceUpdateBatch* updates)
{
    const RenderTileBuffer* pixels = pyramid.find(key);
    if (!pixels)
        return nullptr;

    std::unique_ptr<TileTexture>& slot = m_textures[key];
    Rect changed = pyramid.takeUpdatedRegion(key);
    if (!slot) {
        auto tile = std::make_unique<TileTexture>();
        tile->texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, QSize(kRenderTileSize, kRenderTileSize)));
        if (!tile->texture->create()) {
            m_textures.erase(key);
            return nullptr;
        }
        slot = std::move(tile);
        changed = {0, 0, kRenderTileSize, kRenderTileSize};
    }
    if (!slot->bindings || slot->filter != filter) {
        slot->bindings.reset(m_rhi->newShaderResourceBindings());
        slot->bindings->setBindings(
            {QRhiShaderResourceBinding::uniformBuffer(
                 0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                 m_frameUniforms.get()),
             QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                       slot->texture.get(), filter ? m_linear.get() : m_nearest.get())});
        slot->filter = filter;
        if (!slot->bindings->create()) {
            m_textures.erase(key);
            return nullptr;
        }
    }
    if (!changed.isEmpty()) {
        const auto rowBytes = static_cast<qsizetype>(changed.width) * static_cast<qsizetype>(sizeof(Rgba8));
        QByteArray data(rowBytes * changed.height, Qt::Uninitialized);
        for (int y = 0; y < changed.height; ++y) {
            std::memcpy(data.data() + y * rowBytes,
                        pixels->data() + (changed.y + y) * kRenderTileSize + changed.x,
                        static_cast<std::size_t>(rowBytes));
        }
        QRhiTextureSubresourceUploadDescription upload(data);
        upload.setDestinationTopLeft(QPoint(changed.x, changed.y));
        upload.setSourceSize(QSize(changed.width, changed.height));
        updates->uploadTexture(slot->texture.get(), QRhiTextureUploadDescription({0, 0, upload}));
    }
    slot->lastUsed = m_frame;
    return slot.get();
}

GpuCanvasRenderer::FrameResult GpuCanvasRenderer::render(QRhiCommandBuffer* commands, QRhiRenderTarget* target,
                                                         TilePyramid& pyramid, const ViewTransform& view,
                                                         const ViewStyle& style,
                                                         TilePyramid::Clock::time_point deadline)
{
    if (!m_rhi)
        return FrameResult::Failed;
    ++m_frame;

    const std::vector<RenderTileKey> keys = view.visibleTiles();
    const bool complete = pyramid.prepare(keys, deadline);

    const QSize pixelSize = target->pixelSize();
    const Point origin = view.origin();
    const double zoom = view.zoom();
    const Size canvas = view.canvas();
    const bool filter = zoom < 1.0;
    const bool pixelGrid = style.pixelGrid.isDrawnAt(zoom);
    const bool majorGrid = style.majorGrid.isDrawnAt(zoom);

    QRhiResourceUpdateBatch* updates = m_rhi->nextResourceUpdateBatch();

    // Quad 0 covers the canvas (checkerboard and grid); tile quads follow it.
    std::vector<Vertex> vertices;
    vertices.reserve((keys.size() + 1) * 6);
    const bool canvasVisible
        = appendQuad(vertices, origin.x, origin.y, origin.x + canvas.width * zoom, origin.y + canvas.height * zoom, 1.0,
                     1.0, {kRenderTileSize, kRenderTileSize}, view.viewport());
    std::vector<TileTexture*> tiles;
    tiles.reserve(keys.size());
    for (const RenderTileKey& key : keys) {
        TileTexture* tile = canvasVisible ? uploadTile(key, pyramid, filter, updates) : nullptr;
        if (!tile)
            continue;
        const int span = kRenderTileSize << key.level;
        const int left = key.x * span;
        const int top = key.y * span;
        const int right = std::min(canvas.width, left + span);
        const int bottom = std::min(canvas.height, top + span);
        const Size levelSize = pyramid.levelSize(key.level);
        const Size validTexels{std::min(kRenderTileSize, levelSize.width - key.x * kRenderTileSize),
                               std::min(kRenderTileSize, levelSize.height - key.y * kRenderTileSize)};
        if (appendQuad(vertices, origin.x + left * zoom, origin.y + top * zoom, origin.x + right * zoom,
                       origin.y + bottom * zoom, static_cast<double>(right - left) / span,
                       static_cast<double>(bottom - top) / span, validTexels, view.viewport()))
            tiles.push_back(tile);
    }

    const auto vertexBytes = static_cast<quint32>(vertices.size() * sizeof(Vertex));
    if (m_vertices->size() < vertexBytes) {
        m_vertices->setSize(vertexBytes * 2);
        if (!m_vertices->create()) {
            updates->release();
            return FrameResult::Failed;
        }
    }
    if (vertexBytes > 0)
        updates->updateDynamicBuffer(m_vertices.get(), 0, vertexBytes, vertices.data());

    QMatrix4x4 deviceToClip = m_rhi->clipSpaceCorrMatrix();
    deviceToClip.ortho(0.0F, static_cast<float>(pixelSize.width()), static_cast<float>(pixelSize.height()), 0.0F, -1.0F,
                       1.0F);

    FrameUniforms uniforms{};
    std::memcpy(uniforms.deviceToClip, deviceToClip.constData(), sizeof uniforms.deviceToClip);
    storeColor(uniforms.colorA, style.checkerLight);
    storeColor(uniforms.colorB, style.checkerDark);
    const double pair = 2.0 * style.checkerCell;
    uniforms.periods[0] = uniforms.periods[1] = static_cast<float>(pair);
    uniforms.phases[0] = phase(origin.x, pair);
    uniforms.phases[1] = phase(origin.y, pair);
    updates->updateDynamicBuffer(m_frameUniforms.get(), 0, sizeof uniforms, &uniforms);

    if (pixelGrid || majorGrid) {
        storeColor(uniforms.colorA, premultiplied(style.pixelGrid.color));
        storeColor(uniforms.colorB, premultiplied(style.majorGrid.color));
        const auto setGrid = [&](int first, const GridStyle& grid, bool enabled) {
            const double periodX = enabled ? grid.spacingX * zoom : 0.0;
            const double periodY = enabled ? grid.spacingY * zoom : 0.0;
            uniforms.periods[first] = static_cast<float>(periodX);
            uniforms.periods[first + 1] = static_cast<float>(periodY);
            uniforms.phases[first] = enabled ? phase(origin.x, periodX) : 0.0F;
            uniforms.phases[first + 1] = enabled ? phase(origin.y, periodY) : 0.0F;
        };
        setGrid(0, style.pixelGrid, pixelGrid);
        setGrid(2, style.majorGrid, majorGrid);
        updates->updateDynamicBuffer(m_gridUniforms.get(), 0, sizeof uniforms, &uniforms);
    }

    commands->beginPass(target, QColor(style.workspace.r, style.workspace.g, style.workspace.b), {1.0F, 0}, updates);
    if (canvasVisible) {
        const QRhiViewport viewport(0, 0, static_cast<float>(pixelSize.width()), static_cast<float>(pixelSize.height()));
        const QRhiCommandBuffer::VertexInput input(m_vertices.get(), 0);

        commands->setGraphicsPipeline(m_checkerPipeline.get());
        commands->setViewport(viewport);
        commands->setShaderResources(m_checkerBindings.get());
        commands->setVertexInput(0, 1, &input);
        commands->draw(6);

        if (!tiles.empty()) {
            commands->setGraphicsPipeline(m_tilePipeline.get());
            commands->setViewport(viewport);
            // Resources before vertex input: on Metal the vertex buffer slot
            // depends on the bindings that are current at that moment.
            commands->setShaderResources(tiles.front()->bindings.get());
            commands->setVertexInput(0, 1, &input);
            quint32 firstVertex = 6;
            for (const TileTexture* tile : tiles) {
                commands->setShaderResources(tile->bindings.get());
                commands->draw(6, 1, firstVertex);
                firstVertex += 6;
            }
        }
        if (pixelGrid || majorGrid) {
            commands->setGraphicsPipeline(m_gridPipeline.get());
            commands->setViewport(viewport);
            commands->setShaderResources(m_gridBindings.get());
            commands->setVertexInput(0, 1, &input);
            commands->draw(6);
        }
    }
    commands->endPass();

    evictTextures();
    return complete ? FrameResult::Complete : FrameResult::Incomplete;
}

void GpuCanvasRenderer::evictTextures()
{
    if (m_textures.size() <= kTextureCapacity)
        return;
    std::vector<std::pair<std::uint64_t, RenderTileKey>> candidates;
    for (const auto& [key, tile] : m_textures) {
        if (tile->lastUsed != m_frame)
            candidates.emplace_back(tile->lastUsed, key);
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [frame, key] : candidates) {
        if (m_textures.size() <= kTextureCapacity - kTextureCapacity / 8)
            break;
        m_textures.erase(key); // QRhi defers the native release until the GPU is done
    }
}

} // namespace loom
