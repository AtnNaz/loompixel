#pragma once

#include "rapport/Rapport.h"
#include "rendering/TilePyramid.h"
#include "rendering/ViewStyle.h"
#include "rendering/ViewTransform.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

class QRhi;
class QRhiBuffer;
class QRhiCommandBuffer;
class QRhiGraphicsPipeline;
class QRhiRenderTarget;
class QRhiResourceUpdateBatch;
class QRhiSampler;
class QRhiShaderResourceBindings;
class QRhiTexture;

namespace loom {

/// Draws the viewport through QRhi (Metal, Direct3D, Vulkan or OpenGL). It
/// draws the same tiles as renderViewport() and keeps them as textures,
/// uploading only regions that changed. Works on any render target, so tests
/// can run it offscreen.
class GpuCanvasRenderer {
public:
    GpuCanvasRenderer();
    ~GpuCanvasRenderer();
    GpuCanvasRenderer(const GpuCanvasRenderer&) = delete;
    GpuCanvasRenderer& operator=(const GpuCanvasRenderer&) = delete;

    /// Creates the resources for drawing into targets compatible with `target`.
    /// Returns false when the GPU cannot provide them; use the CPU then.
    [[nodiscard]] bool initialize(QRhi* rhi, QRhiRenderTarget* target);
    /// Must be called while the QRhi is still alive.
    void releaseResources();
    [[nodiscard]] bool isInitialized() const { return m_rhi != nullptr; }

    enum class FrameResult {
        Complete,
        Incomplete, ///< the deadline passed; draw again to show the rest
        Failed,
    };
    /// Records one full frame, including its render pass.
    [[nodiscard]] FrameResult render(QRhiCommandBuffer* commands, QRhiRenderTarget* target, TilePyramid& pyramid,
                                     const ViewTransform& view, const RapportLayout& layout, const ViewStyle& style,
                                     TilePyramid::Clock::time_point deadline);

private:
    struct TileTexture;

    bool createPipelines(QRhiRenderTarget* target);
    TileTexture* uploadTile(const RenderTileKey& key, TilePyramid& pyramid, bool filter,
                            QRhiResourceUpdateBatch* updates);
    void evictTextures();

    QRhi* m_rhi = nullptr;
    std::unique_ptr<QRhiBuffer> m_vertices;
    std::unique_ptr<QRhiBuffer> m_frameUniforms; ///< checkerboard and tiles
    std::unique_ptr<QRhiBuffer> m_gridUniforms;
    std::unique_ptr<QRhiSampler> m_nearest;
    std::unique_ptr<QRhiSampler> m_linear;
    std::unique_ptr<QRhiTexture> m_layoutTexture; ///< only defines the binding layout
    std::unique_ptr<QRhiShaderResourceBindings> m_checkerBindings;
    std::unique_ptr<QRhiShaderResourceBindings> m_tileLayout;
    std::unique_ptr<QRhiShaderResourceBindings> m_gridBindings;
    std::unique_ptr<QRhiGraphicsPipeline> m_checkerPipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_tilePipeline;
    std::unique_ptr<QRhiGraphicsPipeline> m_gridPipeline;
    std::unordered_map<RenderTileKey, std::unique_ptr<TileTexture>, RenderTileKeyHash> m_textures;
    std::uint64_t m_frame = 0;
};

} // namespace loom
