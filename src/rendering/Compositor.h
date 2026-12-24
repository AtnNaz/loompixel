#pragma once

#include "document/DocumentState.h"

#include <cstddef>

namespace loom {

/// Blends the visible layers inside `rect` into dst with straight alpha. A
/// pixel covered by a single opaque layer keeps its exact stored value.
/// Blending happens on the sRGB-encoded values. The part of rect outside the
/// canvas becomes transparent.
void compositeStraight(const DocumentState& state, const Rect& rect, Rgba8* dst, std::ptrdiff_t stride);

/// Converts pixels in place from straight to premultiplied alpha.
void premultiply(Rgba8* pixels, std::size_t count);

} // namespace loom
