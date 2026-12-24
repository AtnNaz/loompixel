#pragma once

#include "plugins/Plugin.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

class QPluginLoader;

namespace loom {

struct PluginDescription {
    QString path;
    QString id; ///< short id such as "scanlines"
    QString name;
    QString version;
    QString author;
    QString description;
    QString build;      ///< LOOM_PLUGIN_BUILD of the file
    int apiVersion = 0;
    QString problem; ///< why it cannot be loaded; empty when it can
};

/// Finds, checks and loads plug-ins.
///
/// A plug-in is native code with all rights of the program. Therefore nothing is
/// loaded that the user has not enabled, and everything that can be checked is
/// read from the file's metadata without running its code. Results of plug-in
/// operations pass the same checks as all others (Document::apply), so they
/// cannot leave a design in an inconsistent state.
class PluginManager {
public:
    PluginManager();
    ~PluginManager();
    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    /// "plugins" in the application's data folder.
    [[nodiscard]] static QString defaultDirectory();
    /// Describes every library in the folder, without running any of them.
    [[nodiscard]] static QList<PluginDescription> scan(const QString& directory);
    /// Reads the metadata of one file.
    [[nodiscard]] static PluginDescription describe(const QString& path);

    struct Loaded {
        PluginDescription description;
        std::vector<Operation> operations;
        std::vector<ToolDescriptor> tools;
        std::vector<std::unique_ptr<JacquardExporter>> exporters;
    };
    /// Runs the plug-in's initialize(). Fails if it is not compatible, throws, or
    /// uses ids that are not its own. The library stays loaded until the program
    /// ends, because operations refer to its code.
    [[nodiscard]] Result<Loaded> load(const PluginDescription& description);

private:
    std::vector<std::unique_ptr<QPluginLoader>> m_loaders;
};

} // namespace loom
