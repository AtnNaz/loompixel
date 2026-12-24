#pragma once

#include "operations/Operation.h"
#include "textile/JacquardExporter.h"
#include "tools/Tool.h"

#include <QtPlugin>

#include <memory>

namespace loom {

/// What a plug-in may extend. Valid only during Plugin::initialize().
class PluginHost {
public:
    virtual ~PluginHost() = default;
    /// Adds a command. Its id must start with the plug-in's id and a dot. It then
    /// has a menu entry, a dialog, previews, undo and macro support.
    virtual void addOperation(Operation operation) = 0;
    /// Adds a drawing tool, with the same rule for ids.
    virtual void addTool(ToolDescriptor tool) = 0;
    /// Adds a file format for lift plans, such as an adapter for a particular
    /// loom, with the same rule for ids.
    virtual void addJacquardExporter(std::unique_ptr<JacquardExporter> exporter) = 0;
};

/// Implemented by a plug-in. See docs/PLUGINS.md and examples/plugins.
class Plugin {
public:
    virtual ~Plugin() = default;
    /// Called once, at program start, on the main thread.
    virtual void initialize(PluginHost& host) = 0;
};

/// Raised whenever anything a plug-in can see through these headers changes.
/// A plug-in runs only in a LoomPixel with the same number.
inline constexpr int kPluginApiVersion = 1;

/// Compiler, C++ runtime and build type. Classes and standard containers cross
/// the border between program and plug-in, so these must be identical.
#if defined(_MSC_VER) && defined(_DEBUG)
#define LOOM_PLUGIN_BUILD "msvc-debug"
#elif defined(_MSC_VER)
#define LOOM_PLUGIN_BUILD "msvc-release"
#elif defined(__APPLE__)
#define LOOM_PLUGIN_BUILD "apple-clang-libc++"
#elif defined(__clang__)
#define LOOM_PLUGIN_BUILD "clang"
#else
#define LOOM_PLUGIN_BUILD "gcc"
#endif

} // namespace loom

#define LoomPlugin_iid "org.loompixel.Plugin"
Q_DECLARE_INTERFACE(loom::Plugin, LoomPlugin_iid)
