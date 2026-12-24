#pragma once

#include "core/Result.h"
#include "macros/Macro.h"

#include <QByteArray>
#include <QString>

namespace loom {

/// Reader and writer for .loommacro files. The format is specified in
/// docs/FILE_FORMAT.md; keep the two in step.
namespace macro_file {

inline constexpr int kVersion = 1;
inline constexpr qint64 kMaxFileSize = qint64{64} * 1024 * 1024; ///< steps may contain motifs
inline constexpr int kMaxSteps = 1000;
inline constexpr int kMaxNameLength = 200;
inline constexpr int kMaxDescriptionLength = 10000;

/// Fails for a macro that parse() would refuse.
[[nodiscard]] Result<QByteArray> serialize(const Macro& macro);
/// Strict: anything that is missing, unknown or of the wrong type is an error.
[[nodiscard]] Result<Macro> parse(const QByteArray& json);

/// An existing file survives a failed write.
[[nodiscard]] Status write(const Macro& macro, const QString& path);
[[nodiscard]] Status writeBytes(const QByteArray& json, const QString& path);
[[nodiscard]] Result<Macro> read(const QString& path);

/// `name` without line breaks, trimmed and cut to the greatest length.
[[nodiscard]] QString cleanName(const QString& name);

} // namespace macro_file
} // namespace loom
