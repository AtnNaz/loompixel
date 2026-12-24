#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"

#include <QImage>
#include <QString>
#include <QStringList>

#include <optional>

namespace loom {

enum class ImageFormat { Png, Jpeg, Bmp, Tiff };

[[nodiscard]] std::optional<ImageFormat> imageFormatFromPath(const QString& path);
/// False for formats this build cannot read and write.
[[nodiscard]] bool isImageFormatAvailable(ImageFormat format);
[[nodiscard]] constexpr bool supportsTransparency(ImageFormat format)
{
    return format == ImageFormat::Png || format == ImageFormat::Tiff;
}

/// Makes a one-layer design from an image file, with 8 bits per channel. Pixel values
/// are taken as they are, unless the file has an RGB profile other than sRGB: then
/// they are converted, so that the colours look as they were meant. Profiles for grey
/// and CMYK images are ignored.
/// Indexed images bring their colour table along as the palette.
[[nodiscard]] Result<DocumentState> importImage(const QString& path);

struct ExportOptions {
    ImageFormat format = ImageFormat::Png;
    int jpegQuality = 95;
    /// Placed under transparent pixels in formats without transparency.
    Rgba8 background = kWhite;
};

/// Writes the flattened design. An existing file survives a failed export.
[[nodiscard]] Status exportImage(const DocumentState& state, const QString& path, const ExportOptions& options);

/// The visible layers merged into one straight-alpha RGBA image.
[[nodiscard]] Result<QImage> flattenToImage(const DocumentState& state);

} // namespace loom
