#include "document/DocumentState.h"

#include <algorithm>

namespace loom {

const Layer* DocumentState::findLayer(LayerId id) const
{
    const auto it = std::find_if(layers.begin(), layers.end(), [id](const Layer& l) { return l.id == id; });
    return it == layers.end() ? nullptr : &*it;
}

Layer* DocumentState::findLayer(LayerId id)
{
    return const_cast<Layer*>(std::as_const(*this).findLayer(id));
}

LayerId DocumentState::nextLayerId() const
{
    LayerId highest = 0;
    for (const Layer& layer : layers)
        highest = std::max(highest, layer.id);
    return highest + 1;
}

DocumentState DocumentState::create(Size size, Rgba8 background)
{
    DocumentState state;
    state.size = size;
    state.palette = Palette::defaultPalette();

    Layer layer;
    layer.id = 1;
    layer.name = background == kTransparent ? "Layer 1" : "Background";
    layer.pixels = TileGrid(size);
    layer.pixels.fill(background);
    state.layers.push_back(std::move(layer));
    state.activeLayer = 1;
    return state;
}

} // namespace loom
