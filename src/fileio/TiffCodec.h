#pragma once

#include "core/Result.h"

#include <QImage>

class QIODevice;

namespace loom::tiff {

/// False when LoomPixel was built without libtiff. ImageFile then falls back to
/// Qt's own TIFF plugin, if that is installed.
[[nodiscard]] bool isAvailable();

struct Decoded {
    QImage image; ///< Format_RGBA8888, or Format_Indexed8 for colour-mapped files
    bool hasDensity = false; ///< the file states a resolution, now set on the image
};

/// Reads the first image of the file, turned upright. Eight-bit RGB, RGBA and
/// colour-mapped strips are copied exactly; other layouts go through libtiff's
/// conversion to 8-bit RGBA.
[[nodiscard]] Result<Decoded> read(QIODevice& device, int maximumDimension);

/// Writes a losslessly compressed RGBA (or, if opaque, RGB) image.
[[nodiscard]] Status write(const QImage& rgba, QIODevice& device);

} // namespace loom::tiff
