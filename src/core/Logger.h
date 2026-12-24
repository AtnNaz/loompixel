#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace loom::log {

enum class Level { Debug, Info, Warning, Error };

using Sink = std::function<void(Level, std::string_view line)>;

/// Replaces the default stderr sink. Passing an empty function restores it.
/// Sinks are called under a lock, one line at a time, from any thread.
void setSink(Sink sink);
void setMinimumLevel(Level level);

void write(Level level, std::string_view category, std::string_view message);

inline void debug(std::string_view category, std::string_view message) { write(Level::Debug, category, message); }
inline void info(std::string_view category, std::string_view message) { write(Level::Info, category, message); }
inline void warning(std::string_view category, std::string_view message) { write(Level::Warning, category, message); }
inline void error(std::string_view category, std::string_view message) { write(Level::Error, category, message); }

} // namespace loom::log
