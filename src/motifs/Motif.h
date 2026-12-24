#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "raster/PixelImage.h"

#include <QByteArray>
#include <QString>

namespace loom {

/// Cuts a motif out of the active layer: the box around the selection, or the
/// layer trimmed to its visible pixels when nothing is selected. Unselected
/// pixels become transparent; soft selection edges reduce the opacity.
[[nodiscard]] Result<PixelImage> motifFromDesign(const DocumentState& state);

/// PNG with straight alpha; every pixel comes back exactly.
[[nodiscard]] Result<QByteArray> encodeMotifPng(const PixelImage& image);
/// For untrusted data: checks the size before decoding.
[[nodiscard]] Result<PixelImage> decodeMotifPng(const QByteArray& png);

/// Whether the text is a UUID in the one form the library uses (lower case, no
/// braces). Ids become file names, so nothing else may pass.
[[nodiscard]] bool isMotifId(const QString& text);

/// One line without control characters or surrounding spaces, at most `length`
/// characters.
[[nodiscard]] QString cleanMotifText(const QString& text, qsizetype length);
inline constexpr qsizetype kMaxMotifNameLength = 200;

} // namespace loom
