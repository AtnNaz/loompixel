#pragma once

#include "core/Result.h"

#include <QSqlDatabase>
#include <QString>
#include <QStringList>

namespace loom {

/// Owns one SQLite connection. Use it only on the thread that opened it.
///
/// `migrations` is the full history of the schema: entry N holds the statements,
/// separated by lines containing only "--", that lead from version N to N + 1.
/// Never edit an entry that has been released; append a new one.
class Database {
public:
    /// Creates the file and its folder if needed and brings the schema up to
    /// date in one transaction. Refuses files written by a newer version.
    [[nodiscard]] static Result<Database> open(const QString& path, const QStringList& migrations);
    ~Database();
    Database(Database&& other) noexcept;
    Database& operator=(Database&& other) noexcept;
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// For QSqlQuery. Always bind values; never build SQL from user text.
    [[nodiscard]] QSqlDatabase connection() const { return QSqlDatabase::database(m_name); }

private:
    explicit Database(QString name) : m_name(std::move(name)) {}
    void close();
    QString m_name;
};

/// Folder for libraries shared by all projects (motifs, palettes, macros):
/// "library" in the application's data folder. Created on first use.
[[nodiscard]] QString libraryDirectory();

} // namespace loom
