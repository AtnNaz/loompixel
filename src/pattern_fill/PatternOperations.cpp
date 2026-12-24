#include "pattern_fill/PatternOperations.h"

#include "pattern_fill/PatternTile.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <numeric>
#include <utility>

namespace loom {
namespace {

std::int64_t floorMod(std::int64_t value, std::int64_t divisor)
{
    const std::int64_t rest = value % divisor;
    return rest < 0 ? rest + divisor : rest;
}

/// One axis of a pattern: `count` repeats on `length` pixels. Fractions are
/// exact, so that a whole number of repeats ends precisely at the edge.
struct Axis {
    std::int64_t length = 1;
    std::int64_t count = 1;

    /// Position of a pixel's centre in units of 1 / (2 * length) repeats.
    [[nodiscard]] std::int64_t position(std::int64_t pixel) const { return (2 * pixel + 1) * count; }
    /// The same within one repeat.
    [[nodiscard]] std::int64_t phase(std::int64_t pixel) const { return floorMod(position(pixel), 2 * length); }
    [[nodiscard]] bool isOddRepeat(std::int64_t pixel) const
    {
        return floorMod(position(pixel), 4 * length) >= 2 * length;
    }
    [[nodiscard]] double pixelsPerRepeat() const { return static_cast<double>(length) / static_cast<double>(count); }
    [[nodiscard]] std::int64_t period() const { return length / std::gcd(length, count); }
};

struct Axes {
    Axis x; ///< along the design's rows
    Axis y;
};

Axes axesFor(const PatternPlacement& placement, std::int64_t naturalX, std::int64_t naturalY)
{
    Axes axes{{naturalX, 1}, {naturalY, 1}};
    if (placement.countX > 0)
        axes.x = {placement.area.width, placement.countX};
    if (placement.countY > 0)
        axes.y = {placement.area.height, placement.countY};
    if (placement.countX > 0 && placement.countY == 0)
        axes.y = {naturalY * axes.x.length, naturalX * axes.x.count};
    if (placement.countY > 0 && placement.countX == 0)
        axes.x = {naturalX * axes.y.length, naturalY * axes.y.count};
    return axes;
}

/// Counted repeats start at the area, others at the design's corner, so that
/// neighbouring areas filled one after another continue each other.
Point originOf(const PatternPlacement& placement)
{
    const bool counted = placement.countX > 0 || placement.countY > 0;
    return {placement.offset.x + (counted ? placement.area.x : 0), placement.offset.y + (counted ? placement.area.y : 0)};
}

/// 0..3 for multiples of a quarter turn, otherwise -1.
int quarterTurns(double angle)
{
    const double turns = angle / 90.0;
    return turns == std::floor(turns) ? static_cast<int>(floorMod(static_cast<std::int64_t>(turns), 4)) : -1;
}

/// Undoes a clockwise turn by quarters: from design to pattern pixels.
Point unturned(Point p, int quarters)
{
    switch (quarters) {
    case 1: return {p.y, -1 - p.x};
    case 2: return {-1 - p.x, -1 - p.y};
    case 3: return {-1 - p.y, p.x};
    default: return p;
    }
}

} // namespace

FillPattern structurePattern(Structure structure, std::vector<Rgba8> colors, int size, double weight,
                             const PatternPlacement& placement)
{
    const Axes axes = axesFor(placement, size, size);
    const Point origin = originOf(placement);
    const int quarters = quarterTurns(placement.angle);
    const auto count = static_cast<int>(colors.size());
    const auto colorAt = [structure, weight, count, colors = std::move(colors)](double u, double v) {
        return colors[static_cast<std::size_t>(structureColor(structure, u, v, weight, count))];
    };
    if (quarters >= 0) {
        const Axis u = quarters % 2 == 0 ? axes.x : axes.y;
        const Axis v = quarters % 2 == 0 ? axes.y : axes.x;
        return {[=](int x, int y, int pixels, Rgba8* out) {
                    for (int i = 0; i < pixels; ++i) {
                        const Point p = unturned({x + i - origin.x, y - origin.y}, quarters);
                        out[i] = colorAt(static_cast<double>(u.phase(p.x)) / static_cast<double>(2 * u.length),
                                         static_cast<double>(v.phase(p.y)) / static_cast<double>(2 * v.length));
                    }
                },
                axes.x.period(), axes.y.period()};
    }
    const double radians = placement.angle * std::numbers::pi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const double width = axes.x.pixelsPerRepeat();
    const double height = axes.y.pixelsPerRepeat();
    return {[=](int x, int y, int pixels, Rgba8* out) {
                const auto inCell = [](double value) {
                    const double rest = value - std::floor(value);
                    return rest < 1.0 ? rest : 0.0; // tiny negative values round up to 1
                };
                const double py = y - origin.y + 0.5;
                for (int i = 0; i < pixels; ++i) {
                    const double px = x + i - origin.x + 0.5;
                    out[i] = colorAt(inCell((px * cosine + py * sine) / width), inCell((py * cosine - px * sine) / height));
                }
            },
            0, 0};
}

FillPattern tilePattern(PixelImage tile, int scale, RapportShift arrangement, const PatternPlacement& placement)
{
    const int quarters = std::max(0, quarterTurns(placement.angle));
    const bool upright = quarters % 2 == 0;
    const Size size = tile.size;
    const Axes axes = axesFor(placement, std::int64_t{upright ? size.width : size.height} * scale,
                              std::int64_t{upright ? size.height : size.width} * scale);
    const Axis u = upright ? axes.x : axes.y;
    const Axis v = upright ? axes.y : axes.x;
    const Point origin = originOf(placement);
    const auto image = std::make_shared<const PixelImage>(std::move(tile));
    const bool drops = arrangement == RapportShift::HalfDrop;
    const bool bricks = arrangement == RapportShift::Brick;
    // Alternating columns or rows repeat after two.
    const bool doubleX = upright ? drops : bricks;
    const bool doubleY = upright ? bricks : drops;
    return {[=](int x, int y, int pixels, Rgba8* out) {
                for (int i = 0; i < pixels; ++i) {
                    const Point p = unturned({x + i - origin.x, y - origin.y}, quarters);
                    auto column = static_cast<int>(u.phase(p.x) * size.width / (2 * u.length));
                    auto row = static_cast<int>(v.phase(p.y) * size.height / (2 * v.length));
                    if (drops && u.isOddRepeat(p.x))
                        row = (row + size.height - size.height / 2) % size.height;
                    if (bricks && v.isOddRepeat(p.y))
                        column = (column + size.width - size.width / 2) % size.width;
                    out[i] = image->row(row)[column];
                }
            },
            axes.x.period() * (doubleX ? 2 : 1), axes.y.period() * (doubleY ? 2 : 1)};
}

FillPattern weavePattern(Weave weave, WeaveColors colors, Point offset)
{
    const auto repeat = [](int threads, std::size_t colorCount, int pixels) {
        return std::lcm(std::int64_t{threads}, static_cast<std::int64_t>(colorCount)) * pixels;
    };
    const std::int64_t periodX = repeat(weave.ends(), colors.warp.size(), colors.endWidth);
    const std::int64_t periodY = repeat(weave.picks(), colors.weft.size(), colors.pickHeight);
    return {[weave = std::move(weave), colors = std::move(colors), offset](int x, int y, int pixels, Rgba8* out) {
                const auto colorOf = [](const std::vector<Rgba8>& list, int thread) {
                    return list[static_cast<std::size_t>(floorMod(thread, static_cast<std::int64_t>(list.size())))];
                };
                const int pick = floorDiv(y - offset.y, colors.pickHeight);
                const Rgba8 weft = colorOf(colors.weft, pick);
                for (int i = 0; i < pixels; ++i) {
                    const int end = floorDiv(x + i - offset.x, colors.endWidth);
                    out[i] = weave.isWarpUp(end, pick) ? colorOf(colors.warp, end) : weft;
                }
            },
            periodX, periodY};
}

FillPattern gradientPattern(Gradient gradient)
{
    // Bayer's matrix: every level spreads its pixels as evenly as possible.
    static constexpr std::array<std::uint8_t, 64> kMatrix{0,  32, 8,  40, 2,  34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26, 12, 44, 4,  36, 14, 46,
                                                          6,  38, 60, 28, 52, 20, 62, 30, 54, 22, 3,  35, 11, 43, 1,  33, 9,  41, 51, 19, 59, 27,
                                                          49, 17, 57, 25, 15, 47, 7,  39, 13, 45, 5,  37, 63, 31, 55, 23, 61, 29, 53, 21};
    const double radians = gradient.angle * std::numbers::pi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const Rect area = gradient.area;
    const double cx = area.x + area.width / 2.0;
    const double cy = area.y + area.height / 2.0;
    // The first and the last colour end exactly in the outermost corners.
    const double half = gradient.radial ? std::hypot(area.width, area.height) / 2.0
                                        : (std::abs(cosine) * area.width + std::abs(sine) * area.height) / 2.0;
    return {[=, colors = std::move(gradient.colors), steps = gradient.steps, radial = gradient.radial](int x, int y, int pixels, Rgba8* out) {
                const auto count = static_cast<int>(colors.size());
                const double dy = y + 0.5 - cy;
                for (int i = 0; i < pixels; ++i) {
                    const double dx = x + i + 0.5 - cx;
                    const double t = std::clamp(radial ? std::hypot(dx, dy) / half : (dx * cosine + dy * sine) / (2.0 * half) + 0.5, 0.0, 1.0);
                    if (steps == GradientSteps::Bands) {
                        out[i] = colors[static_cast<std::size_t>(std::min(count - 1, static_cast<int>(t * count)))];
                        continue;
                    }
                    const double place = t * (count - 1);
                    const int low = std::min(static_cast<int>(place), std::max(0, count - 2));
                    const double share = place - low;
                    const Rgba8 a = colors[static_cast<std::size_t>(low)];
                    const Rgba8 b = colors[static_cast<std::size_t>(std::min(count - 1, low + 1))];
                    if (steps == GradientSteps::Smooth) {
                        const auto mix = [share](std::uint8_t from, std::uint8_t to) {
                            return static_cast<std::uint8_t>(std::lround(from + (to - from) * share));
                        };
                        out[i] = {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
                        continue;
                    }
                    double threshold = 0.0;
                    if (steps == GradientSteps::Matrix) {
                        threshold = (kMatrix[static_cast<std::size_t>(floorMod(y, 8) * 8 + floorMod(x + i, 8))] + 0.5) / 64.0;
                    } else {
                        // A small mixing function in place of a list of random numbers.
                        std::uint32_t h = static_cast<std::uint32_t>(x + i) * 0x9E3779B1U ^ static_cast<std::uint32_t>(y) * 0x85EBCA77U;
                        h = (h ^ h >> 15) * 0x2C1B3C6DU;
                        h = (h ^ h >> 12) * 0x297A2D39U;
                        threshold = ((h ^ h >> 15) >> 8) / 16777216.0;
                    }
                    out[i] = share > threshold ? b : a;
                }
            },
            0, 0};
}

const std::vector<NamedWeave>& weaveLibrary()
{
    static const std::vector<NamedWeave> library = [] {
        std::vector<NamedWeave> list;
        list.push_back({"plain", "Plain", Weave::plain()});
        for (const auto& [up, down] : {std::pair{2, 1}, std::pair{2, 2}, std::pair{3, 1}}) {
            const std::string numbers = std::to_string(up) + std::to_string(down);
            const std::string name = "Twill " + std::to_string(up) + "/" + std::to_string(down);
            list.push_back({"twill" + numbers + "s", name + " S", Weave::twill(up, down, TwillLine::S)});
            list.push_back({"twill" + numbers + "z", name + " Z", Weave::twill(up, down, TwillLine::Z)});
        }
        list.push_back({"satin5", "Satin, 5 ends", Weave::satin(5, 2, true).value()});
        list.push_back({"sateen5", "Sateen (weft), 5 ends", Weave::satin(5, 2, false).value()});
        list.push_back({"satin8", "Satin, 8 ends", Weave::satin(8, 3, true).value()});
        list.push_back({"sateen8", "Sateen (weft), 8 ends", Weave::satin(8, 3, false).value()});
        list.push_back({"basket22", "Basket 2 x 2", Weave::basket(2)});
        list.push_back({"basket33", "Basket 3 x 3", Weave::basket(3)});
        return list;
    }();
    return library;
}

// ---------------------------------------------------------------- operations

namespace {

constexpr int kMaxRepeatCount = 4096;

ParamSpec offsetX() { return ParamSpec::integer("offsetX", "Move right", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px"); }
ParamSpec offsetY() { return ParamSpec::integer("offsetY", "Move down", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px"); }

ParamSpec repeatCount(const char* id, const char* label)
{
    return ParamSpec::integer(id, label, 0, 0, kMaxRepeatCount)
        .withHelp("Scales the pattern so that this many repeats fill the area. 0 keeps the size given above.");
}

ParamSpec keepParameter()
{
    return ParamSpec::boolean("keep", "Leave the layer visible where the pattern is transparent", true);
}

PatternPlacement placementOf(const DocumentState& state, const ParamSet& values)
{
    PatternPlacement placement;
    placement.area = selectionBounds(state);
    placement.offset = {values.integer("offsetX"), values.integer("offsetY")};
    placement.countX = values.integer("repeatsX");
    placement.countY = values.integer("repeatsY");
    return placement;
}

/// Less than a pixel for each repeat would only give a random picture.
bool repeatsFit(const PatternPlacement& placement)
{
    return placement.countX <= placement.area.width && placement.countY <= placement.area.height;
}

Error tooManyRepeats() { return {ErrorCode::InvalidArgument, "The area has fewer pixels than repeats."}; }
Error noColors() { return {ErrorCode::InvalidArgument, "Choose at least one colour."}; }

Result<DocumentState> fillStructure(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const std::vector<Rgba8> colors = values.colors("colors");
    if (colors.empty())
        return noColors();
    PatternPlacement placement = placementOf(state, values);
    placement.angle = values.real("angle");
    if (!repeatsFit(placement))
        return tooManyRepeats();
    const auto& library = structureLibrary();
    const auto structure = std::find_if(library.begin(), library.end(),
                                        [&](const StructureInfo& info) { return info.id == values.text("structure"); });
    const FillPattern pattern = structurePattern(structure->structure, colors, values.integer("size"),
                                                 values.integer("weight") / 100.0, placement);
    return fillActiveLayer(std::move(state), pattern, values.boolean("keep"), context);
}

Result<DocumentState> fillWeave(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    WeaveColors colors{values.colors("warp"), values.colors("weft"), values.integer("endWidth"),
                       values.integer("pickHeight")};
    if (colors.warp.empty() || colors.weft.empty())
        return noColors();
    const Point offset{values.integer("offsetX"), values.integer("offsetY")};
    const auto& library = weaveLibrary();
    const auto named = std::find_if(library.begin(), library.end(),
                                    [&](const NamedWeave& item) { return item.id == values.text("weave"); });
    const Result<Weave> weave = named == library.end() ? Weave::fromText(values.text("draft")) : Result<Weave>(named->weave);
    if (!weave)
        return weave.error();
    return fillActiveLayer(std::move(state), weavePattern(weave.value(), std::move(colors), offset),
                           values.boolean("keep"), context);
}

Result<DocumentState> fillGradient(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    Gradient gradient;
    gradient.colors = values.colors("colors");
    if (gradient.colors.empty())
        return noColors();
    const std::string steps = values.text("steps");
    gradient.steps = steps == "bands" ? GradientSteps::Bands
        : steps == "random"           ? GradientSteps::Random
        : steps == "smooth"           ? GradientSteps::Smooth
                                      : GradientSteps::Matrix;
    gradient.radial = values.text("shape") == "radial";
    gradient.angle = values.real("angle");
    gradient.area = selectionBounds(state);
    return fillActiveLayer(std::move(state), gradientPattern(std::move(gradient)), values.boolean("keep"), context);
}

Result<DocumentState> fillTile(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    Result<PixelImage> tile = decodePattern(values.text("pattern"));
    if (!tile)
        return tile.error();
    PatternPlacement placement = placementOf(state, values);
    placement.angle = std::stoi(values.text("rotation"));
    if (!repeatsFit(placement))
        return tooManyRepeats();
    const std::string arrangement = values.text("arrangement");
    const RapportShift shift = arrangement == "halfDrop" ? RapportShift::HalfDrop
        : arrangement == "brick"                         ? RapportShift::Brick
                                                         : RapportShift::None;
    const FillPattern pattern = tilePattern(std::move(tile).value(), values.integer("scale"), shift, placement);
    return fillActiveLayer(std::move(state), pattern, values.boolean("keep"), context);
}

} // namespace

void registerPatternOperations(OperationRegistry& registry)
{
    std::vector<ParamChoice> structures;
    for (const StructureInfo& info : structureLibrary())
        structures.push_back({info.id, info.label});
    Operation structure;
    structure.id = kFillStructureOperation;
    structure.label = "Fill with Structure";
    structure.parameters = {
        ParamSpec::choice("structure", "Structure", "stripes", structures),
        ParamSpec::colorList("colors", "Colours", {kWhite, kBlack}).withHelp("The first colour is the ground."),
        ParamSpec::integer("size", "Repeat size", 16, 1, 4096, " px"),
        ParamSpec::integer("weight", "Line and shape weight", 50, 1, 100, " %")
            .withHelp("Thickness of lines and joints, and size of dots and diamonds."),
        ParamSpec::real("angle", "Rotation", 0.0, -360.0, 360.0, 1, " °"),
        offsetX(),
        offsetY(),
        repeatCount("repeatsX", "Repeats across"),
        repeatCount("repeatsY", "Repeats down"),
        keepParameter(),
    };
    structure.run = fillStructure;
    structure.unavailable = activeLayerProblem;
    registry.add(std::move(structure));

    std::vector<ParamChoice> weaves;
    for (const NamedWeave& item : weaveLibrary())
        weaves.push_back({item.id, item.label});
    weaves.push_back({"custom", "Own draft"});
    Operation weave;
    weave.id = kFillWeaveOperation;
    weave.label = "Fill with Weave";
    weave.parameters = {
        ParamSpec::choice("weave", "Weave", "plain", weaves),
        ParamSpec::text("draft", "Own draft", "1010/0101")
            .withHelp("Used with the weave \"Own draft\". One group of digits per pick from top to bottom, separated by /. "
                      "1: the warp lies above; 0: the weft lies above."),
        ParamSpec::colorList("warp", "Warp colours", {kBlack}).withHelp("Repeated from end to end."),
        ParamSpec::colorList("weft", "Weft colours", {kWhite}).withHelp("Repeated from pick to pick."),
        ParamSpec::integer("endWidth", "Width of an end", 1, 1, 256, " px"),
        ParamSpec::integer("pickHeight", "Height of a pick", 1, 1, 256, " px"),
        offsetX(),
        offsetY(),
        keepParameter(),
    };
    weave.run = fillWeave;
    weave.unavailable = activeLayerProblem;
    registry.add(std::move(weave));

    Operation gradient;
    gradient.id = kFillGradientOperation;
    gradient.label = "Fill with Gradient";
    gradient.parameters = {
        ParamSpec::colorList("colors", "Colours", {kBlack, kWhite}).withHelp("From the beginning to the end, or from the middle to the corners."),
        ParamSpec::choice("steps", "Between the colours", "matrix",
                          {{"matrix", "Regular mixed pixels"},
                           {"random", "Irregular mixed pixels"},
                           {"bands", "Bands of one colour"},
                           {"smooth", "New colours in between"}})
            .withHelp("Only the last one needs more yarns than the colours above."),
        ParamSpec::choice("shape", "Shape", "linear", {{"linear", "Straight across the area"}, {"radial", "From the middle outwards"}}),
        ParamSpec::real("angle", "Direction", 0.0, -360.0, 360.0, 1, " °").withHelp("Clockwise; 0 runs from left to right, 90 from top to bottom."),
        keepParameter(),
    };
    gradient.run = fillGradient;
    gradient.unavailable = activeLayerProblem;
    registry.add(std::move(gradient));

    Operation tile;
    tile.id = kFillPatternOperation;
    tile.label = "Fill with Pattern";
    tile.parameters = {
        ParamSpec::text("pattern", "Pattern data", ""),
        ParamSpec::integer("scale", "Scale", 1, 1, 64, " x"),
        ParamSpec::choice("rotation", "Rotation", "0",
                          {{"0", "None"}, {"90", "90° clockwise"}, {"180", "180°"}, {"270", "90° anticlockwise"}}),
        ParamSpec::choice("arrangement", "Arrangement", "straight",
                          {{"straight", "Straight"}, {"halfDrop", "Half-drop"}, {"brick", "Brick"}}),
        offsetX(),
        offsetY(),
        repeatCount("repeatsX", "Repeats across"),
        repeatCount("repeatsY", "Repeats down"),
        keepParameter(),
    };
    tile.run = fillTile;
    tile.unavailable = activeLayerProblem;
    registry.add(std::move(tile));
}

} // namespace loom
