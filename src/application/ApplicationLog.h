#pragma once

#include <QByteArray>
#include <QString>

namespace loom {

/// Sends LoomPixel and Qt messages to stderr and to a log file. The previous
/// run's file is kept next to it as loompixel.previous.log, and that of the last run
/// that crashed as loompixel.crash.log. Call once, after
/// creating the QCoreApplication.
void installApplicationLog();
/// Empty if the log file could not be created.
[[nodiscard]] QString applicationLogPath();

/// The logs of this run, of the one before and of the last crash in one text, to be
/// handed to whoever looks for a fault. `about` comes first.
[[nodiscard]] QByteArray collectedLogs(const QString& about);

} // namespace loom
