#include "reports/ReportLibrary.h"

#include "database/Database.h"
#include "files/SaveFile.h"

#include <QDir>
#include <QFile>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace loom::reports {

using namespace Qt::StringLiterals;

QString templateDirectory()
{
    QDir directory(libraryDirectory());
    directory.mkpath(u"reports"_s);
    return directory.filePath(u"reports"_s);
}

Result<ReportTemplate> readTemplateFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    if (file.size() > qint64{4} * 1024 * 1024)
        return Error{ErrorCode::LimitExceeded, "The file is too large for a report template."};
    return templateFromJson(file.readAll());
}

Status writeTemplateFile(const ReportTemplate& report, const QString& path)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(templateToJson(report)) < 0 || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

QList<StoredTemplate> loadTemplates(const QString& directory)
{
    QList<StoredTemplate> own;
    const QDir folder(directory);
    for (const QString& name : folder.entryList({u"*.json"_s}, QDir::Files)) {
        const QString path = folder.filePath(name);
        Result<ReportTemplate> report = readTemplateFile(path);
        if (report)
            own.append({path, std::move(report).value()});
        else
            qWarning("The report template %s cannot be used: %s", qUtf8Printable(name), report.error().message.c_str());
    }
    std::sort(own.begin(), own.end(), [](const StoredTemplate& a, const StoredTemplate& b) {
        return a.report.name.localeAwareCompare(b.report.name) < 0;
    });
    QList<StoredTemplate> all;
    for (const ReportTemplate& report : builtInTemplates())
        all.append({QString(), report});
    return all + own;
}

QString newTemplateFile(const QString& directory)
{
    return QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + u".json"_s);
}

Status saveTemplate(StoredTemplate& stored, const QString& directory)
{
    stored.report = normalized(std::move(stored.report));
    if (stored.report.name.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The report template needs a name."};
    const QString path = stored.file.isEmpty() ? newTemplateFile(directory) : stored.file;
    if (const Status status = writeTemplateFile(stored.report, path); !status)
        return status;
    stored.file = path;
    return okStatus();
}

Status removeTemplate(const StoredTemplate& stored)
{
    if (stored.builtIn())
        return Error{ErrorCode::InvalidArgument, "Built-in report templates cannot be deleted."};
    QFile file(stored.file);
    if (file.exists() && !file.remove())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

QString freeTemplateName(const QList<StoredTemplate>& all, const QString& wanted)
{
    const auto taken = [&all](const QString& name) {
        return std::any_of(all.begin(), all.end(), [&name](const StoredTemplate& stored) {
            return stored.report.name.compare(name, Qt::CaseInsensitive) == 0;
        });
    };
    QString name = wanted;
    for (int number = 2; taken(name); ++number)
        name = u"%1 (%2)"_s.arg(wanted).arg(number);
    return name;
}

} // namespace loom::reports
