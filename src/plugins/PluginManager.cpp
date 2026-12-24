#include "plugins/PluginManager.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QLibrary>
#include <QPluginLoader>
#include <QStandardPaths>

#include <algorithm>
#include <exception>
#include <set>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

class Collector final : public PluginHost {
public:
    explicit Collector(std::string prefix) : m_prefix(std::move(prefix)) {}

    void addOperation(Operation operation) override
    {
        check(operation.id, static_cast<bool>(operation.run));
        operations.push_back(std::move(operation));
    }
    void addTool(ToolDescriptor tool) override
    {
        check(tool.id, tool.begin || tool.activate);
        tools.push_back(std::move(tool));
    }

    void addJacquardExporter(std::unique_ptr<JacquardExporter> exporter) override
    {
        check(exporter ? exporter->id() : std::string(), exporter != nullptr);
        exporters.push_back(std::move(exporter));
    }

    std::vector<Operation> operations;
    std::vector<ToolDescriptor> tools;
    std::vector<std::unique_ptr<JacquardExporter>> exporters;
    std::string problem;

private:
    void check(const std::string& id, bool callable)
    {
        if (!problem.empty())
            return;
        if (!id.starts_with(m_prefix) || id.size() == m_prefix.size())
            problem = "The plug-in uses the id \"" + id + "\", which does not start with \"" + m_prefix + "\".";
        else if (!m_ids.insert(id).second)
            problem = "The plug-in uses the id \"" + id + "\" twice.";
        else if (!callable)
            problem = "\"" + id + "\" of the plug-in has no function.";
    }

    std::string m_prefix;
    std::set<std::string> m_ids;
};

bool isValidId(const QString& id)
{
    return !id.isEmpty() && id.size() <= 40 && std::all_of(id.begin(), id.end(), [](QChar c) {
        return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-';
    });
}

} // namespace

PluginManager::PluginManager() = default;
PluginManager::~PluginManager() = default; // QPluginLoader does not unload on destruction

QString PluginManager::defaultDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + u"/plugins"_s;
}

PluginDescription PluginManager::describe(const QString& path)
{
    PluginDescription d;
    d.path = path;
    d.name = QFileInfo(path).fileName();
    const QJsonObject file = QPluginLoader(path).metaData();
    if (file[u"IID"_s].toString() != QLatin1StringView(LoomPlugin_iid)) {
        d.problem = u"This file is not a LoomPixel plug-in for this operating system."_s;
        return d;
    }
    const QJsonObject data = file[u"MetaData"_s].toObject();
    d.id = data[u"id"_s].toString();
    if (const QString name = data[u"name"_s].toString(); !name.isEmpty())
        d.name = name;
    d.version = data[u"version"_s].toString();
    d.author = data[u"author"_s].toString();
    d.description = data[u"description"_s].toString();
    d.build = data[u"build"_s].toString();
    d.apiVersion = data[u"apiVersion"_s].toInt();
    if (!isValidId(d.id))
        d.problem = u"The plug-in has no valid id."_s;
    else if (d.apiVersion != kPluginApiVersion)
        d.problem = u"The plug-in was made for plug-in interface %1; this LoomPixel has %2."_s.arg(d.apiVersion).arg(kPluginApiVersion);
    else if (d.build != QLatin1StringView(LOOM_PLUGIN_BUILD))
        d.problem = u"The plug-in was built with \"%1\"; this LoomPixel needs \"%2\"."_s.arg(d.build, QLatin1StringView(LOOM_PLUGIN_BUILD));
    return d;
}

QList<PluginDescription> PluginManager::scan(const QString& directory)
{
    QList<PluginDescription> found;
    for (const QFileInfo& file : QDir(directory).entryInfoList(QDir::Files, QDir::Name)) {
        if (QLibrary::isLibrary(file.filePath()))
            found << describe(file.filePath());
    }
    return found;
}

Result<PluginManager::Loaded> PluginManager::load(const PluginDescription& description)
{
    // Read again: the file may have changed since it was listed.
    const PluginDescription current = describe(description.path);
    if (!current.problem.isEmpty())
        return Error{ErrorCode::UnsupportedVersion, current.problem.toStdString()};
    if (current.id != description.id)
        return Error{ErrorCode::InvalidArgument, "The plug-in file was replaced by another one."};

    auto loader = std::make_unique<QPluginLoader>(description.path);
    auto* plugin = qobject_cast<Plugin*>(loader->instance());
    if (!plugin)
        return Error{ErrorCode::ReadFailed, "The plug-in could not be loaded: " + loader->errorString().toStdString()};
    // From here on its code is in the process and has to stay there.
    m_loaders.push_back(std::move(loader));

    Collector collector(current.id.toStdString() + ".");
    try {
        plugin->initialize(collector);
    } catch (const std::exception& e) {
        return Error{ErrorCode::Internal, std::string("The plug-in failed to start: ") + e.what()};
    } catch (...) {
        return Error{ErrorCode::Internal, "The plug-in failed to start."};
    }
    if (!collector.problem.empty())
        return Error{ErrorCode::InvalidArgument, collector.problem};
    return Loaded{current, std::move(collector.operations), std::move(collector.tools),
                  std::move(collector.exporters)};
}

} // namespace loom
