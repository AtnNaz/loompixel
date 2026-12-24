#pragma once

#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "raster/PixelImage.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace loom::image {

/// Counts finished pieces of work from any thread and reports them as a part
/// of the whole operation.
class Progress {
public:
    Progress(const OperationContext& context, std::size_t steps, double from = 0.0, double to = 1.0)
        : m_context(context), m_steps(steps), m_from(from), m_to(to)
    {
    }
    /// False when the operation has been cancelled.
    [[nodiscard]] bool goOn() const { return !m_context.isCancelled(); }
    void step()
    {
        const auto done = static_cast<double>(++m_done);
        m_context.report(m_from + (m_to - m_from) * done / static_cast<double>(m_steps));
    }

private:
    const OperationContext& m_context;
    std::size_t m_steps;
    double m_from;
    double m_to;
    std::atomic<std::size_t> m_done{0};
};

struct Block {
    Rect source; ///< canvas area of the buffer, with the margin
    Rect inside; ///< part of the buffer that lies on the canvas, in buffer coordinates
};

/// Changes the buffer in place. Only the part without the margin is used. The
/// result for a pixel may depend on pixels up to `margin` away and nothing else;
/// then it does not matter how the canvas is divided. Beyond the canvas the
/// buffer repeats the edge pixels, because transparent ones would leak in.
using BlockFilter = std::function<void(PixelImage&, const Block&)>;

enum class Coverage {
    Mix,   ///< mix in by the selection's coverage
    Binary ///< replace every selected pixel; for steps before the last
};

/// What filterActiveLayer() does, in parallel and in blocks: one buffer for a
/// whole canvas of 32768 x 32768 would take 4 GB. The filter reads `input`; its
/// result is mixed over `base`, which has the same size and is usually the same
/// grid. Unchanged tiles stay shared, and tiles of one colour become shared.
[[nodiscard]] Result<TileGrid> filterGrid(const TileGrid& base, const TileGrid& input, const MaskGrid* selection,
                                          const Rect& target, int margin, const BlockFilter& filter,
                                          const OperationContext& context, Coverage coverage = Coverage::Mix,
                                          double progressFrom = 0.0, double progressTo = 1.0);

/// filterGrid() for the selected part of the active layer.
[[nodiscard]] Result<DocumentState> filterLayer(DocumentState state, int margin, const BlockFilter& filter,
                                                const OperationContext& context);

/// The same filter up to `maximumPasses` times in a row. It ends early when a
/// pass changes nothing or `finished`, asked after each pass, says so. Soft
/// selection edges are mixed once, at the end.
[[nodiscard]] Result<DocumentState> repeatLayerFilter(DocumentState state, int margin, const BlockFilter& filter,
                                                      int maximumPasses, const std::function<bool()>& finished,
                                                      const OperationContext& context);

/// Replaces every colour by map(colour). Fully transparent pixels stay as they
/// are. Tiles that occur several times are computed once and stay shared.
using ColorMap = std::function<Rgba8(Rgba8)>;
[[nodiscard]] Result<DocumentState> mapLayerColors(DocumentState state, const ColorMap& map,
                                                   const OperationContext& context);

/// Number of selected, not fully transparent pixels per value.
struct Histograms {
    using Channel = std::array<std::uint64_t, 256>;
    Channel red{};
    Channel green{};
    Channel blue{};
    Channel grey{};
    std::uint64_t pixels = 0;
};
[[nodiscard]] Result<Histograms> layerHistograms(const DocumentState& state, const OperationContext& context,
                                                 double progressTo);

/// Puts a new layer directly above the active one and makes it active.
[[nodiscard]] Result<DocumentState> withNewLayer(DocumentState state, std::string name, TileGrid pixels);
/// Why withNewLayer() cannot work on this design, or nothing.
[[nodiscard]] std::optional<std::string> newLayerProblem(const DocumentState& state);

/// Brightness as the eye weighs it (Rec. 601). Grey pixels keep their value.
[[nodiscard]] constexpr int greyOf(Rgba8 c) { return (c.r * 299 + c.g * 587 + c.b * 114 + 500) / 1000; }

/// The colour as one number, equal for all fully transparent pixels.
[[nodiscard]] constexpr std::uint32_t packed(Rgba8 c)
{
    return c.a == 0 ? 0U
                    : (std::uint32_t{c.a} << 24U) | (std::uint32_t{c.r} << 16U) | (std::uint32_t{c.g} << 8U)
            | std::uint32_t{c.b};
}
[[nodiscard]] constexpr Rgba8 unpacked(std::uint32_t v)
{
    return {static_cast<std::uint8_t>(v >> 16U), static_cast<std::uint8_t>(v >> 8U), static_cast<std::uint8_t>(v),
            static_cast<std::uint8_t>(v >> 24U)};
}

[[nodiscard]] constexpr std::uint8_t toByte(double value)
{
    return value <= 0.0 ? std::uint8_t{0} : value >= 255.0 ? std::uint8_t{255} : static_cast<std::uint8_t>(value + 0.5);
}

} // namespace loom::image
