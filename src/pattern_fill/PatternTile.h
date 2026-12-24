#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "raster/PixelImage.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace loom {

inline constexpr int kMaxPatternSide = 2048;
inline constexpr std::int64_t kMaxPatternPixels = std::int64_t{1024} * 1024;

/// Writes a pattern as one line of text, so that it can be an operation
/// parameter and is stored in macros:
///
///     LP1;<width>x<height>;<palette>;<runs>
///
/// The palette is a comma-separated list of RRGGBBAA. The runs are base64 and
/// decode to pairs of a colour and a length minus one; the length is a base-128
/// number, low digits first. A colour is one byte, its place in the palette, or
/// with an empty palette (more than 256 colours) four bytes R, G, B, A.
/// Fails for an empty or too large pattern.
[[nodiscard]] Result<std::string> encodePattern(const PixelImage& pattern);

/// Accepts exactly what encodePattern() writes; safe with untrusted text.
[[nodiscard]] Result<PixelImage> decodePattern(std::string_view text);

/// The visible design inside the selection's bounding box, or the whole design
/// without a selection. Pixels that are less than half selected are transparent.
[[nodiscard]] Result<PixelImage> patternFromDesign(const DocumentState& state);

} // namespace loom
