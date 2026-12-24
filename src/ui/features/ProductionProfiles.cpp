#include "ui/features/ProductionProfiles.h"

#include "database/Database.h"
#include "files/SaveFile.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr qint64 kMaxFileSize = 4 * 1024 * 1024;
constexpr qsizetype kMaxNameLength = 100;

} // namespace

QString profileDirectory()
{
    QDir directory(libraryDirectory());
    directory.mkpath(u"production"_s);
    return directory.filePath(u"production"_s);
}

QList<ProductionProfile> loadProfiles(const QString& directory)
{
    QList<ProductionProfile> profiles;
    const QDir folder(directory);
    for (const QString& entry : folder.entryList({u"*.json"_s}, QDir::Files)) {
        QFile file(folder.filePath(entry));
        if (file.size() > kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
            qWarning("The production profile %s cannot be read.", qUtf8Printable(entry));
            continue;
        }
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        const QString name = root["name"_L1].toString().simplified().left(kMaxNameLength);
        Result<production::ProductionData> data = Error{ErrorCode::CorruptData, "This is not a production profile."};
        if (root["format"_L1].toString() == "loompixel-production"_L1 && root["version"_L1].toInt() == 1 && !name.isEmpty())
            data = production::fromJson(QJsonDocument(root["data"_L1].toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!data) {
            qWarning("The production profile %s cannot be used: %s", qUtf8Printable(entry), data.error().message.c_str());
            continue;
        }
        profiles.append({file.fileName(), name, std::move(data).value()});
    }
    std::sort(profiles.begin(), profiles.end(), [](const ProductionProfile& a, const ProductionProfile& b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return profiles;
}

Status saveProfile(const QString& directory, const QString& name, production::ProductionData data)
{
    data.pieces.reset();
    data.notes.clear();
    const QString title = name.simplified().left(kMaxNameLength);
    if (title.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The profile needs a name."};
    QString path = QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + u".json"_s);
    for (const ProductionProfile& profile : loadProfiles(directory)) {
        if (profile.name.compare(title, Qt::CaseInsensitive) == 0)
            path = profile.file;
    }
    const QJsonObject root{{u"format"_s, u"loompixel-production"_s},
                           {u"version"_s, 1},
                           {u"name"_s, title},
                           {u"data"_s, QJsonDocument::fromJson(QByteArray::fromStdString(production::toJson(data))).object()}};
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(root).toJson()) < 0 || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom::ui
