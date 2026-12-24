#include "database/Database.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThread>
#include <QUuid>

#include <utility>

namespace loom {
namespace {

Error sqlError(const QSqlError& error)
{
    return {ErrorCode::ReadFailed, "The library database reported an error: " + error.text().toStdString()};
}

} // namespace

Result<Database> Database::open(const QString& path, const QStringList& migrations)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return Error{ErrorCode::WriteFailed, "The library folder could not be created."};

    Database database(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QSqlDatabase connection = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), database.m_name);
    connection.setDatabaseName(path);
    connection.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!connection.open())
        return sqlError(connection.lastError());

    QSqlQuery query(connection);
    // WAL lets a second running LoomPixel read while this one writes.
    for (const char* pragma : {"PRAGMA journal_mode = WAL", "PRAGMA foreign_keys = ON"}) {
        // SQLite does not apply its busy timeout to the change of a new file to
        // WAL, which fails when two programs create the library together.
        for (int attempt = 0; !query.exec(QLatin1StringView(pragma)); ++attempt) {
            if (attempt == 50)
                return sqlError(query.lastError());
            QThread::msleep(100);
        }
    }
    if (!query.exec(QStringLiteral("BEGIN IMMEDIATE")))
        return sqlError(query.lastError());
    const auto failed = [&query](const QSqlError& error) {
        query.exec(QStringLiteral("ROLLBACK"));
        return sqlError(error);
    };
    if (!query.exec(QStringLiteral("PRAGMA user_version")) || !query.next())
        return failed(query.lastError());
    const int version = query.value(0).toInt();
    query.finish();
    if (version > migrations.size()) {
        query.exec(QStringLiteral("ROLLBACK"));
        return Error{ErrorCode::UnsupportedVersion, "The library was written by a newer version of LoomPixel."};
    }
    for (int step = version; step < migrations.size(); ++step) {
        for (const QString& statement : migrations[step].split(QStringLiteral("\n--\n"), Qt::SkipEmptyParts)) {
            if (!query.exec(statement))
                return failed(query.lastError());
        }
    }
    if (!query.exec(QStringLiteral("PRAGMA user_version = %1").arg(migrations.size()))
        || !query.exec(QStringLiteral("COMMIT")))
        return failed(query.lastError());
    return database;
}

Database::~Database() { close(); }

Database::Database(Database&& other) noexcept : m_name(std::exchange(other.m_name, {})) {}

Database& Database::operator=(Database&& other) noexcept
{
    if (this != &other) {
        close();
        m_name = std::exchange(other.m_name, {});
    }
    return *this;
}

void Database::close()
{
    if (m_name.isEmpty())
        return;
    QSqlDatabase::database(m_name, false).close();
    QSqlDatabase::removeDatabase(m_name);
    m_name.clear();
}

QString libraryDirectory()
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/library");
    QDir().mkpath(path);
    return path;
}

} // namespace loom
