#include "ui/CanvasSurface.h"

#include "core/Logger.h"
#include "gpu/GpuCanvasRenderer.h"
#include "rendering/SoftwareRenderer.h"
#include "rendering/VisibleTiles.h"

#include <QImage>
#include <QPaintEvent>
#include <QPainter>
#include <QRhiWidget>
#include <QTimer>
#include <rhi/qrhi.h>

#include <chrono>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace std::chrono_literals;

/// Time one frame may spend preparing tiles before it shows what it has.
constexpr auto kFrameBudget = 12ms;

void configureSurfaceWidget(QWidget& widget)
{
    widget.setAttribute(Qt::WA_TransparentForMouseEvents);
    widget.setFocusPolicy(Qt::NoFocus);
}

class GpuSurface final : public QRhiWidget, public CanvasSurface {
public:
    GpuSurface(CanvasScene& scene, QWidget* parent, std::function<void()> failed)
        : QRhiWidget(parent), m_scene(scene), m_failed(std::move(failed))
    {
        // Qt's default API per platform: Metal, Direct3D 11 or OpenGL.
        configureSurfaceWidget(*this);
        connect(this, &QRhiWidget::renderFailed, this, [this] { reportFailure(); });
    }
    ~GpuSurface() override { m_renderer.releaseResources(); }

    QWidget* widget() override { return this; }
    void refresh() override { update(); }
    void refreshRegion(const Rect&) override { update(); } // tiles upload only what changed
    QString backendName() const override { return m_backend; }

protected:
    void initialize(QRhiCommandBuffer*) override
    {
        if (m_reported)
            return;
        // Called again when the size, the QRhi or the texture changed; only the
        // latter two matter to the renderer.
        if (m_rhi == rhi() && m_renderer.isInitialized())
            return;
        m_rhi = rhi();
        if (!m_renderer.initialize(m_rhi, renderTarget())) {
            reportFailure();
            return;
        }
        m_backend = QString::fromLatin1(m_rhi->backendName());
        log::info("gpu", "drawing with " + m_backend.toStdString() + " on "
                      + m_rhi->driverInfo().deviceName.toStdString());
    }

    void render(QRhiCommandBuffer* commands) override
    {
        if (m_reported || !m_renderer.isInitialized())
            return;
        const auto result = m_renderer.render(commands, renderTarget(), m_scene.pyramid, m_scene.view, m_scene.layout,
                                              m_scene.style, TilePyramid::Clock::now() + kFrameBudget);
        if (result == GpuCanvasRenderer::FrameResult::Failed)
            reportFailure();
        else if (result == GpuCanvasRenderer::FrameResult::Incomplete)
            QTimer::singleShot(0, this, [this] { update(); });
    }

    void releaseResources() override
    {
        m_renderer.releaseResources();
        m_rhi = nullptr;
    }

private:
    void reportFailure()
    {
        if (std::exchange(m_reported, true))
            return;
        // Deferred: the callback destroys this widget.
        QTimer::singleShot(0, this, [failed = m_failed] { failed(); });
    }

    CanvasScene& m_scene;
    std::function<void()> m_failed;
    GpuCanvasRenderer m_renderer;
    QRhi* m_rhi = nullptr;
    QString m_backend = QStringLiteral("GPU");
    bool m_reported = false;
};

class CpuSurface final : public QWidget, public CanvasSurface {
public:
    CpuSurface(CanvasScene& scene, QWidget* parent) : QWidget(parent), m_scene(scene)
    {
        configureSurfaceWidget(*this);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    QWidget* widget() override { return this; }
    void refresh() override { refreshRegion(Rect::fromSize(m_scene.view.viewport())); }
    void refreshRegion(const Rect& region) override
    {
        if (region.isEmpty())
            return;
        m_stale = m_stale.united(region);
        const double scale = devicePixelRatioF();
        update(QRectF(region.x / scale, region.y / scale, region.width / scale, region.height / scale).toAlignedRect());
    }
    QString backendName() const override { return QStringLiteral("CPU"); }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        const Size viewport = m_scene.view.viewport();
        const QSize size(viewport.width, viewport.height);
        if (size.isEmpty())
            return;
        if (m_frame.size() != size) {
            m_frame = QImage(size, QImage::Format_RGBX8888);
            m_stale = Rect::fromSize(viewport);
        }
        m_frame.setDevicePixelRatio(devicePixelRatioF());
        if (!m_stale.isEmpty()) {
            const bool complete = m_scene.pyramid.prepare(distinctTiles(visibleInstances(m_scene.view, m_scene.layout)),
                                                          TilePyramid::Clock::now() + kFrameBudget);
            renderViewport(m_scene.pyramid, m_scene.view, m_scene.layout, m_scene.style, m_stale,
                           reinterpret_cast<Rgba8*>(m_frame.bits()),
                           m_frame.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
            m_stale = {};
            if (!complete)
                QTimer::singleShot(0, this, [this] { refresh(); });
        }
        QPainter painter(this);
        painter.setClipRegion(event->region());
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        // At fractional scaling the widget can cover part of one more device
        // row or column than the frame has.
        const Rgba8 workspace = m_scene.style.workspace;
        painter.fillRect(event->rect(), QColor(workspace.r, workspace.g, workspace.b));
        painter.drawImage(QPointF(0, 0), m_frame);
    }

private:
    CanvasScene& m_scene;
    QImage m_frame; ///< the viewport in device pixels
    Rect m_stale;
};

} // namespace

std::unique_ptr<CanvasSurface> createGpuSurface(CanvasScene& scene, QWidget* parent, std::function<void()> failed)
{
    return std::make_unique<GpuSurface>(scene, parent, std::move(failed));
}

std::unique_ptr<CanvasSurface> createCpuSurface(CanvasScene& scene, QWidget* parent)
{
    return std::make_unique<CpuSurface>(scene, parent);
}

} // namespace loom::ui
