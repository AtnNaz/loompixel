#pragma once

#include "brushes/DrawingTools.h"
#include "document/Document.h"
#include "tools/Tool.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

/// Runs the drawing tools without a window.
namespace loom::test {

inline constexpr Rgba8 kInk{200, 10, 20, 255};

inline PointerSample at(double x, double y)
{
    PointerSample sample;
    sample.position = {x + 0.5, y + 0.5};
    return sample;
}

class Toolbox {
public:
    explicit Toolbox(DocumentState state) : document(std::move(state)) { registerDrawingTools(m_registry); }
    Toolbox(int width, int height) : Toolbox(DocumentState::create({width, height}, kWhite)) {}

    /// Null when the tool refuses. `options` replaces single defaults.
    std::unique_ptr<ToolInteraction> begin(const std::string& id, const PointerSample& start, const ParamSet& options = {})
    {
        const ToolDescriptor* tool = m_registry.find(id);
        Result<ParamSet> valid = validate(tool->options, options);
        EXPECT_TRUE(valid.ok()) << id;
        ToolContext context{document, color, tip, valid.value(), motif, pattern, 1.0, {}, {}, {}};
        context.refused = [this](ToolRefusal reason) { refusal = reason; };
        return tool->begin(context, start);
    }
    /// Presses at the first point, drags through the others and lets go.
    void drag(const std::string& id, const std::vector<PointerSample>& samples, const ParamSet& options = {})
    {
        const auto interaction = begin(id, samples.front(), options);
        ASSERT_TRUE(interaction);
        for (std::size_t i = 1; i < samples.size(); ++i)
            interaction->dragged(samples[i]);
        EXPECT_TRUE(interaction->released(samples.back()));
        interaction->finish();
        EXPECT_FALSE(document.isEditing());
    }

    [[nodiscard]] Rgba8 pixel(int x, int y) const { return document.activeLayer()->pixels.pixel(x, y); }
    /// One text line per row: '#' ink, '.' background, '?' any other colour.
    [[nodiscard]] std::vector<std::string> picture(Rgba8 background = kWhite) const
    {
        std::vector<std::string> rows;
        for (int y = 0; y < document.size().height; ++y) {
            std::string row;
            for (int x = 0; x < document.size().width; ++x) {
                const Rgba8 c = pixel(x, y);
                row += c == kInk ? '#' : c == background ? '.' : '?';
            }
            rows.push_back(row);
        }
        return rows;
    }
    [[nodiscard]] int inked() const
    {
        int count = 0;
        for (const std::string& row : picture())
            count += static_cast<int>(std::count(row.begin(), row.end(), '#'));
        return count;
    }
    [[nodiscard]] std::size_t colorCount() const
    {
        std::set<std::tuple<int, int, int, int>> colors;
        for (int y = 0; y < document.size().height; ++y) {
            for (int x = 0; x < document.size().width; ++x) {
                const Rgba8 c = pixel(x, y);
                colors.insert({c.r, c.g, c.b, c.a});
            }
        }
        return colors.size();
    }

    Document document;
    Rgba8 color = kInk;
    BrushTip tip;
    PixelImagePtr motif;
    PixelImagePtr pattern;
    std::optional<ToolRefusal> refusal;

private:
    ToolRegistry m_registry;
};

inline std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

using Picture = std::vector<std::string>;

} // namespace loom::test
