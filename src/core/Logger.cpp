#include "core/Logger.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace loom::log {
namespace {

std::mutex g_mutex;
Sink g_sink;
std::atomic<Level> g_minimum{Level::Info};

const char* levelName(Level level)
{
    switch (level) {
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO ";
    case Level::Warning: return "WARN ";
    case Level::Error: return "ERROR";
    }
    return "?";
}

std::string timestampUtc()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t seconds = system_clock::to_time_t(now);
    const auto millis = static_cast<int>(duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    char date[32];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &utc);
    char out[48];
    std::snprintf(out, sizeof out, "%s.%03dZ", date, millis);
    return out;
}

} // namespace

void setSink(Sink sink)
{
    const std::lock_guard lock(g_mutex);
    g_sink = std::move(sink);
}

void setMinimumLevel(Level level) { g_minimum = level; }

void write(Level level, std::string_view category, std::string_view message)
{
    if (level < g_minimum.load(std::memory_order_relaxed))
        return;
    std::string line = timestampUtc();
    line.append(" ").append(levelName(level)).append(" [").append(category).append("] ").append(message);

    const std::lock_guard lock(g_mutex);
    if (g_sink)
        g_sink(level, line);
    else
        std::fprintf(stderr, "%s\n", line.c_str());
}

} // namespace loom::log
