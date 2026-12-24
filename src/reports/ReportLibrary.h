#pragma once

#include "reports/ReportTemplate.h"

#include <QList>
#include <QString>

namespace loom::reports {

/// A template and where it is kept. Built-in ones have no file and stay as they
/// are; duplicate them to make changes.
struct StoredTemplate {
    QString file; ///< full path, empty for built-in templates
    ReportTemplate report;
    [[nodiscard]] bool builtIn() const { return file.isEmpty(); }
};

/// "reports" in the library folder.
[[nodiscard]] QString templateDirectory();

/// Built-in templates first, then those in the folder by name. Files that cannot
/// be read are skipped and reported in the log.
[[nodiscard]] QList<StoredTemplate> loadTemplates(const QString& directory);

/// A path in `directory` that no other template has.
[[nodiscard]] QString newTemplateFile(const QString& directory);

/// Writes to stored.file, or to a new file in `directory` and sets it.
[[nodiscard]] Status saveTemplate(StoredTemplate& stored, const QString& directory);
[[nodiscard]] Status removeTemplate(const StoredTemplate& stored);

/// Reads a template file from anywhere; refuses files of more than 4 MB.
[[nodiscard]] Result<ReportTemplate> readTemplateFile(const QString& path);
[[nodiscard]] Status writeTemplateFile(const ReportTemplate& report, const QString& path);

/// `wanted`, with a number added if one of `all` has that name.
[[nodiscard]] QString freeTemplateName(const QList<StoredTemplate>& all, const QString& wanted);

} // namespace loom::reports
