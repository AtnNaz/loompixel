#include "textile/PlanRenderer.h"

#include "core/Parallel.h"

#include <algorithm>
#include <array>
#include <bit>

namespace loom {
namespace {

constexpr int kBlock = LiftPlan::kBlockSide;
constexpr int kGridFrom = 6;    ///< pixels per thread from which lines are drawn
constexpr int kShadingFrom = 4; ///< and from which threads look round
constexpr int kGroup = 8;       ///< threads between heavier lines, as on point paper

constexpr Rgba8 kLine{200, 200, 200, 255};
constexpr Rgba8 kHeavyLine{110, 110, 110, 255};

Rgba8 darker(Rgba8 c)
{
    const auto scaled = [](std::uint8_t value) { return static_cast<std::uint8_t>(value * 7 / 10); };
    return {scaled(c.r), scaled(c.g), scaled(c.b), c.a};
}

std::uint8_t average(std::uint64_t sum, std::uint64_t count)
{
    return static_cast<std::uint8_t>((sum + count / 2) / count);
}

} // namespace

PlanScale PlanScale::larger() const
{
    if (threadsPerPixel > 1)
        return {1, threadsPerPixel / 2};
    return {std::min(kMaxPixels, pixelsPerThread * 2), 1};
}

PlanScale PlanScale::smaller() const
{
    if (pixelsPerThread > 1)
        return {pixelsPerThread / 2, 1};
    return {1, std::min(kMaxThreads, threadsPerPixel * 2)};
}

Size PlanScale::imageSize(int ends, int picks) const
{
    const auto side = [this](int threads) {
        return (threads * pixelsPerThread + threadsPerPixel - 1) / threadsPerPixel;
    };
    return {side(ends), side(picks)};
}

PlanScale PlanScale::fitting(int ends, int picks, Size room)
{
    PlanScale scale{kMaxPixels, 1};
    for (;;) {
        const Size size = scale.imageSize(ends, picks);
        const PlanScale next = scale.smaller();
        if ((size.width <= room.width && size.height <= room.height) || next == scale)
            return scale;
        scale = next;
    }
}

PlanRenderer::PlanRenderer(const LiftPlan& plan, const TextileData& data)
    : m_plan(plan), m_warp(warpThreadColors(data, plan.ends())), m_weft(weftThreadColors(data, plan.picks())),
      m_masks(static_cast<std::size_t>(plan.blockColumns()))
{
    for (int end = 0; end < plan.ends(); ++end) {
        std::vector<ColorMask>& masks = m_masks[static_cast<std::size_t>(end / kBlock)];
        const Rgba8 color = m_warp[static_cast<std::size_t>(end)];
        auto entry = std::find_if(masks.begin(), masks.end(), [&](const ColorMask& item) { return item.color == color; });
        if (entry == masks.end())
            entry = masks.insert(masks.end(), {color, 0});
        entry->ends |= std::uint64_t{1} << (end % kBlock);
    }
}

void PlanRenderer::render(PlanLook look, PlanScale scale, const Rect& area, Rgba8* dst, std::ptrdiff_t stride) const
{
    if (area.isEmpty())
        return;
    const Rect visible = area.intersected(Rect::fromSize(scale.imageSize(m_plan.ends(), m_plan.picks())));
    constexpr int kRows = 16;
    parallelFor(static_cast<std::size_t>((area.height + kRows - 1) / kRows), [&](std::size_t job) {
        const int first = static_cast<int>(job) * kRows;
        for (int i = first; i < std::min(area.height, first + kRows); ++i) {
            Rgba8* row = dst + i * stride;
            std::fill(row, row + area.width, kTransparent);
            const int y = area.y + i;
            if (visible.isEmpty() || y < visible.top() || y >= visible.bottom())
                continue;
            row += visible.x - area.x;
            if (scale.threadsPerPixel == 1)
                renderEnlarged(look, scale.pixelsPerThread, visible, y, row);
            else
                renderReduced(look, scale.threadsPerPixel, visible, y, row);
        }
    });
}

void PlanRenderer::renderEnlarged(PlanLook look, int side, const Rect& area, int y, Rgba8* row) const
{
    const int pick = y / side;
    const int offsetY = y % side;
    const Rgba8 weft = m_weft[static_cast<std::size_t>(pick)];
    const bool shaded = side >= kShadingFrom;
    const bool pickEdge = shaded && (offsetY == 0 || offsetY == side - 1);
    for (int x = area.left(); x < area.right(); ++x) {
        const int end = look == PlanLook::Back ? m_plan.ends() - 1 - x / side : x / side;
        const int offsetX = x % side;
        const bool up = m_plan.isWarpUp(end, pick) != (look == PlanLook::Back);
        Rgba8 color;
        if (look == PlanLook::Lift) {
            color = up ? kBlack : kWhite;
            if (side >= kGridFrom && (offsetX == 0 || offsetY == 0)) {
                const bool heavy = (offsetX == 0 && end % kGroup == 0) || (offsetY == 0 && pick % kGroup == 0);
                color = heavy ? kHeavyLine : kLine;
            }
        } else if (up) {
            const Rgba8 warp = m_warp[static_cast<std::size_t>(end)];
            color = shaded && (offsetX == 0 || offsetX == side - 1) ? darker(warp) : warp;
        } else {
            color = pickEdge ? darker(weft) : weft;
        }
        *row++ = color;
    }
}

void PlanRenderer::renderReduced(PlanLook look, int threads, const Rect& area, int y, Rgba8* row) const
{
    const int firstPick = y * threads;
    const int pickCount = std::min(threads, m_plan.picks() - firstPick);
    const int blockRow = firstPick / kBlock;
    const auto firstWord = static_cast<std::size_t>(firstPick % kBlock);
    const int lastColumn = (m_plan.ends() + threads - 1) / threads - 1;
    for (int x = area.left(); x < area.right(); ++x) {
        const int firstEnd = (look == PlanLook::Back ? lastColumn - x : x) * threads;
        const int endCount = std::min(threads, m_plan.ends() - firstEnd);
        const int column = firstEnd / kBlock;
        const std::uint64_t mask
            = (endCount == kBlock ? ~std::uint64_t{0} : (std::uint64_t{1} << endCount) - 1) << (firstEnd % kBlock);
        const LiftPlan::Block& block = m_plan.block(column, blockRow);
        const auto total = static_cast<std::uint64_t>(endCount) * static_cast<std::uint64_t>(pickCount);
        if (look == PlanLook::Lift) {
            std::uint64_t up = 0;
            for (int i = 0; i < pickCount; ++i)
                up += static_cast<std::uint64_t>(std::popcount(block[firstWord + static_cast<std::size_t>(i)] & mask));
            const std::uint8_t grey = average((total - up) * 255, total);
            *row++ = {grey, grey, grey, 255};
            continue;
        }
        std::array<std::uint64_t, 4> sum{};
        const auto add = [&sum](Rgba8 color, int count) {
            const auto weight = static_cast<std::uint64_t>(count);
            sum[0] += color.r * weight;
            sum[1] += color.g * weight;
            sum[2] += color.b * weight;
            sum[3] += color.a * weight;
        };
        for (int i = 0; i < pickCount; ++i) {
            const std::uint64_t up = block[firstWord + static_cast<std::size_t>(i)];
            const std::uint64_t marks = (look == PlanLook::Back ? ~up : up) & mask;
            add(m_weft[static_cast<std::size_t>(firstPick + i)], endCount - std::popcount(marks));
            for (const ColorMask& entry : m_masks[static_cast<std::size_t>(column)])
                add(entry.color, std::popcount(marks & entry.ends));
        }
        *row++ = {average(sum[0], total), average(sum[1], total), average(sum[2], total), average(sum[3], total)};
    }
}

} // namespace loom
