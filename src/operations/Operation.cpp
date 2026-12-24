#include "operations/Operation.h"

#include <algorithm>
#include <cassert>

namespace loom {

void OperationRegistry::add(Operation operation)
{
    assert(!find(operation.id) && operation.run);
    m_operations.push_back(std::move(operation));
}

const Operation* OperationRegistry::find(const std::string& id) const
{
    const auto it
        = std::find_if(m_operations.begin(), m_operations.end(), [&](const Operation& o) { return o.id == id; });
    return it == m_operations.end() ? nullptr : &*it;
}

Result<DocumentState> OperationRegistry::run(const std::string& id, DocumentState state, const ParamSet& parameters,
                                             const OperationContext& context) const
{
    const Operation* operation = find(id);
    if (!operation)
        return Error{ErrorCode::InvalidArgument, "Unknown operation \"" + id + "\"."};
    const Result<ParamSet> valid = validate(operation->parameters, parameters);
    if (!valid)
        return valid.error();
    if (operation->unavailable) {
        if (const std::optional<std::string> reason = operation->unavailable(state))
            return Error{ErrorCode::InvalidArgument, *reason};
    }
    return operation->run(std::move(state), valid.value(), context);
}

std::optional<std::string> activeLayerProblem(const DocumentState& state)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return "The design has no layer to work on.";
    if (state.isLocked(*layer))
        return "The current layer is locked.";
    if (!state.isVisible(*layer))
        return "The current layer is hidden.";
    return std::nullopt;
}

Rect selectionBounds(const DocumentState& state)
{
    if (!state.selection)
        return Rect::fromSize(state.size);
    const MaskGrid& mask = *state.selection;
    Rect bounds;
    for (int ty = 0; ty < mask.rows(); ++ty) {
        for (int tx = 0; tx < mask.columns(); ++tx) {
            const MaskGrid::Tile* tile = mask.tileData({tx, ty});
            if (!tile)
                continue;
            for (int y = 0; y < kTileSize; ++y) {
                const std::uint8_t* row = tile->row(y);
                const auto selected = [](std::uint8_t c) { return c != 0; };
                const std::uint8_t* first = std::find_if(row, row + kTileSize, selected);
                if (first == row + kTileSize)
                    continue;
                const std::uint8_t* last = row + kTileSize - 1;
                while (*last == 0)
                    --last;
                bounds = bounds.united(Rect::fromEdges(tx * kTileSize + static_cast<int>(first - row), ty * kTileSize + y,
                                                       tx * kTileSize + static_cast<int>(last - row) + 1,
                                                       ty * kTileSize + y + 1));
            }
        }
    }
    return bounds.intersected(mask.bounds());
}

Result<DocumentState> filterActiveLayer(DocumentState state, int margin,
                                        const std::function<Status(PixelImage&)>& filter)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return state;

    TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
    const Rect source{target.x - margin, target.y - margin, target.width + 2 * margin, target.height + 2 * margin};
    PixelImage image(source.size());
    grid.readRect(source, image.pixels.data(), source.width);
    if (Status done = filter(image); !done)
        return done.error();
    if (image.size != source.size())
        return Error{ErrorCode::Internal, "The filter changed the image size."};

    // The middle of the filtered image, mixed with the original by coverage.
    const std::ptrdiff_t offset = static_cast<std::ptrdiff_t>(margin) * source.width + margin;
    if (state.selection) {
        std::vector<Rgba8> original(static_cast<std::size_t>(target.width));
        std::vector<std::uint8_t> coverage(original.size());
        for (int y = 0; y < target.height; ++y) {
            const Rect row{target.x, target.y + y, target.width, 1};
            grid.readRect(row, original.data(), target.width);
            state.selection->readRect(row, coverage.data(), target.width);
            Rgba8* out = image.pixels.data() + offset + static_cast<std::ptrdiff_t>(y) * source.width;
            for (std::size_t x = 0; x < original.size(); ++x)
                out[x] = mixColors(original[x], out[x], coverage[x]);
        }
    }
    grid.writeRect(target, image.pixels.data() + offset, source.width);
    return state;
}

} // namespace loom
