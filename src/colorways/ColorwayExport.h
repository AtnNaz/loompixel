#pragma once

#include "colorways/Colorway.h"

#include <QImage>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

namespace loom {

/// Pictures of a design in several colourways. The design itself is not changed,
/// and a selection plays no part: every picture shows the whole design.
struct ColorwayExport {
    DocumentState state;
    std::vector<std::uint64_t> colorways; ///< ids, in the order wanted
    bool includeOriginal = true;
    QString originalName; ///< caption and part of the file name
    QString directory;
    QString baseName; ///< start of every file name
    bool images = true; ///< a PNG file in full size for each colourway
    bool contactSheet = true;
    QString contactSheetName; ///< part of the file name
    int thumbnailSize = 400;  ///< longer side in the contact sheet, 64..2000
};

/// The full paths exportColorways() will write: pictures first, then the sheet.
/// Characters that Windows does not allow are replaced, and names are unique.
[[nodiscard]] QStringList colorwayFiles(const ColorwayExport& request);

/// Every colourway as a captioned thumbnail on white.
[[nodiscard]] Result<QImage> colorwayContactSheet(const ColorwayExport& request);

/// Blocks until all files are written; call it on a worker thread. Files that
/// were complete before an error or cancelling stay.
[[nodiscard]] Status exportColorways(const ColorwayExport& request, const OperationContext& context = {});

} // namespace loom
