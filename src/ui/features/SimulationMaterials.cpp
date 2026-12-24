#include "ui/features/SimulationMaterials.h"

#include "database/Database.h"
#include "files/SaveFile.h"
#include "ui/EngineText.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr qint64 kMaxFileSize = 64 * 1024;
constexpr qsizetype kMaxFiles = 1000;
constexpr auto kFormat = "loompixel.simulation-material"_L1;

QString tr(const char* text) { return QCoreApplication::translate("Simulation", text); }

bool isOwnId(const std::string& id) { return !QUuid::fromString(QString::fromStdString(id)).isNull(); }

} // namespace

SimulationMaterials::SimulationMaterials(const QString& directory)
    : m_directory(directory.isEmpty() ? QDir(libraryDirectory()).filePath(u"materials"_s) : directory)
{
    reload();
}

void SimulationMaterials::reload()
{
    m_materials.clear();
    m_problems.clear();
    const QStringList files = QDir(m_directory).entryList({u"*.json"_s}, QDir::Files | QDir::NoSymLinks, QDir::Name);
    for (const QString& name : files.first(std::min(files.size(), kMaxFiles))) {
        QFile file(QDir(m_directory).filePath(name));
        const std::string id = QFileInfo(name).completeBaseName().toStdString();
        const auto problem = [&](const QString& reason) { m_problems.append(name + ": "_L1 + reason); };
        if (!isOwnId(id)) {
            problem(tr("The name of the file is not that of a material."));
            continue;
        }
        if (!file.open(QIODevice::ReadOnly)) {
            problem(file.errorString());
            continue;
        }
        const QByteArray content = file.read(kMaxFileSize + 1);
        if (content.size() > kMaxFileSize) {
            problem(tr("The file is too large."));
            continue;
        }
        Result<simulation::Material> material = fromJson(content, id);
        if (material)
            m_materials.push_back(std::move(material).value());
        else
            problem(engineText(material.error().message));
    }
    std::stable_sort(m_materials.begin(), m_materials.end(), [](const auto& a, const auto& b) {
        return QString::localeAwareCompare(QString::fromStdString(a.name), QString::fromStdString(b.name)) < 0;
    });
}

const simulation::Material* SimulationMaterials::find(const std::string& id) const
{
    for (const auto* list : {&simulation::builtInMaterials(), &m_materials}) {
        const auto found = std::find_if(list->begin(), list->end(), [&](const auto& m) { return m.id == id; });
        if (found != list->end())
            return &*found;
    }
    return nullptr;
}

Result<std::string> SimulationMaterials::add(simulation::Material material)
{
    material.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    if (Status written = write(material); !written)
        return written.error();
    reload();
    return material.id;
}

Status SimulationMaterials::replace(const simulation::Material& material)
{
    if (!isOwnId(material.id))
        return Error{ErrorCode::InvalidArgument, "A built-in material cannot be changed."};
    Status written = write(material);
    reload();
    return written;
}

Status SimulationMaterials::remove(const std::string& id)
{
    if (!isOwnId(id))
        return Error{ErrorCode::InvalidArgument, "A built-in material cannot be deleted."};
    QFile file(pathOf(id));
    if (!file.remove())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    reload();
    return okStatus();
}

QString SimulationMaterials::cleanName(const QString& name) { return name.simplified().left(kMaxNameLength).trimmed(); }

QByteArray SimulationMaterials::toJson(const simulation::Material& material)
{
    QJsonObject parameters;
    const ParamSet values = simulation::toParameters(material);
    for (const auto& [id, value] : values.values())
        parameters.insert(QString::fromStdString(id), std::get<double>(value));
    return QJsonDocument(QJsonObject{{u"format"_s, kFormat},
                                     {u"version"_s, kVersion},
                                     {u"name"_s, QString::fromStdString(material.name)},
                                     {u"parameters"_s, parameters}})
        .toJson();
}

Result<simulation::Material> SimulationMaterials::fromJson(const QByteArray& json, const std::string& id)
{
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    if (object.value("format"_L1).toString() != kFormat)
        return Error{ErrorCode::UnsupportedFormat, "The file does not describe a material."};
    const int version = object.value("version"_L1).toInt();
    if (version < 1)
        return Error{ErrorCode::CorruptData, "The file does not describe a material."};
    if (version > kVersion)
        return Error{ErrorCode::UnsupportedVersion, "The material was saved by a newer version of LoomPixel."};
    const QString name = cleanName(object.value("name"_L1).toString());
    if (name.isEmpty())
        return Error{ErrorCode::CorruptData, "The material has no name."};
    ParamSet values;
    const QJsonObject parameters = object.value("parameters"_L1).toObject();
    for (const ParamSpec& spec : simulation::materialParameters()) {
        const QJsonValue value = parameters.value(QString::fromStdString(spec.id));
        if (value.isUndefined())
            continue; // the default
        if (!value.isDouble())
            return Error{ErrorCode::CorruptData, "A value of the material is not a number."};
        values.set(spec.id, value.toDouble());
    }
    return simulation::materialFrom(values, id, name.toStdString());
}

QString SimulationMaterials::pathOf(const std::string& id) const
{
    return QDir(m_directory).filePath(QString::fromStdString(id) + ".json"_L1);
}

Status SimulationMaterials::write(const simulation::Material& material) const
{
    if (!QDir().mkpath(m_directory))
        return Error{ErrorCode::WriteFailed, "The folder for materials cannot be created."};
    SaveFile file(pathOf(material.id));
    const QByteArray json = toJson(material);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom::ui
