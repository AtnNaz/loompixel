#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"

#include <QString>
#include <QStringList>

class QIODevice;

namespace loom {

/// Reader and writer for .loompixel projects. The byte layout is specified in
/// docs/FILE_FORMAT.md; keep the two in step.
namespace project {

inline constexpr int kFormatMajor = 1;
inline constexpr int kFormatMinor = 0;

struct Loaded {
    DocumentState state;
    /// Problems that did not prevent loading, ready to be shown to the user.
    QStringList warnings;
};

[[nodiscard]] Status write(const DocumentState& state, QIODevice& device);
[[nodiscard]] Result<Loaded> read(QIODevice& device);

/// Replaces the file atomically: an existing project survives a failed save.
[[nodiscard]] Status save(const DocumentState& state, const QString& path);
[[nodiscard]] Result<Loaded> load(const QString& path);

} // namespace project
} // namespace loom
