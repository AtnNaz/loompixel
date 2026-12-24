#include "curves/RegionPainter.h"

#include "curves/TilePaint.h"

#include <cstdint>
#include <utility>

namespace loom::drawing {
namespace {

constexpr std::int64_t kLargestLiveArea = 4'000'000; ///< pixels

} // namespace

RegionPainter::RegionPainter(const ToolContext& context, std::string name)
    : m_context(context), m_name(std::move(name)), m_map(context.document.state())
{
}

bool RegionPainter::canDraw(const ToolContext& context) { return beginLayerEdit(context, {}) != nullptr; }

bool RegionPainter::show(const SpanRegion& region)
{
    m_edit.reset(); // restores the pixels of the previous region
    m_edit = beginLayerEdit(m_context, m_name);
    if (!m_edit || region.area() > kLargestLiveArea)
        return false;
    region.forEach([&](int y, int x0, int x1) { m_edit->fillSpan(y, x0, x1, m_context.color); });
    m_edit->flush();
    return true;
}

void RegionPainter::commit(const SpanRegion& region)
{
    if (region.isEmpty()) {
        cancel();
        return;
    }
    if (show(region)) {
        m_edit->commit();
        m_edit.reset();
        return;
    }
    if (!m_edit)
        return; // the layer cannot be drawn on any more; the user has been told
    m_edit.reset();
    Document& document = m_context.document;
    DocumentState next = document.snapshot();
    const LayerId layer = next.activeLayer;
    paintRegion(next, layer, m_map.wraps() ? m_map.toCanvas(region) : region,
                {m_context.color, nullptr, document.protectedColors()});
    document.apply(std::move(next), m_name);
}

void RegionPainter::cancel() { m_edit.reset(); }

} // namespace loom::drawing
