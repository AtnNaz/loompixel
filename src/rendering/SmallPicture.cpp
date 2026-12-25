#include "rendering/SmallPicture.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace loom {

Result<PixelImage> smallPicture(const DocumentState& state, Size bounds, const OperationContext& context)
{
    const Size full = state.size;
    if (full.isEmpty() || bounds.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The design is empty."};
    const double scale = std::min({1.0, static_cast<double>(bounds.width) / full.width, static_cast<double>(bounds.height) / full.height});
    const Size size{std::clamp(static_cast<int>(std::lround(full.width * scale)), 1, full.width),
                    std::clamp(static_cast<int>(std::lround(full.height * scale)), 1, full.height)};
    // The first pixel of the design that belongs to a pixel of the picture.
    const auto start = [](int index, int from, int to) { return static_cast<int>(static_cast<std::int64_t>(index) * from / to); };

    PixelImage picture(size);
    std::atomic<bool> isCancelled{false};
    parallelFor(static_cast<std::size_t>(size.height), [&](std::size_t line) {
        if (isCancelled || context.isCancelled()) {
            isCancelled = true;
            return;
        }
        const int y = static_cast<int>(line);
        const int top = start(y, full.height, size.height);
        const int bottom = start(y + 1, full.height, size.height);
        std::vector<Rgba8> row(static_cast<std::size_t>(full.width));
        std::vector<std::array<std::uint64_t, 4>> sums(static_cast<std::size_t>(size.width));
        for (int sourceY = top; sourceY < bottom; ++sourceY) {
            compositeStraight(state, {0, sourceY, full.width, 1}, row.data(), full.width);
            for (int x = 0; x < size.width; ++x) {
                std::array<std::uint64_t, 4>& sum = sums[static_cast<std::size_t>(x)];
                for (int sourceX = start(x, full.width, size.width); sourceX < start(x + 1, full.width, size.width); ++sourceX) {
                    const Rgba8 color = row[static_cast<std::size_t>(sourceX)];
                    sum[0] += std::uint64_t{color.r} * color.a;
                    sum[1] += std::uint64_t{color.g} * color.a;
                    sum[2] += std::uint64_t{color.b} * color.a;
                    sum[3] += color.a;
                }
            }
        }
        Rgba8* const out = picture.row(y);
        for (int x = 0; x < size.width; ++x) {
            const std::array<std::uint64_t, 4>& sum = sums[static_cast<std::size_t>(x)];
            const std::uint64_t alpha = sum[3];
            const std::uint64_t area = static_cast<std::uint64_t>(bottom - top)
                * static_cast<std::uint64_t>(start(x + 1, full.width, size.width) - start(x, full.width, size.width));
            const auto mean = [alpha](std::uint64_t value) { return static_cast<std::uint8_t>(alpha == 0 ? 0 : (value + alpha / 2) / alpha); };
            out[x] = {mean(sum[0]), mean(sum[1]), mean(sum[2]), static_cast<std::uint8_t>((alpha + area / 2) / area)};
        }
    });
    if (isCancelled)
        return cancelledError();
    return picture;
}

} // namespace loom
