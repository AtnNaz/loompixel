#include "simulation/PlannedCloth.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"
#include "textile/LiftPlanBuilder.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loom::simulation {
namespace {

int wrapped(int value, int count)
{
    const int rest = value % count;
    return rest < 0 ? rest + count : rest;
}

LinearColor meanOf(const YarnTexture& texture)
{
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    for (const Rgba8 pixel : texture.pixels) {
        const LinearColor c = toLinear(pixel);
        r += static_cast<double>(c.r);
        g += static_cast<double>(c.g);
        b += static_cast<double>(c.b);
    }
    const auto count = static_cast<double>(texture.pixels.size());
    return {static_cast<float>(r / count), static_cast<float>(g / count), static_cast<float>(b / count)};
}

YarnLook lookOf(const YarnSample& yarn)
{
    YarnLook look;
    look.width = static_cast<float>(yarn.diameter.value_or(0.0));
    if (yarn.turns && yarn.diameter && yarn.twist != YarnTwist::Unknown) {
        // A fibre on the surface goes once around the yarn in one turn.
        const double slope = std::numbers::pi * *yarn.diameter / 1000.0 * *yarn.turns;
        look.slope = static_cast<float>(std::min(slope, 3.0)) * (yarn.twist == YarnTwist::Z ? 1.0F : -1.0F);
        look.hasTwist = true;
    }
    if (yarn.texture) {
        const YarnTexture& t = *yarn.texture;
        look.columns = t.width;
        look.rows = t.height;
        look.length = static_cast<float>(t.length);
        const LinearColor mean = meanOf(t);
        look.texture.reserve(t.pixels.size());
        // Very dark channels would make huge factors out of the noise of a scanner.
        constexpr float kDark = 0.004F;
        for (const Rgba8 pixel : t.pixels) {
            const LinearColor c = toLinear(pixel);
            look.texture.push_back({(c.r + kDark) / (mean.r + kDark), (c.g + kDark) / (mean.g + kDark), (c.b + kDark) / (mean.b + kDark)});
        }
    }
    return look;
}

class PlannedCloth final : public WovenCloth {
public:
    PlannedCloth(LiftPlan plan, TextileData data, const YarnSet& yarns, ClothSide side, const Recoloring& recoloring)
        : m_plan(std::move(plan)), m_warpCells(data.warpOrder, data.warpSystems()), m_weftCells(data.weftOrder, data.weftSystems()),
          m_cells{m_warpCells.cellsOf(m_plan.ends()), m_weftCells.cellsOf(m_plan.picks())}, m_face(side == ClothSide::Face)
    {
        m_looks.reserve(yarns.yarns.size());
        for (const YarnSample& yarn : yarns.yarns)
            m_looks.push_back(lookOf(yarn));
        const auto dress = [&](const std::vector<Rgba8>& colors, std::vector<Dress>& threads) {
            threads.reserve(colors.size());
            for (const Rgba8 color : colors) {
                const Rgba8 shown = recoloring ? recoloring(color) : color;
                Dress look{toLinear(shown), shown, nullptr};
                if (const YarnLink* link = yarns.linkOf(color)) {
                    const YarnSample* yarn = yarns.find(link->yarn);
                    look.yarn = &m_looks[static_cast<std::size_t>(yarn - yarns.yarns.data())];
                    if (!link->dyed) {
                        look.color = toLinear(yarn->color);
                        look.shown = yarn->color;
                    }
                }
                threads.push_back(look);
            }
        };
        dress(warpThreadColors(data, m_plan.ends()), m_ends);
        dress(weftThreadColors(data, m_plan.picks()), m_picks);
    }

    [[nodiscard]] Size cells() const override { return m_cells; }
    [[nodiscard]] Thread end(int column, int row) const override { return threadOf(true, column, row); }
    [[nodiscard]] Thread pick(int column, int row) const override { return threadOf(false, column, row); }

    [[nodiscard]] Rgba8 colorAt(int column, int row) const
    {
        const Top top = topOf(column, row);
        return top.warp ? m_ends[static_cast<std::size_t>(top.end)].shown : m_picks[static_cast<std::size_t>(top.pick)].shown;
    }

private:
    struct Dress {
        LinearColor color;
        Rgba8 shown;
        const YarnLook* yarn = nullptr;
    };
    struct Top {
        int end = 0;
        int pick = 0;
        bool warp = false; ///< the end lies above the pick
    };

    /// The uppermost end and pick of a cell of one repeat.
    [[nodiscard]] Top topOf(int column, int row) const
    {
        if (!m_face)
            column = m_cells.width - 1 - column; // turned over from left to right
        Top top;
        int most = -1;
        for (int system = 0; system < m_warpCells.systems(); ++system) {
            const int end = m_warpCells.threadAt(column, system);
            int above = 0;
            for (int other = 0; other < m_weftCells.systems(); ++other)
                above += isEndAbove(end, m_weftCells.threadAt(row, other)) ? 1 : 0;
            if (above > most) {
                most = above;
                top.end = end;
            }
        }
        most = -1;
        for (int system = 0; system < m_weftCells.systems(); ++system) {
            const int pick = m_weftCells.threadAt(row, system);
            int above = 0;
            for (int other = 0; other < m_warpCells.systems(); ++other)
                above += isEndAbove(m_warpCells.threadAt(column, other), pick) ? 0 : 1;
            if (above > most) {
                most = above;
                top.pick = pick;
            }
        }
        top.warp = isEndAbove(top.end, top.pick);
        return top;
    }
    [[nodiscard]] bool isEndAbove(int end, int pick) const { return m_plan.isWarpUp(end, pick) == m_face; }

    [[nodiscard]] Thread threadOf(bool warp, int column, int row) const
    {
        const Top top = topOf(wrapped(column, m_cells.width), wrapped(row, m_cells.height));
        const int number = warp ? top.end : top.pick;
        const Dress& dress = (warp ? m_ends : m_picks)[static_cast<std::size_t>(number)];
        return {warp == top.warp, static_cast<std::uint32_t>(number), dress.color, dress.yarn};
    }

    LiftPlan m_plan;
    ThreadCells m_warpCells;
    ThreadCells m_weftCells;
    Size m_cells;
    bool m_face;
    std::vector<YarnLook> m_looks;
    std::vector<Dress> m_ends;
    std::vector<Dress> m_picks;
};

/// What every colour of the design asks of its tufts.
class PlannedCarpet final : public TuftedCarpet {
public:
    PlannedCarpet(const DocumentState& design, const PileCarpet& carpet, Size tufts, bool mirrored)
        : m_design(design), m_carpet(carpet), m_tufts(tufts), m_mirrored(mirrored), m_loops(carpet.kind == PileKind::Loop)
    {
        for (const PileRule& rule : carpet.rules) {
            m_highest = std::max(m_highest, static_cast<float>(rule.height.value_or(0.0)));
            m_loops = m_loops || (rule.yarn && rule.kind == PileKind::Loop);
            m_rules.emplace(keyOf(rule.design), Tuft{static_cast<float>(rule.height.value_or(0.0)), rule.kind == PileKind::Loop});
        }
    }
    [[nodiscard]] float highest() const override { return m_highest; }
    [[nodiscard]] bool hasLoops() const override { return m_loops; }
    void tufts(int column, int row, int count, Tuft* dst) const override
    {
        const Tuft usual{0.0F, m_carpet.kind == PileKind::Loop};
        std::fill_n(dst, count, usual);
        if (m_rules.empty())
            return;
        thread_local std::vector<Rgba8> pixels;
        const int y = wrapped(row, m_tufts.height) / m_carpet.tuftsPerPixelY;
        // Piece by piece up to the edge of a repeat, reading only what is asked for.
        for (int done = 0; done < count;) {
            const int first = wrapped(column + done, m_tufts.width);
            const int piece = std::min(count - done, m_tufts.width - first);
            const auto designColumn = [&](int tuft) { return (m_mirrored ? m_tufts.width - 1 - tuft : tuft) / m_carpet.tuftsPerPixelX; };
            const int from = std::min(designColumn(first), designColumn(first + piece - 1));
            const int width = std::max(designColumn(first), designColumn(first + piece - 1)) - from + 1;
            pixels.resize(static_cast<std::size_t>(width));
            compositeStraight(m_design, Rect{from, y, width, 1}, pixels.data(), width);
            for (int i = 0; i < piece; ++i) {
                const auto rule = m_rules.find(keyOf(pixels[static_cast<std::size_t>(designColumn(first + i) - from)]));
                if (rule != m_rules.end())
                    dst[done + i] = rule->second;
            }
            done += piece;
        }
    }

private:
    static std::uint32_t keyOf(Rgba8 c) { return std::uint32_t{c.r} << 16 | std::uint32_t{c.g} << 8 | c.b; }

    DocumentState m_design;
    PileCarpet m_carpet;
    std::unordered_map<std::uint32_t, Tuft> m_rules; ///< by colour of the design
    Size m_tufts;
    bool m_mirrored;
    bool m_loops;
    float m_highest = 0.0F;
};

/// Fills bands as high as the tiles of the picture, so that no two threads share one.
template <typename Row>
Status paint(DocumentState& picture, const OperationContext& context, const Row& row)
{
    // Painted beside the picture, as its tiles are not made for several writers.
    constexpr int kBand = 64;
    const int width = picture.size.width;
    for (int top = 0; top < picture.size.height; top += kBand) {
        if (context.isCancelled())
            return cancelledError();
        const int rows = std::min(kBand, picture.size.height - top);
        std::vector<Rgba8> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(rows));
        parallelFor(static_cast<std::size_t>(rows), [&](std::size_t line) {
            row(top + static_cast<int>(line), pixels.data() + line * static_cast<std::size_t>(width));
        });
        picture.layers[0].pixels.writeRect(Rect{0, top, width, rows}, pixels.data(), width);
        context.report(static_cast<double>(top + rows) / picture.size.height);
    }
    return okStatus();
}

Error tooLarge() { return Error{ErrorCode::LimitExceeded, "The cloth has too many threads for this simulation."}; }

} // namespace

Size wovenSize(Size design, const TextileData& data)
{
    const ThreadCells warp(data.warpOrder, data.warpSystems());
    const ThreadCells weft(data.weftOrder, data.weftSystems());
    // Widened first: a wrong size must not overflow.
    const std::int64_t width = std::int64_t{design.width} * data.endsPerPixel * warp.cells();
    const std::int64_t height = std::int64_t{design.height} * data.picksPerPixel * weft.cells();
    constexpr std::int64_t kMost = 1 << 30;
    return {static_cast<int>(std::min(width, kMost)), static_cast<int>(std::min(height, kMost))};
}

Size wovenSize(Size design, const PileCarpet& carpet) { return {design.width * carpet.tuftsPerPixelX, design.height * carpet.tuftsPerPixelY}; }

bool canWeave(Size places)
{
    return !places.isEmpty() && places.width <= kMaxCanvasDimension && places.height <= kMaxCanvasDimension && places.area() <= kMaxWovenCells;
}

DocumentState emptyWoven(const DocumentState& design, Size places)
{
    DocumentState picture = DocumentState::create(places, kTransparent);
    picture.properties = design.properties;
    picture.properties.pixelsPerInchX *= static_cast<double>(places.width) / design.size.width;
    picture.properties.pixelsPerInchY *= static_cast<double>(places.height) / design.size.height;
    picture.rapport.preview = design.rapport.preview;
    picture.rapport.repeatsX = design.rapport.repeatsX;
    picture.rapport.repeatsY = design.rapport.repeatsY;
    return picture;
}

Result<WovenDesign> weaveDesign(const DocumentState& design, const TextileData& data, const YarnSet& yarns, ClothSide side,
                                const Recoloring& recoloring, const OperationContext& context)
{
    if (!canWeave(wovenSize(design.size, data)))
        return tooLarge();
    Result<WovenPlan> plan = buildLiftPlan(design, data, context);
    if (!plan)
        return plan.error();
    const auto cloth = std::make_shared<const PlannedCloth>(std::move(plan.value().plan), data, yarns, side, recoloring);
    DocumentState picture = emptyWoven(design, cloth->cells());
    const int width = cloth->cells().width;
    const Status painted = paint(picture, context, [&](int y, Rgba8* row) {
        for (int x = 0; x < width; ++x)
            row[x] = cloth->colorAt(x, y);
    });
    if (!painted)
        return painted.error();
    return WovenDesign{std::move(picture), {cloth, nullptr}, 0};
}

Result<WovenDesign> weaveCarpet(const DocumentState& design, const PileCarpet& carpet, bool lower, const Recoloring& recoloring,
                                const OperationContext& context)
{
    if (!canWeave(wovenSize(design.size, carpet)))
        return tooLarge();
    const Result<PilePlan> plan = PilePlan::build(design, carpet, context);
    if (!plan)
        return plan.error();
    const Size tufts = plan.value().tufts();
    DocumentState picture = emptyWoven(design, tufts);
    const Status painted = paint(picture, context, [&](int y, Rgba8* row) {
        thread_local std::vector<Rgba8> pixels;
        pixels.resize(static_cast<std::size_t>(design.size.width));
        compositeStraight(design, Rect{0, y / carpet.tuftsPerPixelY, design.size.width, 1}, pixels.data(), design.size.width);
        for (int x = 0; x < tufts.width; ++x) {
            const int column = lower ? tufts.width - 1 - x : x;
            const std::uint8_t frame = plan.value().frameAt(pixels[static_cast<std::size_t>(column / carpet.tuftsPerPixelX)], column);
            const bool hasPile = frame != PilePlan::kNoPile && frame != PilePlan::kMissing;
            row[x] = !hasPile ? kTransparent
                : recoloring ? recoloring(plan.value().threadColor(frame, column))
                             : plan.value().threadColor(frame, column);
        }
    });
    if (!painted)
        return painted.error();
    WovenDesign woven{std::move(picture), {nullptr, std::make_shared<const PlannedCarpet>(design, carpet, tufts, lower)}, 0};
    for (const PilePlan::DesignColor& color : plan.value().colors())
        woven.missing += color.missing;
    return woven;
}

} // namespace loom::simulation
