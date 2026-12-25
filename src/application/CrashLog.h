#pragma once

#include <QString>

namespace loom {

/// From now on, a crash writes its cause and the chain of calls to the end of this
/// file, which nothing else may write to at that time, as addresses within the program and its libraries. scripts/symbolize.py turns
/// those of a Windows build into names of functions. The system goes on as it would
/// have done, with its own report.
void installCrashLog(const QString& path);

/// Writes a report with this cause, unless there is one already. For whoever ends the
/// program because it cannot go on.
void reportCrash(const char* cause);

/// The first words of such a report.
inline constexpr const char* kCrashMark = "CRASH: ";

} // namespace loom
