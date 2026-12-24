#pragma once

#include "motifs/MotifLibrary.h"

#include <QString>
#include <QStringList>

class QIODevice;

namespace loom::motif_package {

/// Reader and writer for .loommotif files: several motifs with their details,
/// for passing on. The byte layout is specified in docs/FILE_FORMAT.md; keep the
/// two in step.
inline constexpr int kFormatMajor = 1;
inline constexpr int kFormatMinor = 0;

struct Imported {
    QStringList added;
    int alreadyThere = 0; ///< same id and same pixels
};

/// Replaces the file atomically: an existing package survives a failed export.
[[nodiscard]] Status save(const MotifLibrary& library, const QStringList& ids, const QString& path);

/// Reads the whole package before anything is added, and adds all of it or
/// nothing. Motifs keep their ids, unless the library has other pixels under
/// the same id.
[[nodiscard]] Result<Imported> load(MotifLibrary& library, const QString& path);

/// Untrusted input into checked motifs; the pixels are verified to be readable.
[[nodiscard]] Result<QList<NewMotif>> read(QIODevice& device);

[[nodiscard]] bool isPackagePath(const QString& path);

} // namespace loom::motif_package
