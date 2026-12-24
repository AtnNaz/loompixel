#include "textile/TextileLibrary.h"

#include "database/Database.h"
#include "files/SaveFile.h"
#include "textile/TextileJson.h"
#include "textile/YarnFiles.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr qint64 kMaxFileSize = 8 * 1024 * 1024;
constexpr QLatin1StringView kWeaves{"weaves"};
constexpr QLatin1StringView kMachines{"machines"};
constexpr QLatin1StringView kHarnesses{"harnesses"};
constexpr QLatin1StringView kYarns{"yarns"};
constexpr QLatin1StringView kYarnFormat{"loompixel-yarn"};
constexpr QLatin1StringView kWeaveFormat{"loompixel-weave"};
constexpr QLatin1StringView kMachineFormat{"loompixel-machine"};
constexpr QLatin1StringView kHarnessFormat{"loompixel-harness"};

QDir folder(QLatin1StringView name)
{
    QDir directory(libraryDirectory());
    directory.mkpath(name);
    return QDir(directory.filePath(name));
}

template <typename Visit>
void readFolder(QLatin1StringView name, QLatin1StringView format, const Visit& visit)
{
    const QDir directory = folder(name);
    for (const QString& entry : directory.entryList({u"*.json"_s}, QDir::Files)) {
        QFile file(directory.filePath(entry));
        if (file.size() <= kMaxFileSize && file.open(QIODevice::ReadOnly)) {
            const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
            if (root["format"_L1].toString() == format && root["version"_L1].toInt() == 1 && visit(entry, root))
                continue;
        }
        qWarning("The library file %s cannot be used.", qUtf8Printable(entry));
    }
}

Status write(QLatin1StringView name, QLatin1StringView format, const QString& fileName, QJsonObject root)
{
    root.insert("format"_L1, format);
    root.insert("version"_L1, 1);
    SaveFile file(folder(name).filePath(
        fileName.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) + u".json"_s : fileName));
    const QByteArray data = QJsonDocument(root).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        return Error{ErrorCode::WriteFailed, "The library folder may be full or write-protected."};
    return okStatus();
}

Status remove(QLatin1StringView name, const QString& fileName)
{
    const QDir directory = folder(name);
    if (!directory.exists(fileName) || QFile::remove(directory.filePath(fileName)))
        return okStatus();
    return Error{ErrorCode::WriteFailed, "The library folder may be full or write-protected."};
}

bool validName(const QString& name)
{
    const qsizetype bytes = name.toUtf8().size();
    return bytes > 0 && bytes <= static_cast<qsizetype>(TextileData::kMaxNameLength);
}

} // namespace

QList<LibraryWeave> loadWeaves()
{
    QList<LibraryWeave> list;
    readFolder(kWeaves, kWeaveFormat, [&](const QString& file, const QJsonObject& root) {
        const QString name = root["name"_L1].toString();
        Result<Weave> weave = Weave::fromText(root["draft"_L1].toString().toStdString());
        if (!validName(name) || !weave || weave.value().ends() > TextileData::kMaxWeaveThreads
            || weave.value().picks() > TextileData::kMaxWeaveThreads)
            return false;
        list.append({file, name, std::move(weave).value()});
        return true;
    });
    std::sort(list.begin(), list.end(),
              [](const LibraryWeave& a, const LibraryWeave& b) { return a.name.localeAwareCompare(b.name) < 0; });
    return list;
}

QList<LibraryMachine> loadMachines()
{
    QList<LibraryMachine> list;
    readFolder(kMachines, kMachineFormat, [&](const QString& file, const QJsonObject& root) {
        Result<MachineProfile> profile = machineFromJson(root["machine"_L1].toObject());
        if (!profile || profile.value().name.empty())
            return false;
        list.append({file, std::move(profile).value()});
        return true;
    });
    std::sort(list.begin(), list.end(), [](const LibraryMachine& a, const LibraryMachine& b) {
        return QString::fromStdString(a.profile.name).localeAwareCompare(QString::fromStdString(b.profile.name)) < 0;
    });
    return list;
}

QList<LibraryHarness> loadHarnesses()
{
    QList<LibraryHarness> list;
    readFolder(kHarnesses, kHarnessFormat, [&](const QString& file, const QJsonObject& root) {
        Result<HarnessPlan> plan = harnessFromJson(root["harness"_L1].toObject());
        if (!plan || plan.value().name.empty())
            return false;
        list.append({file, std::move(plan).value()});
        return true;
    });
    std::sort(list.begin(), list.end(), [](const LibraryHarness& a, const LibraryHarness& b) {
        return QString::fromStdString(a.plan.name).localeAwareCompare(QString::fromStdString(b.plan.name)) < 0;
    });
    return list;
}

QList<LibraryYarn> loadYarns()
{
    QList<LibraryYarn> list;
    readFolder(kYarns, kYarnFormat, [&](const QString& file, const QJsonObject& root) {
        Result<YarnSample> yarn = yarnFromJson(root["yarn"_L1].toObject());
        if (!yarn)
            return false;
        list.append({file, std::move(yarn).value()});
        return true;
    });
    std::sort(list.begin(), list.end(), [](const LibraryYarn& a, const LibraryYarn& b) {
        return QString::fromStdString(a.yarn.name).localeAwareCompare(QString::fromStdString(b.yarn.name)) < 0;
    });
    return list;
}

Status saveYarn(const LibraryYarn& yarn)
{
    if (const Status valid = checkYarn(yarn.yarn); !valid)
        return valid;
    return write(kYarns, kYarnFormat, yarn.file, {{u"yarn"_s, yarnToJson(yarn.yarn)}});
}

Status deleteYarn(const QString& file) { return remove(kYarns, file); }

Status saveHarness(LibraryHarness harness)
{
    return write(kHarnesses, kHarnessFormat, harness.file, {{u"harness"_s, harnessToJson(harness.plan)}});
}

Status deleteHarness(const QString& file) { return remove(kHarnesses, file); }

Status saveWeave(LibraryWeave weave)
{
    return write(kWeaves, kWeaveFormat, weave.file,
                 {{u"name"_s, weave.name}, {u"draft"_s, QString::fromStdString(weave.weave.toText())}});
}

Status saveMachine(LibraryMachine machine)
{
    return write(kMachines, kMachineFormat, machine.file, {{u"machine"_s, machineToJson(machine.profile)}});
}

Status deleteWeave(const QString& file) { return remove(kWeaves, file); }
Status deleteMachine(const QString& file) { return remove(kMachines, file); }

} // namespace loom
