#include "transforms/TransformTools.h"

#include "core/Parallel.h"
#include "transforms/Placement.h"
#include "transforms/TransformBox.h"
#include "transforms/TransformOperations.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

/// Takes pixels out of the active layer and shows and applies placements of
/// them. Every picture is computed from the original pixels, so repeated
/// dragging loses nothing.
class PixelMover {
public:
    explicit PixelMover(const ToolContext& context)
        : m_document(context.document), m_zoom(context.devicePixelsPerPixel), m_visible(Rect::fromSize(context.document.size()))
    {
    }

    /// Reports why nothing can be moved, and returns false.
    bool lift(const ToolContext& context, bool copy = false)
    {
        m_lifted.reset();
        m_state = m_document.stateId();
        const DocumentState& state = m_document.state();
        const Layer* layer = m_document.activeLayer();
        m_layer = state.activeLayer;
        std::optional<ToolRefusal> refusal;
        if (!layer)
            refusal = ToolRefusal::NoLayer;
        else if (!state.isVisible(*layer))
            refusal = ToolRefusal::LayerHidden;
        else if (state.isLocked(*layer))
            refusal = ToolRefusal::LayerLocked;
        else if (m_lifted = liftPixels(state, copy); !m_lifted)
            refusal = ToolRefusal::NothingSelected;
        if (refusal && context.refused)
            context.refused(*refusal);
        return !refusal;
    }
    [[nodiscard]] bool hasPixels() const { return m_lifted.has_value(); }
    [[nodiscard]] Rect box() const { return m_lifted->box; }
    [[nodiscard]] double zoom() const { return m_zoom; }
    /// The document was changed by something else, such as undo.
    [[nodiscard]] bool isOutdated() const { return m_document.stateId() != m_state; }
    [[nodiscard]] bool isOnActiveLayer() const { return m_layer == m_document.state().activeLayer; }

    /// Only what is visible is computed, and no finer than the screen shows it.
    /// During a drag the preview may be coarser still, or stay behind the
    /// outline of the box, so that it keeps up with the pointer.
    void show(const Placement& placement, Sampling sampling, bool dragging)
    {
        if (placement.isIdentity()) {
            clear();
            return;
        }
        PlaceOptions options;
        options.sampling = dragging ? Sampling::Nearest : sampling;
        while (options.step < 64 && options.step * 2 * m_zoom <= 1.0)
            options.step *= 2;
        const Rect area = placedBounds(*m_lifted, placement).intersected(m_visible);
        const std::int64_t threads = static_cast<std::int64_t>(parallelThreadCount());
        while (dragging && options.step < 64 && area.size().area() / (std::int64_t{options.step} * options.step) > threads * kSamplesPerThread)
            options.step *= 2;
        if (area.size().area() > (dragging ? kDragPixels : kRestPixels))
            return;
        options.area = m_visible;
        Shown next{placement, options.sampling, options.step, m_visible};
        if (m_document.hasPreview() && m_shown == next)
            return;
        m_document.setPreview(withViewState(place(*m_lifted, placement, options)), true);
        m_shown = std::move(next);
    }
    void clear()
    {
        if (m_shown) {
            m_shown.reset();
            m_document.clearPreview();
        }
    }
    /// Returns true when the picture has to be computed again for a new view.
    bool setView(double zoom, const Rect& visible)
    {
        const bool finer = zoom > m_zoom && m_zoom < 1.0;
        const bool moved = !(m_shown && m_shown->area.contains(visible));
        m_zoom = zoom;
        m_visible = Rect::fromEdges(floorDiv(visible.left(), kTileSize) * kTileSize, floorDiv(visible.top(), kTileSize) * kTileSize,
                                    (floorDiv(visible.right() - 1, kTileSize) + 1) * kTileSize,
                                    (floorDiv(visible.bottom() - 1, kTileSize) + 1) * kTileSize)
                        .intersected(Rect::fromSize(m_document.size()));
        return !m_visible.isEmpty() && (finer || moved);
    }

    /// The one step that changes the document.
    void apply(const Placement& placement, Sampling sampling, const char* name)
    {
        if (!m_lifted || isOutdated() || placement.isIdentity()) {
            clear();
            return;
        }
        PlaceOptions options;
        options.sampling = sampling;
        m_document.apply(withViewState(place(*m_lifted, placement, options)), name);
        clear();
    }

private:
    static constexpr std::int64_t kSamplesPerThread = 400'000;
    // Previews hold one tile for every tile they change.
    static constexpr std::int64_t kDragPixels = std::int64_t{64} * 1024 * 1024;  // 256 MB
    static constexpr std::int64_t kRestPixels = std::int64_t{256} * 1024 * 1024; // 1 GB

    struct Shown {
        Placement placement;
        Sampling sampling = Sampling::Nearest;
        int step = 1;
        Rect area;
        friend bool operator==(const Shown&, const Shown&) = default;
    };

    /// Takes over what may have changed since without being an undo step.
    [[nodiscard]] DocumentState withViewState(DocumentState next) const
    {
        const DocumentState& current = m_document.state();
        next.activeLayer = current.activeLayer;
        next.rapport = next.rapport.withViewOf(current.rapport);
        return next;
    }

    Document& m_document;
    double m_zoom;
    Rect m_visible;
    std::optional<LiftedPixels> m_lifted;
    UndoStack::StateId m_state = 0;
    LayerId m_layer = 0;
    std::optional<Shown> m_shown;
};

Sampling samplingFrom(const ParamSet& options)
{
    const std::string id = options.text("resampling");
    return id == "bilinear" ? Sampling::Bilinear : id == "bicubic" ? Sampling::Bicubic : Sampling::Nearest;
}

// -------------------------------------------------------------------- move

class MoveInteraction final : public ToolInteraction {
public:
    MoveInteraction(PixelMover mover, PointF start) : m_mover(std::move(mover)), m_start(start) {}

    void dragged(const PointerSample& sample) override
    {
        double dx = std::round(sample.position.x - m_start.x);
        double dy = std::round(sample.position.y - m_start.y);
        if (sample.shift)
            (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0.0;
        m_placement.matrix = Matrix3::translation(dx, dy);
        if (!m_mover.isOutdated())
            m_mover.show(m_placement, Sampling::Nearest, true);
    }
    void viewChanged(double devicePixelsPerPixel, const Rect& visible) override
    {
        if (m_mover.setView(devicePixelsPerPixel, visible) && !m_mover.isOutdated())
            m_mover.show(m_placement, Sampling::Nearest, true);
    }
    void finish() override { m_mover.apply(m_placement, Sampling::Nearest, "Move"); }
    void cancel() override { m_mover.clear(); }
    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        if (!m_placement.isIdentity() && !m_mover.isOutdated()) {
            const PointF by{m_placement.matrix.c, m_placement.matrix.f};
            ToolOverlay::Path path;
            for (const PointF corner : cornersOf(m_mover.box()))
                path.points.push_back({corner.x + by.x, corner.y + by.y});
            path.closed = true;
            path.dashed = true;
            overlay.paths.push_back(std::move(path));
        }
        return overlay;
    }

private:
    PixelMover m_mover;
    PointF m_start;
    Placement m_placement;
};

// ---------------------------------------------------------- free transform

class TransformInteraction final : public ToolInteraction {
public:
    TransformInteraction(ToolContext context, PixelMover mover)
        : m_context(std::move(context)), m_mover(std::move(mover)), m_box(m_mover.box())
    {
        optionsChanged(m_context.options);
    }

    void pressed(const PointerSample& sample) override
    {
        if (!renewIfOutdated())
            return;
        press(sample, m_box.hitTest(sample.position, reach(), m_mode));
    }
    /// The press that started the tool. Outside the box it only shows the box.
    void pressedToStart(const PointerSample& sample)
    {
        const TransformBox::Hit hit = m_box.hitTest(sample.position, reach(), m_mode);
        press(sample, hit.grip == TransformBox::Grip::Outside ? TransformBox::Hit{} : hit);
    }
    void dragged(const PointerSample& sample) override
    {
        if (!m_press || isOutdated())
            return;
        // Undoes a slight tremble of the hand on a click.
        if (!m_press->moved && std::hypot(sample.position.x - m_press->position.x, sample.position.y - m_press->position.y) * m_mover.zoom() < 2.0)
            return;
        m_press->moved = true;
        const std::optional<TransformBox> box = m_press->box.dragged(m_press->hit, m_press->position, sample.position, m_mode,
                                                                     {sample.shift, sample.alt, sample.control});
        if (!box || *box == m_box)
            return;
        m_box = *box;
        show(true);
    }
    void hovered(const PointerSample&) override { renewIfOutdated(); }
    bool released(const PointerSample& sample) override
    {
        dragged(sample);
        if (!m_press)
            return false;
        const Press press = *std::exchange(m_press, std::nullopt);
        if (isOutdated())
            return false;
        if (!(m_box == press.box))
            m_earlier.push_back(press.box);
        if (press.moved)
            show(false);
        return !press.moved && sample.clicks == 2 && press.hit.grip == TransformBox::Grip::Inside;
    }
    bool removeLast() override
    {
        if (m_earlier.empty() || isOutdated())
            return false;
        m_box = m_earlier.back();
        m_earlier.pop_back();
        show(false);
        return true;
    }
    void optionsChanged(const ParamSet& options) override
    {
        const std::string mode = options.text("mode");
        m_mode = mode == "skew" ? TransformBox::Mode::Skew
            : mode == "perspective" ? TransformBox::Mode::Perspective
            : mode == "warp" ? TransformBox::Mode::Warp
                             : TransformBox::Mode::Free;
        m_sampling = samplingFrom(options);
        if (m_mover.hasPixels() && !isOutdated())
            show(false);
    }
    void viewChanged(double devicePixelsPerPixel, const Rect& visible) override
    {
        if (m_mover.setView(devicePixelsPerPixel, visible) && m_mover.hasPixels() && !isOutdated())
            show(m_press.has_value());
    }
    void finish() override
    {
        if (m_mover.hasPixels())
            m_mover.apply(m_box.placement(), m_sampling, "Free Transform");
    }
    void cancel() override { m_mover.clear(); }

    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        if (!m_mover.hasPixels() || isOutdated())
            return overlay;
        overlay.paths.push_back({m_box.outline(), true, false});
        if (m_mode == TransformBox::Mode::Warp) {
            for (std::vector<PointF>& line : m_box.meshLines())
                overlay.paths.push_back({std::move(line), false, true});
        }
        overlay.handles = m_box.handles(m_mode);
        return overlay;
    }

private:
    struct Press {
        TransformBox::Hit hit;
        PointF position;
        TransformBox box;
        bool moved = false;
    };

    void press(const PointerSample& sample, const TransformBox::Hit& hit)
    {
        m_press = Press{hit, sample.position, m_box, false};
    }
    void show(bool dragging) { m_mover.show(m_box.placement(), m_sampling, dragging); }
    [[nodiscard]] double reach() const { return 10.0 / m_mover.zoom(); }

    /// An untouched box also follows a change of the active layer.
    [[nodiscard]] bool isOutdated() const
    {
        return m_mover.isOutdated() || (m_box.isUntouched() && !m_mover.isOnActiveLayer());
    }
    /// After an undo there are new pixels to work on: starts again with them.
    /// Returns false when there are none.
    bool renewIfOutdated()
    {
        if (isOutdated()) {
            m_mover.clear();
            m_press.reset();
            m_earlier.clear();
            ToolContext quiet = m_context;
            quiet.refused = nullptr;
            if (m_mover.lift(quiet))
                m_box = TransformBox(m_mover.box());
        }
        return m_mover.hasPixels();
    }

    ToolContext m_context;
    PixelMover m_mover;
    TransformBox m_box;
    std::vector<TransformBox> m_earlier; ///< before each drag, for Backspace
    std::optional<Press> m_press;
    TransformBox::Mode m_mode = TransformBox::Mode::Free;
    Sampling m_sampling = Sampling::Nearest;
};

std::unique_ptr<TransformInteraction> startTransform(ToolContext context)
{
    PixelMover mover(context);
    if (!mover.lift(context))
        return nullptr;
    return std::make_unique<TransformInteraction>(std::move(context), std::move(mover));
}

} // namespace

void registerTransformTools(ToolRegistry& registry)
{
    ToolDescriptor move;
    move.id = "move";
    move.label = "Move";
    move.icon = "move";
    move.shortcut = "V";
    move.hint = "Drag the selected pixels, or the whole layer. Shift keeps to one direction, Alt moves a copy.";
    move.group = 60;
    move.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        PixelMover mover(context);
        if (!mover.lift(context, start.alt))
            return nullptr;
        return std::make_unique<MoveInteraction>(std::move(mover), start.position);
    };
    registry.add(std::move(move));

    ToolDescriptor transform;
    transform.id = "transform";
    transform.label = "Free Transform";
    transform.icon = "transform";
    transform.shortcut = "Ctrl+T";
    transform.hint = "Drag a handle to scale, inside the box to move, outside to rotate. Shift keeps proportions or 15° "
                     "steps, Alt scales about the centre, Ctrl on a corner distorts. Enter or a double click applies, "
                     "Backspace takes back the last drag, Escape restores everything.";
    transform.group = 60;
    transform.options = {ParamSpec::choice("mode", "Mode", "free",
                                           {{"free", "Free"},
                                            {"skew", "Skew"},
                                            {"perspective", "Perspective"},
                                            {"warp", "Warp (curves)"}}),
                         resamplingParameter()};
    transform.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        std::unique_ptr<TransformInteraction> interaction = startTransform(std::move(context));
        if (interaction)
            interaction->pressedToStart(start);
        return interaction;
    };
    transform.activate = [](ToolContext context) -> std::unique_ptr<ToolInteraction> {
        return startTransform(std::move(context));
    };
    registry.add(std::move(transform));
}

} // namespace loom
