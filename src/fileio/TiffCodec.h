#pragma once

#include "core/Result.h"

#include <QImage>

class QIODevice;

namespace loom::tiff {

/// False when LoomPixel was built without libtiff. ImageFile then falls back to
/// Qt's own TIFF plugin, if that is installed.
[[nodiscard]] bool isAvailable();

/// Reads the first image of the file as Format_RGBA8888. Eight-bit RGB and RGBA
/// strips are copied exactly; other layouts go through libtiff's conversion.
[[nodiscard]] Result<QImage> read(QIODevice& device, int maximumDimension);

/// Writes a losslessly compressed RGBA (or, if opaque, RGB) image.
[[nodiscard]] Status write(const QImage& rgba, QIODevice& device);

} // namespace loom::tiff
