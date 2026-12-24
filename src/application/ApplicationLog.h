#pragma once

#include <QString>

namespace loom {

/// Sends LoomPixel and Qt messages to stderr and to a log file. The previous
/// run's file is kept next to it as loompixel.previous.log. Call once, after
/// creating the QCoreApplication.
void installApplicationLog();
/// Empty if the log file could not be created.
[[nodiscard]] QString applicationLogPath();

} // namespace loom
