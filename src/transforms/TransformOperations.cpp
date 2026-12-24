#include "transforms/TransformOperations.h"

#include "transforms/GridTransforms.h"
#include "transforms/Placement.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

Sampling samplingOf(const ParamSet& p)
{
    const std::string id = p.text("resampling");
    if (id == "bilinear")
        return Sampling::Bilinear;
    if (id == "bicubic")
        return Sampling::Bicubic;
    if (id == "majority")
        return Sampling::Majority;
    return id == "area" ? Sampling::Area : Sampling::Nearest;
}

PointF centerOf(const Rect& box) { return {box.x + box.width / 2.0, box.y + box.height / 2.0}; }

/// A turn about the middle that stays on whole pixels. When width and height
/// differ by an odd number the middle cannot be kept exactly; rounding towards
/// zero makes four turns end where they began.
Matrix3 quarterTurns(const Rect& box, int turns)
{
    Matrix3 m = Matrix3::rotation(90.0 * turns, {});
    int left = box.x;
    int top = box.y;
    if (turns % 2 != 0) {
        left += (box.width - box.height) / 2;
        top += (box.height - box.width) / 2;
    }
    PointF first = m.map({static_cast<double>(box.left()), static_cast<double>(box.top())});
    for (const PointF corner : cornersOf(box)) {
        const PointF p = m.map(corner);
        first = {std::min(first.x, p.x), std::min(first.y, p.y)};
    }
    m.c = left - first.x;
    m.f = top - first.y;
    return m;
}

using MatrixFor = std::function<Matrix3(const Rect& box, const ParamSet&)>;

/// An operation that moves the selected pixels as a matrix says.
void addPixelOperation(OperationRegistry& registry, std::string id, std::string label, std::vector<ParamSpec> parameters,
                       MatrixFor matrixFor)
{
    Operation operation;
    operation.id = std::move(id);
    operation.label = std::move(label);
    operation.parameters = std::move(parameters);
    operation.unavailable = activeLayerProblem;
    operation.run = [matrixFor = std::move(matrixFor)](DocumentState state, const ParamSet& p,
                                                       const OperationContext& context) -> Result<DocumentState> {
        const std::optional<LiftedPixels> lifted = liftPixels(state);
        if (!lifted)
            return Error{ErrorCode::InvalidArgument, "There is nothing to transform: all pixels here are transparent."};
        const Placement placement{matrixFor(lifted->box, p), std::nullopt};
        if (placement.isIdentity())
            return state;
        DocumentState next = place(*lifted, placement, {samplingOf(p), std::nullopt, 1}, context);
        if (context.isCancelled())
            return cancelledError();
        return next;
    };
    registry.add(std::move(operation));
}

Result<DocumentState> nudge(DocumentState state, const ParamSet& p, const OperationContext& context)
{
    const Point offset{p.integer("dx"), p.integer("dy")};
    if (offset == Point{})
        return state;
    if (const std::optional<LiftedPixels> lifted = liftPixels(state)) {
        DocumentState next = place(*lifted, {Matrix3::translation(offset.x, offset.y), std::nullopt}, {}, context);
        if (context.isCancelled())
            return cancelledError();
        return next;
    }
    if (!state.selection)
        return state;
    // Over transparent pixels the selection itself still moves.
    MaskGrid moved = state.selection->resized(state.size, offset);
    state.selection = std::make_shared<const MaskGrid>(std::move(moved));
    if (selectionBounds(state).isEmpty())
        state.selection.reset();
    return state;
}

Result<DocumentState> offsetPixels(DocumentState state, const ParamSet& p, const OperationContext& context)
{
    const Point offset{p.integer("dx"), p.integer("dy")};
    const bool all = p.boolean("allLayers");
    if (const std::optional<std::string> problem = activeLayerProblem(state); problem && !all)
        return Error{ErrorCode::InvalidArgument, *problem};
    const Rect canvas = Rect::fromSize(state.size);
    const Rect area = all ? canvas : selectionBounds(state);
    if (area.isEmpty() || offset == Point{})
        return state;
    // Across the whole canvas, a half-drop or brick repeat continues as in the
    // rapport, and the pattern stays seamless. Mirrored repeats have no such
    // continuation.
    RapportSettings repeat;
    if (area == canvas && !state.rapport.mirrorX && !state.rapport.mirrorY) {
        repeat.shiftMode = state.rapport.shiftMode;
        repeat.shift = state.rapport.shift;
    }
    const RapportLayout layout(repeat, area.size());
    if (all) {
        for (std::size_t i = 0; i < state.layers.size(); ++i) {
            OperationContext part = context;
            part.progress = [&](double fraction) {
                context.report((static_cast<double>(i) + fraction) / static_cast<double>(state.layers.size()));
            };
            state.layers[i].pixels = wrapped(state.layers[i].pixels, area, layout, offset, nullptr, part);
        }
        if (state.selection)
            state.selection = std::make_shared<const MaskGrid>(wrapped(*state.selection, area, layout, offset));
    } else {
        TileGrid& pixels = state.findLayer(state.activeLayer)->pixels;
        pixels = wrapped(pixels, area, layout, offset, state.selection.get(), context);
    }
    if (context.isCancelled())
        return cancelledError();
    return state;
}

// ------------------------------------------------------------ whole designs

/// Applies one change to every layer and to the selection.
template <typename Change>
void changeGrids(DocumentState& state, const OperationContext& context, const Change& change)
{
    const double parts = static_cast<double>(state.layers.size()) + (state.selection ? 1.0 : 0.0);
    double finished = 0.0;
    OperationContext part = context;
    part.progress = [&](double fraction) { context.report((finished + fraction) / parts); };
    for (Layer& layer : state.layers) {
        layer.pixels = change(layer.pixels, part);
        finished += 1.0;
    }
    if (state.selection)
        state.selection = std::make_shared<const MaskGrid>(change(*state.selection, part));
}

/// The repeat as it looks after turning or mirroring the design with it.
RapportSettings orientedRepeat(RapportSettings settings, Orientation orientation)
{
    if (orientation == Orientation::Rotate180)
        return settings;
    settings.shift = -settings.shift;
    if (!swapsSides(orientation))
        return settings;
    std::swap(settings.mirrorX, settings.mirrorY);
    std::swap(settings.repeatsX, settings.repeatsY);
    switch (settings.shiftMode) {
    case RapportShift::None: break;
    case RapportShift::Columns: settings.shiftMode = RapportShift::Rows; break;
    case RapportShift::Rows: settings.shiftMode = RapportShift::Columns; break;
    case RapportShift::HalfDrop: settings.shiftMode = RapportShift::Brick; break;
    case RapportShift::Brick: settings.shiftMode = RapportShift::HalfDrop; break;
    }
    return settings;
}

void addCanvasOrientation(OperationRegistry& registry, std::string id, std::string label, Orientation orientation)
{
    Operation operation;
    operation.id = std::move(id);
    operation.label = std::move(label);
    operation.run = [orientation](DocumentState state, const ParamSet&,
                                  const OperationContext& context) -> Result<DocumentState> {
        changeGrids(state, context, [orientation](const auto& grid, const OperationContext& part) {
            return oriented(grid, orientation, part);
        });
        if (context.isCancelled())
            return cancelledError();
        if (swapsSides(orientation)) {
            std::swap(state.size.width, state.size.height);
            std::swap(state.properties.pixelsPerInchX, state.properties.pixelsPerInchY);
        }
        state.rapport = orientedRepeat(state.rapport, orientation);
        return state;
    };
    registry.add(std::move(operation));
}

Result<DocumentState> resizeDesign(DocumentState state, const ParamSet& p, const OperationContext& context)
{
    const Size before = state.size;
    Size size{p.integer("width"), p.integer("height")};
    if (p.boolean("proportional")) {
        const double height = static_cast<double>(before.height) * size.width / before.width;
        if (height > kMaxCanvasDimension + 0.5)
            return Error{ErrorCode::LimitExceeded, "The design would become higher than 32768 pixels."};
        size.height = std::max(1, static_cast<int>(std::lround(height)));
    }
    if (!fitsTileBudget(size, state.layers.size()))
        return Error{ErrorCode::LimitExceeded, "The design has too many layers for this size."};
    if (size == before)
        return state;
    const Sampling sampling = samplingOf(p);
    changeGrids(state, context, [&](const auto& grid, const OperationContext& part) {
        return rescaled(grid, size, sampling, part);
    });
    if (context.isCancelled())
        return cancelledError();
    state.size = size;
    const double factorX = static_cast<double>(size.width) / before.width;
    const double factorY = static_cast<double>(size.height) / before.height;
    if (p.boolean("keepPhysicalSize")) {
        state.properties.pixelsPerInchX *= factorX;
        state.properties.pixelsPerInchY *= factorY;
    }
    if (state.rapport.shiftMode == RapportShift::Columns)
        state.rapport.shift = static_cast<int>(std::lround(state.rapport.shift * factorY));
    else if (state.rapport.shiftMode == RapportShift::Rows)
        state.rapport.shift = static_cast<int>(std::lround(state.rapport.shift * factorX));
    return state;
}

/// For one direction: which old pixel stands at every new place when only the middle
/// changes. It grows by further copies of a piece of `period` pixels from its middle
/// and shrinks by leaving out what is in its middle.
std::vector<int> middleMap(int before, int after, int first, int last, int period, bool stretches)
{
    const int inner = before - first - last;
    const int wanted = after - first - last;
    std::vector<int> map(static_cast<std::size_t>(after));
    const int piece = period > 0 ? std::min(period, inner) : inner;
    const int start = (inner - piece) / 2; // of the piece that is repeated
    const int before2 = start + piece;     // kept as it is, up to the end of the piece
    for (int x = 0; x < after; ++x) {
        int& from = map[static_cast<std::size_t>(x)];
        const int u = x - first;
        if (u < 0) {
            from = x;
        } else if (u >= wanted) {
            from = x - after + before;
        } else if (stretches) {
            from = first + static_cast<int>((2 * std::int64_t{u} + 1) * inner / (2 * std::int64_t{wanted}));
        } else if (wanted >= inner) {
            // The right-hand part keeps its distance from the right border.
            const int added = wanted - inner;
            from = first + (u < before2 ? u : u < before2 + added ? start + (u - start) % piece : u - added);
        } else {
            from = first + (u < (wanted + 1) / 2 ? u : u + inner - wanted);
        }
    }
    return map;
}

Result<DocumentState> resizeInside(DocumentState state, const ParamSet& p, const OperationContext& context)
{
    const Size before = state.size;
    const Size size{p.integer("width"), p.integer("height")};
    const int left = p.integer("left");
    const int right = p.integer("right");
    const int top = p.integer("top");
    const int bottom = p.integer("bottom");
    if (left + right >= std::min(before.width, size.width) || top + bottom >= std::min(before.height, size.height))
        return Error{ErrorCode::InvalidArgument, "The borders leave no room for the middle."};
    if (!fitsTileBudget(size, state.layers.size()))
        return Error{ErrorCode::LimitExceeded, "The design has too many layers for this size."};
    if (size == before)
        return state;
    const bool stretches = p.text("middle") == "stretch";
    const std::vector<int> columns = middleMap(before.width, size.width, left, right, p.integer("periodX"), stretches);
    const std::vector<int> rows = middleMap(before.height, size.height, top, bottom, p.integer("periodY"), stretches);
    changeGrids(state, context, [&](const auto& grid, const OperationContext& part) { return remapped(grid, columns, rows, part); });
    if (context.isCancelled())
        return cancelledError();
    state.size = size;
    return state;
}

/// Mirrors one sector around the middle of the selected area.
Result<DocumentState> kaleidoscope(DocumentState state, const ParamSet& p, const OperationContext& context)
{
    const int sectors = 2 * p.integer("mirrors"); // every second one is mirrored
    const double start = p.real("angle") * std::numbers::pi / 180.0;
    return filterActiveLayer(std::move(state), 0, [&](PixelImage& image) -> Status {
        const PixelImage source = image;
        const double sector = 2.0 * std::numbers::pi / sectors;
        const double cx = image.size.width / 2.0;
        const double cy = image.size.height / 2.0;
        for (int y = 0; y < image.size.height; ++y) {
            if (context.isCancelled())
                return cancelledError();
            Rgba8* out = image.row(y);
            for (int x = 0; x < image.size.width; ++x) {
                const double dx = x + 0.5 - cx;
                const double dy = y + 0.5 - cy;
                double angle = std::atan2(dy, dx) - start;
                angle -= std::floor(angle / (2.0 * sector)) * 2.0 * sector;
                if (angle > sector)
                    angle = 2.0 * sector - angle;
                const double radius = std::hypot(dx, dy);
                // Places exactly between two pixels must not depend on rounding, or the
                // mirrored parts differ.
                constexpr double kBias = 1.0e-6;
                const int px = static_cast<int>(std::floor(cx + radius * std::cos(angle + start) + kBias));
                const int py = static_cast<int>(std::floor(cy + radius * std::sin(angle + start) + kBias));
                const bool inside = px >= 0 && py >= 0 && px < image.size.width && py < image.size.height;
                out[x] = inside ? source.row(py)[px] : kTransparent;
            }
        }
        return okStatus();
    });
}

ParamSpec distance(const char* id, const char* label)
{
    return ParamSpec::integer(id, label, 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px");
}

} // namespace

ParamSpec resamplingParameter()
{
    return ParamSpec::choice("resampling", "Resampling", "nearest",
                             {{"nearest", "Nearest pixel (keeps the colours)"},
                              {"bilinear", "Bilinear (smooth)"},
                              {"bicubic", "Bicubic (smooth and sharp)"}})
        .withHelp("Smooth methods mix neighbouring pixels and create new colours.");
}

void registerTransformOperations(OperationRegistry& registry)
{
    addPixelOperation(registry, "transform.flipHorizontal", "Flip Horizontally", {}, [](const Rect& box, const ParamSet&) {
        return Matrix3::scaling(-1.0, 1.0, centerOf(box));
    });
    addPixelOperation(registry, "transform.flipVertical", "Flip Vertically", {}, [](const Rect& box, const ParamSet&) {
        return Matrix3::scaling(1.0, -1.0, centerOf(box));
    });
    const auto turn = [](int turns) {
        return [turns](const Rect& box, const ParamSet&) { return quarterTurns(box, turns); };
    };
    addPixelOperation(registry, "transform.rotate90", "Rotate 90° Clockwise", {}, turn(1));
    addPixelOperation(registry, "transform.rotate180", "Rotate 180°", {}, turn(2));
    addPixelOperation(registry, "transform.rotate270", "Rotate 90° Anticlockwise", {}, turn(3));

    addPixelOperation(registry, "transform.rotate", "Rotate",
                      {ParamSpec::real("angle", "Angle", 45.0, -360.0, 360.0, 2, "°").withHelp("Clockwise."),
                       resamplingParameter()},
                      [](const Rect& box, const ParamSet& p) {
                          const double quarters = p.real("angle") / 90.0;
                          if (quarters == std::floor(quarters))
                              return quarterTurns(box, (static_cast<int>(quarters) + 4) % 4);
                          return Matrix3::rotation(p.real("angle"), centerOf(box));
                      });
    addPixelOperation(registry, "transform.scale", "Scale",
                      {ParamSpec::real("width", "Width", 100.0, 0.1, 10000.0, 1, " %"),
                       ParamSpec::real("height", "Height", 100.0, 0.1, 10000.0, 1, " %"), resamplingParameter()},
                      [](const Rect& box, const ParamSet& p) {
                          // To whole pixels, so that the edges stay sharp.
                          const auto scaled = [](int begin, int length, double percent) {
                              const double size = std::max(1.0, std::round(length * percent / 100.0));
                              return std::pair(std::round(begin + (length - size) / 2.0), size);
                          };
                          const auto [left, width] = scaled(box.x, box.width, p.real("width"));
                          const auto [top, height] = scaled(box.y, box.height, p.real("height"));
                          return Matrix3::fromCorners(box, {PointF{left, top}, PointF{left + width, top},
                                                            PointF{left + width, top + height}, PointF{left, top + height}});
                      });
    addPixelOperation(registry, "transform.skew", "Skew",
                      {ParamSpec::real("horizontal", "Horizontally", 0.0, -80.0, 80.0, 1, "°"),
                       ParamSpec::real("vertical", "Vertically", 0.0, -80.0, 80.0, 1, "°"), resamplingParameter()},
                      [](const Rect& box, const ParamSet& p) {
                          const PointF center = centerOf(box);
                          const auto slope = [&](const char* id) { return std::tan(p.real(id) * std::numbers::pi / 180.0); };
                          Matrix3 across;
                          across.b = slope("horizontal");
                          across.c = -across.b * center.y;
                          Matrix3 down;
                          down.d = slope("vertical");
                          down.f = -down.d * center.x;
                          return down * across;
                      });

    Operation offset;
    offset.id = "transform.offset";
    offset.label = "Offset with Wrap-Around";
    offset.parameters = {distance("dx", "To the right"), distance("dy", "Down"),
                         ParamSpec::boolean("allLayers", "All layers, whole canvas", false)
                             .withHelp("Includes locked and hidden layers. Otherwise only the current layer moves, within the "
                                       "selection.")};
    offset.suggest = [](const DocumentState& state, ParamSet& values) {
        const Rect area = selectionBounds(state); // half the size shows the seams
        values.set("dx", area.width / 2);
        values.set("dy", area.height / 2);
    };
    offset.run = offsetPixels;
    registry.add(std::move(offset));

    Operation move;
    move.id = "transform.nudge";
    move.label = "Move by Distance";
    move.parameters = {distance("dx", "To the right"), distance("dy", "Down")};
    move.unavailable = activeLayerProblem;
    move.run = nudge;
    registry.add(std::move(move));

    addCanvasOrientation(registry, "transform.canvasRotate90", "Rotate Design 90° Clockwise", Orientation::Rotate90);
    addCanvasOrientation(registry, "transform.canvasRotate180", "Rotate Design 180°", Orientation::Rotate180);
    addCanvasOrientation(registry, "transform.canvasRotate270", "Rotate Design 90° Anticlockwise", Orientation::Rotate270);
    addCanvasOrientation(registry, "transform.canvasFlipHorizontal", "Flip Design Horizontally", Orientation::FlipHorizontal);
    addCanvasOrientation(registry, "transform.canvasFlipVertical", "Flip Design Vertically", Orientation::FlipVertical);

    Operation resize;
    resize.id = "transform.canvasResize";
    resize.label = "Resize Design";
    ParamSpec resampling = resamplingParameter();
    resampling.choices.push_back({"area", "Area average (best for reducing)"});
    resampling.choices.push_back({"majority", "Smooth outlines, keeps the colours"});
    resize.parameters
        = {ParamSpec::integer("width", "Width", 1000, 1, kMaxCanvasDimension, " px"),
           ParamSpec::integer("height", "Height", 1000, 1, kMaxCanvasDimension, " px"),
           ParamSpec::boolean("proportional", "Keep proportions", false).withHelp("The height then follows from the width."),
           std::move(resampling),
           ParamSpec::boolean("keepPhysicalSize", "Keep the physical size", true)
               .withHelp("Changes the pixel density instead of the size in centimetres.")};
    resize.suggest = [](const DocumentState& state, ParamSet& values) {
        values.set("width", state.size.width);
        values.set("height", state.size.height);
    };
    resize.run = resizeDesign;
    resize.destructive = true;
    registry.add(std::move(resize));

    Operation variant;
    variant.id = "transform.sizeVariant";
    variant.label = "Resize and Keep Borders";
    const auto border = [](const char* id, const char* label) { return ParamSpec::integer(id, label, 0, 0, kMaxCanvasDimension, " px"); };
    variant.parameters
        = {ParamSpec::integer("width", "Width", 1000, 1, kMaxCanvasDimension, " px"),
           ParamSpec::integer("height", "Height", 1000, 1, kMaxCanvasDimension, " px"),
           border("left", "Border on the left").withHelp("Borders and corners stay as they are, pixel by pixel."),
           border("right", "Border on the right"),
           border("top", "Border at the top"),
           border("bottom", "Border at the bottom"),
           ParamSpec::choice("middle", "The middle", "repeat", {{"repeat", "Repeats or loses a piece"}, {"stretch", "Is stretched"}}),
           ParamSpec::integer("periodX", "Repeat of the middle across", 0, 0, kMaxCanvasDimension, " px")
               .withHelp("Width of the motif that is repeated in the middle. There is no seam if the width changes by whole repeats. 0: all of "
                         "the middle."),
           ParamSpec::integer("periodY", "Repeat of the middle down", 0, 0, kMaxCanvasDimension, " px")};
    variant.suggest = [](const DocumentState& state, ParamSet& values) {
        values.set("width", state.size.width);
        values.set("height", state.size.height);
        values.set("left", state.size.width / 10);
        values.set("right", state.size.width / 10);
        values.set("top", state.size.height / 10);
        values.set("bottom", state.size.height / 10);
    };
    variant.run = resizeInside;
    variant.destructive = true;
    registry.add(std::move(variant));

    Operation mirrors;
    mirrors.id = "transform.kaleidoscope";
    mirrors.label = "Kaleidoscope";
    mirrors.parameters = {ParamSpec::integer("mirrors", "Mirrors", 4, 1, 32).withHelp("Each one doubles a sector. 4 give a star with eight parts."),
                          ParamSpec::real("angle", "Sector begins at", 0.0, -360.0, 360.0, 1, "°").withHelp("Clockwise from the right. The part "
                              "of the picture that lies there is repeated around the middle of the selection.")};
    mirrors.unavailable = activeLayerProblem;
    mirrors.run = kaleidoscope;
    registry.add(std::move(mirrors));
}

} // namespace loom
