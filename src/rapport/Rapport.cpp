#include "rapport/Rapport.h"

#include <algorithm>
#include <cstdint>

namespace loom {
namespace {

int wrap(std::int64_t value, int period)
{
    const std::int64_t rest = value % period;
    return static_cast<int>(rest < 0 ? rest + period : rest);
}

/// Copies to the left of (or above) the design; the rest follow it.
int leading(int repeats) { return (repeats - 1) / 2; }

} // namespace

RapportLayout::RapportLayout(const RapportSettings& settings, Size design) : m_settings(settings), m_design(design)
{
    m_settings.repeatsX = std::clamp(settings.repeatsX, 1, RapportSettings::kMaxRepeats);
    m_settings.repeatsY = std::clamp(settings.repeatsY, 1, RapportSettings::kMaxRepeats);
    m_extent = Rect::fromSize(design);
    if (settings.preview && !design.isEmpty()) {
        m_extent = {-leading(m_settings.repeatsX) * design.width, -leading(m_settings.repeatsY) * design.height,
                    m_settings.repeatsX * design.width, m_settings.repeatsY * design.height};
    }
}

RapportLayout RapportLayout::single(Size design) { return RapportLayout(RapportSettings{}, design); }

int RapportLayout::columnShift(int column) const
{
    // Reduced to one period: a full height more or less looks the same, and
    // keeping it small avoids overflow far away from the design. The row index
    // that locate() reports is relative to this reduced position.
    const int height = m_design.height;
    switch (m_settings.shiftMode) {
    case RapportShift::Columns: return m_settings.mirrorY ? wrap(std::int64_t{column} * m_settings.shift, 2 * height)
                                                          : wrap(std::int64_t{column} * m_settings.shift, height);
    case RapportShift::HalfDrop: return wrap(column, 2) * (height / 2);
    default: return 0;
    }
}

int RapportLayout::rowShift(int row) const
{
    const int width = m_design.width;
    switch (m_settings.shiftMode) {
    case RapportShift::Rows: return m_settings.mirrorX ? wrap(std::int64_t{row} * m_settings.shift, 2 * width)
                                                       : wrap(std::int64_t{row} * m_settings.shift, width);
    case RapportShift::Brick: return wrap(row, 2) * (width / 2);
    default: return 0;
    }
}

RapportInstance RapportLayout::instance(int column, int row) const
{
    return {column, row,
            {column * m_design.width + rowShift(row), row * m_design.height + columnShift(column)},
            m_settings.mirrorX && wrap(column, 2) == 1, m_settings.mirrorY && wrap(row, 2) == 1};
}

RapportLayout::Hit RapportLayout::locate(Point world) const
{
    if (m_design.isEmpty())
        return {};
    int column = 0;
    int row = 0;
    if (m_settings.shiftMode == RapportShift::Rows || m_settings.shiftMode == RapportShift::Brick) {
        row = floorDiv(world.y, m_design.height);
        column = floorDiv(world.x - rowShift(row), m_design.width);
    } else {
        column = floorDiv(world.x, m_design.width);
        row = floorDiv(world.y - columnShift(column), m_design.height);
    }
    const RapportInstance hit = instance(column, row);
    Point pixel{world.x - hit.origin.x, world.y - hit.origin.y};
    if (hit.mirrorX)
        pixel.x = m_design.width - 1 - pixel.x;
    if (hit.mirrorY)
        pixel.y = m_design.height - 1 - pixel.y;
    return {hit, pixel};
}

std::vector<RapportInstance> RapportLayout::instancesIn(const Rect& world) const
{
    std::vector<RapportInstance> instances;
    const Rect area = world.intersected(m_extent);
    if (area.isEmpty() || m_design.isEmpty())
        return instances;
    // Shifts are smaller than two periods, so this range is wide enough.
    const int firstColumn = floorDiv(area.left(), m_design.width) - 2;
    const int lastColumn = floorDiv(area.right() - 1, m_design.width);
    const int firstRow = floorDiv(area.top(), m_design.height) - 2;
    const int lastRow = floorDiv(area.bottom() - 1, m_design.height);
    for (int row = firstRow; row <= lastRow; ++row) {
        for (int column = firstColumn; column <= lastColumn; ++column) {
            const RapportInstance candidate = instance(column, row);
            const Rect box{candidate.origin.x, candidate.origin.y, m_design.width, m_design.height};
            if (!box.intersected(area).isEmpty())
                instances.push_back(candidate);
        }
    }
    return instances;
}

std::vector<Rect> RapportLayout::project(const Rect& designRegion) const
{
    std::vector<Rect> result;
    const Rect region = designRegion.intersected(Rect::fromSize(m_design));
    if (region.isEmpty())
        return result;
    for (const RapportInstance& copy : instancesIn(m_extent)) {
        const int x = copy.mirrorX ? m_design.width - region.right() : region.x;
        const int y = copy.mirrorY ? m_design.height - region.bottom() : region.y;
        const Rect shown
            = Rect{copy.origin.x + x, copy.origin.y + y, region.width, region.height}.intersected(m_extent);
        if (!shown.isEmpty())
            result.push_back(shown);
    }
    return result;
}

} // namespace loom
