#pragma once

#include "colorways/LibraryPalette.h"
#include "core/Result.h"

#include <QByteArray>
#include <QString>

#include <optional>
#include <string>

namespace loom {

enum class PaletteFormat {
    Gpl,  ///< GIMP palette
    Ase,  ///< Adobe Swatch Exchange
    Act,  ///< Adobe Color Table
    Csv,  ///< code, name and hex value, with supplier and notes if there are any
    Json, ///< everything LoomPixel knows
};

[[nodiscard]] std::optional<PaletteFormat> paletteFormatFromPath(const QString& path);

/// Reads untrusted data. Anything that does not follow the format is refused
/// with a message that says where. `fallbackName` is used by formats that do not
/// store a name.
[[nodiscard]] Result<LibraryPalette> parsePalette(const QByteArray& data, PaletteFormat format,
                                                  const QString& fallbackName);
/// Fails when the format cannot hold the colours: too many of them, or
/// semi-transparent ones.
[[nodiscard]] Result<QByteArray> formatPalette(const LibraryPalette& palette, PaletteFormat format);
/// What formatPalette() leaves out, as a sentence for the user; empty if nothing.
[[nodiscard]] std::string lossOnExport(const LibraryPalette& palette, PaletteFormat format);

[[nodiscard]] Result<LibraryPalette> readPaletteFile(const QString& path);
/// An existing file survives a failure.
[[nodiscard]] Status writePaletteFile(const LibraryPalette& palette, const QString& path, PaletteFormat format);

} // namespace loom
