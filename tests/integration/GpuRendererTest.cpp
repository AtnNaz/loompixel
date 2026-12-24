#include "TestImages.h"
#include "document/Document.h"
#include "gpu/GpuCanvasRenderer.h"
#include "rendering/SoftwareRenderer.h"

#include <QImage>
#include <QOffscreenSurface>
#include <rhi/qrhi.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <memory>

using namespace loom;

namespace {

constexpr auto kNoDeadline = TilePyramid::Clock::time_point::max();
constexpr int kWidth = 640;
constexpr int kHeight = 480;

/// The platform's own API first. On Windows, WARP (Microsoft's software
/// Direct3D device) stands in on machines without a GPU, such as CI runners.
std::unique_ptr<QRhi> createRhi()
{
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams metal;
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::Metal, &metal));
#elif defined(Q_OS_WIN)
    QRhiD3D11InitParams d3d;
    if (auto rhi = std::unique_ptr<QRhi>(QRhi::create(QRhi::D3D11, &d3d)))
        return rhi;
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::D3D11, &d3d, QRhi::PreferSoftwareRenderer));
#else
    static const std::unique_ptr<QOffscreenSurface> surface(QRhiGles2InitParams::newFallbackSurface());
    QRhiGles2InitParams gl;
    gl.fallbackSurface = surface.get();
    return std::unique_ptr<QRhi>(QRhi::create(QRhi::OpenGLES2, &gl));
#endif
}

class GpuRenderer : public ::testing::Test {
protected:
    void SetUp() override
    {
        m_rhi = createRhi();
        if (!m_rhi) {
            // CI sets this where a device must exist, so a skip cannot hide a
            // broken GPU path.
            if (std::getenv("LOOM_REQUIRE_GPU"))
                FAIL() << "no GPU device";
            GTEST_SKIP() << "no GPU device";
        }
        RecordProperty("backend", m_rhi->backendName());
        std::printf("[   INFO   ] %s on %s\n", m_rhi->backendName(), m_rhi->driverInfo().deviceName.constData());
        m_texture.reset(m_rhi->newTexture(QRhiTexture::RGBA8, QSize(kWidth, kHeight), 1,
                                          QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        ASSERT_TRUE(m_texture->create());
        m_target.reset(m_rhi->newTextureRenderTarget({{m_texture.get()}}));
        m_pass.reset(m_target->newCompatibleRenderPassDescriptor());
        m_target->setRenderPassDescriptor(m_pass.get());
        ASSERT_TRUE(m_target->create());
        ASSERT_TRUE(m_renderer.initialize(m_rhi.get(), m_target.get()));
    }
    void TearDown() override { m_renderer.releaseResources(); }

    std::vector<Rgba8> render(TilePyramid& pyramid, const ViewTransform& view, const ViewStyle& style)
    {
        const RapportLayout layout(pyramid.source()->rapport, pyramid.source()->size);
        QRhiCommandBuffer* commands = nullptr;
        EXPECT_EQ(m_rhi->beginOffscreenFrame(&commands), QRhi::FrameOpSuccess);
        EXPECT_EQ(m_renderer.render(commands, m_target.get(), pyramid, view, layout, style, kNoDeadline),
                  GpuCanvasRenderer::FrameResult::Complete);
        QRhiReadbackResult readback;
        QRhiResourceUpdateBatch* updates = m_rhi->nextResourceUpdateBatch();
        updates->readBackTexture({m_texture.get()}, &readback);
        commands->resourceUpdate(updates);
        EXPECT_EQ(m_rhi->endOffscreenFrame(), QRhi::FrameOpSuccess);
        std::vector<Rgba8> pixels(kWidth * kHeight);
        EXPECT_EQ(readback.data.size(), static_cast<qsizetype>(pixels.size() * sizeof(Rgba8)));
        const auto* source = reinterpret_cast<const Rgba8*>(readback.data.constData());
        for (int y = 0; y < kHeight; ++y) {
            const int row = m_rhi->isYUpInFramebuffer() ? kHeight - 1 - y : y;
            std::copy_n(source + row * kWidth, kWidth, pixels.data() + y * kWidth);
        }
        return pixels;
    }

    std::unique_ptr<QRhi> m_rhi;
    std::unique_ptr<QRhiTexture> m_texture;
    std::unique_ptr<QRhiTextureRenderTarget> m_target;
    std::unique_ptr<QRhiRenderPassDescriptor> m_pass;
    GpuCanvasRenderer m_renderer;
};

/// Rounding differs by a unit or two between GPU blending and the CPU. A line
/// may land one pixel aside at fractional zoom, so a few outliers are allowed.
void expectSimilar(const std::vector<Rgba8>& gpu, const std::vector<Rgba8>& cpu, int tolerance, double outliers,
                   const std::string& label)
{
    int different = 0;
    std::string first;
    for (std::size_t i = 0; i < cpu.size(); ++i) {
        const Rgba8 a = gpu[i];
        const Rgba8 b = cpu[i];
        if (std::abs(a.r - b.r) > tolerance || std::abs(a.g - b.g) > tolerance || std::abs(a.b - b.b) > tolerance) {
            if (different++ == 0)
                first = toHex(a) + " instead of " + toHex(b) + " at " + std::to_string(i % kWidth) + ","
                    + std::to_string(i / kWidth);
        }
    }
    EXPECT_LE(different, outliers * static_cast<double>(cpu.size())) << label << ": " << first;
}

TEST_F(GpuRenderer, MatchesTheSoftwareRenderer)
{
    const DocumentState state = test::noisyDesign({1500, 1100});
    // Not 1.5: there every third screen pixel is centred exactly between two
    // design pixels, and either neighbour is a correct choice.
    for (const double zoom : {1.0 / 16, 0.13, 0.5, 0.77, 1.0, 1.4, 2.0, 8.0, 37.0}) {
        ViewTransform view;
        view.setViewport({kWidth, kHeight});
        view.setCanvas(state.size);
        view.setZoom(zoom, {0, 0});
        view.setOrigin({zoom < 0.4 ? 60.0 : -130.0, zoom < 0.4 ? 45.0 : -75.0});
        ViewStyle style;
        style.pixelGrid.visible = true;
        style.majorGrid.visible = true;
        TilePyramid pyramid;
        pyramid.setSource(&state);

        const std::vector<Rgba8> gpu = render(pyramid, view, style);
        std::vector<Rgba8> cpu(gpu.size());
        renderViewport(pyramid, view, RapportLayout::single(state.size), style, {0, 0, kWidth, kHeight}, cpu.data(), kWidth);
        expectSimilar(gpu, cpu, 3, zoom == std::floor(zoom) ? 0.0 : 0.02, "zoom " + std::to_string(zoom));
    }
}

TEST_F(GpuRenderer, RepeatsMatchTheSoftwareRenderer)
{
    DocumentState state = test::noisyDesign({301, 223});
    state.rapport.preview = true;
    state.rapport.repeatsX = 5;
    state.rapport.repeatsY = 4;
    for (const RapportShift shift : {RapportShift::None, RapportShift::HalfDrop, RapportShift::Brick, RapportShift::Columns}) {
        for (const bool mirror : {false, true}) {
            state.rapport.shiftMode = shift;
            state.rapport.shift = 47;
            state.rapport.mirrorX = mirror;
            state.rapport.mirrorY = mirror;
            for (const double zoom : {0.4, 1.0, 3.0}) {
                const RapportLayout layout(state.rapport, state.size);
                ViewTransform view;
                view.setViewport({kWidth, kHeight});
                view.setCanvas(state.size);
                view.setWorld(layout.extent());
                view.setZoom(zoom, {0, 0});
                view.setOrigin({zoom < 1.0 ? 250.0 : 100.0, 90.0});
                TilePyramid pyramid;
                pyramid.setSource(&state);
                const std::vector<Rgba8> gpu = render(pyramid, view, {});
                std::vector<Rgba8> cpu(gpu.size());
                renderViewport(pyramid, view, layout, {}, {0, 0, kWidth, kHeight}, cpu.data(), kWidth);
                expectSimilar(gpu, cpu, 3, zoom < 1.0 ? 0.02 : 0.0,
                              "shift " + std::to_string(int(shift)) + " mirror " + std::to_string(mirror) + " zoom "
                                  + std::to_string(zoom));
            }
        }
    }
}

TEST_F(GpuRenderer, ActualPixelsAreExact)
{
    DocumentState state = test::noisyDesign({kWidth, kHeight});
    state.layers.pop_back();
    for (int y = 0; y < kHeight; ++y) // no transparent pixels
        state.layers[0].pixels.fillSpan(y, kWidth / 3, kWidth / 2, {static_cast<std::uint8_t>(y), 77, 200, 255});
    ViewTransform view;
    view.setViewport({kWidth, kHeight});
    view.setCanvas(state.size);
    view.setOrigin({0, 0});
    TilePyramid pyramid;
    pyramid.setSource(&state);
    std::vector<Rgba8> expected(kWidth * kHeight);
    state.layers[0].pixels.readRect({0, 0, kWidth, kHeight}, expected.data(), kWidth);
    EXPECT_TRUE(render(pyramid, view, {}) == expected);
}

TEST_F(GpuRenderer, ReducedCanvasEdgesStayOpaque)
{
    // 384 ends in the middle of a render tile, 901 at an odd pixel.
    for (const Size size : {Size{384, 384}, Size{901, 901}}) {
        const DocumentState state = DocumentState::create(size, kBlack);
        for (const double zoom : {0.77, 0.67, 0.4, 0.3, 0.2}) {
            ViewTransform view;
            view.setViewport({kWidth, kHeight});
            view.setCanvas(state.size);
            view.setZoom(zoom, {0, 0});
            view.setOrigin({kWidth - 20 - std::floor(size.width * zoom), kHeight - 20 - std::floor(size.height * zoom)});
            TilePyramid pyramid;
            pyramid.setSource(&state);
            const std::vector<Rgba8> gpu = render(pyramid, view, {});
            for (const Rgba8 pixel : gpu)
                ASSERT_TRUE(pixel == kBlack || pixel == ViewStyle{}.workspace) << toHex(pixel) << " at zoom " << zoom;
        }
    }
}

TEST_F(GpuRenderer, UploadsEditsIncrementally)
{
    Document document(DocumentState::create({900, 900}, kWhite));
    ViewTransform view;
    view.setViewport({kWidth, kHeight});
    view.setCanvas(document.size());
    view.setOrigin({0, 0});
    TilePyramid pyramid;
    pyramid.setSource(&document.state());
    (void)render(pyramid, view, {});

    const auto edit = document.beginPixelEdit(1, "edit");
    for (int y = 250; y < 262; ++y)
        edit->fillSpan(y, 200, 600, {250, 10, 20, 255});
    edit->commit();
    pyramid.invalidate({200, 250, 400, 12});
    std::vector<Rgba8> expected(kWidth * kHeight);
    document.activeLayer()->pixels.readRect({0, 0, kWidth, kHeight}, expected.data(), kWidth);
    EXPECT_TRUE(render(pyramid, view, {}) == expected);

    document.undo();
    pyramid.invalidate({200, 250, 400, 12});
    EXPECT_TRUE(render(pyramid, view, {}) == std::vector<Rgba8>(expected.size(), kWhite));
}

} // namespace
