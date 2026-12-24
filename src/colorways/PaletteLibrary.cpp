#include "colorways/PaletteLibrary.h"

#include "database/TextFold.h"

#include <QCollator>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr std::size_t kPreviewColors = 12;

const QStringList& migrations()
{
    static const QStringList steps{
        uR"(CREATE TABLE palette (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    is_book INTEGER NOT NULL DEFAULT 0,
    notes TEXT NOT NULL DEFAULT '')
--
CREATE TABLE palette_color (
    palette INTEGER NOT NULL REFERENCES palette (id) ON DELETE CASCADE,
    position INTEGER NOT NULL,
    color TEXT NOT NULL,
    name TEXT NOT NULL DEFAULT '',
    code TEXT NOT NULL DEFAULT '',
    supplier TEXT NOT NULL DEFAULT '',
    notes TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (palette, position)) WITHOUT ROWID)"_s,
    };
    return steps;
}

Error failure(const QSqlQuery& query, ErrorCode code = ErrorCode::WriteFailed)
{
    return {code, "The palette library reported an error: " + query.lastError().text().toStdString()};
}

Error notFound() { return {ErrorCode::InvalidArgument, "The palette is no longer in the library."}; }

/// SQLite stores a null QString as NULL, which the schema refuses.
QString text(const std::string& value)
{
    const QString result = QString::fromStdString(value);
    return result.isNull() ? u""_s : result;
}

} // namespace

QString PaletteLibrary::defaultPath() { return libraryDirectory() + u"/colors.db"_s; }

Result<PaletteLibrary> PaletteLibrary::open(const QString& path)
{
    Result<Database> database = Database::open(path, migrations());
    if (!database)
        return database.error();
    return PaletteLibrary(std::move(database).value());
}

template <typename Change>
Status PaletteLibrary::inTransaction(const Change& change)
{
    QSqlQuery query(m_database.connection());
    // Takes the write lock now, not in the middle, where waiting is impossible.
    if (!query.exec(u"BEGIN IMMEDIATE"_s))
        return failure(query);
    Status status = change();
    if (status && !query.exec(u"COMMIT"_s))
        status = failure(query);
    if (!status)
        query.exec(u"ROLLBACK"_s);
    return status;
}

Result<std::vector<PaletteLibrary::Summary>> PaletteLibrary::list(const QString& search) const
{
    const QString wanted = foldText(search.trimmed());
    const auto matches = [&wanted](const QString& value) { return wanted.isEmpty() || foldText(value).contains(wanted); };

    // Compared here and not in SQL, whose LIKE ignores case for ASCII only.
    QSqlQuery query(m_database.connection());
    query.setForwardOnly(true);
    if (!query.exec(u"SELECT id, name, is_book, notes FROM palette"_s))
        return failure(query, ErrorCode::ReadFailed);
    std::vector<Summary> all;
    std::unordered_map<std::int64_t, std::size_t> position;
    std::vector<bool> found;
    while (query.next()) {
        position.emplace(query.value(0).toLongLong(), all.size());
        all.push_back({query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toBool(), 0, {}});
        found.push_back(matches(query.value(1).toString()) || matches(query.value(3).toString()));
    }
    if (!query.exec(u"SELECT palette, color, name, code, supplier, notes FROM palette_color ORDER BY palette, position"_s))
        return failure(query, ErrorCode::ReadFailed);
    while (query.next()) {
        const auto it = position.find(query.value(0).toLongLong());
        if (it == position.end())
            continue; // added by another window in between
        Summary& summary = all[it->second];
        ++summary.colorCount;
        if (summary.firstColors.size() < kPreviewColors) {
            if (const auto color = colorFromHex(query.value(1).toString().toStdString()))
                summary.firstColors.push_back(*color);
        }
        for (int column = 1; column <= 5 && !found[it->second]; ++column)
            found[it->second] = matches(query.value(column).toString());
    }

    std::vector<Summary> result;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (found[i])
            result.push_back(std::move(all[i]));
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    collator.setNumericMode(true);
    std::sort(result.begin(), result.end(), [&collator](const Summary& a, const Summary& b) {
        const int order = collator.compare(a.name, b.name);
        return order != 0 ? order < 0 : a.id < b.id;
    });
    return result;
}

Result<LibraryPalette> PaletteLibrary::load(std::int64_t id) const
{
    QSqlQuery query(m_database.connection());
    query.setForwardOnly(true);
    query.prepare(u"SELECT name, is_book, notes FROM palette WHERE id = ?"_s);
    query.addBindValue(QVariant::fromValue<qlonglong>(id));
    if (!query.exec())
        return failure(query, ErrorCode::ReadFailed);
    if (!query.next())
        return notFound();
    LibraryPalette palette;
    palette.id = id;
    palette.name = query.value(0).toString().toStdString();
    palette.isBook = query.value(1).toBool();
    palette.notes = query.value(2).toString().toStdString();
    query.prepare(u"SELECT color, name, code, supplier, notes FROM palette_color WHERE palette = ? ORDER BY position"_s);
    query.addBindValue(QVariant::fromValue<qlonglong>(id));
    if (!query.exec())
        return failure(query, ErrorCode::ReadFailed);
    while (query.next()) {
        const auto color = colorFromHex(query.value(0).toString().toStdString());
        if (!color)
            return Error{ErrorCode::CorruptData, "The palette contains a damaged colour."};
        const auto field = [&query](int column) { return query.value(column).toString().toStdString(); };
        palette.colors.push_back({*color, field(1), field(2), field(3), field(4)});
    }
    return palette;
}

Result<QString> PaletteLibrary::freeName(const QString& wanted) const
{
    const QString base = wanted.trimmed().isEmpty() ? u"Palette"_s : wanted.trimmed();
    QSqlQuery query(m_database.connection());
    query.prepare(u"SELECT 1 FROM palette WHERE name = ?"_s);
    QString name = base;
    for (int number = 2;; ++number) {
        query.bindValue(0, name);
        if (!query.exec())
            return failure(query, ErrorCode::ReadFailed);
        if (!query.next())
            return name;
        query.finish();
        name = u"%1 %2"_s.arg(base).arg(number);
    }
}

Status PaletteLibrary::writeColors(const LibraryPalette& palette, std::int64_t id)
{
    QSqlQuery query(m_database.connection());
    query.prepare(u"DELETE FROM palette_color WHERE palette = ?"_s);
    query.addBindValue(QVariant::fromValue<qlonglong>(id));
    if (!query.exec())
        return failure(query);
    query.prepare(u"INSERT INTO palette_color (palette, position, color, name, code, supplier, notes) "
                  "VALUES (?, ?, ?, ?, ?, ?, ?)"_s);
    for (std::size_t i = 0; i < palette.colors.size(); ++i) {
        const LibraryColor& entry = palette.colors[i];
        query.bindValue(0, QVariant::fromValue<qlonglong>(id));
        query.bindValue(1, static_cast<int>(i));
        query.bindValue(2, text(toHex(entry.color)));
        query.bindValue(3, text(entry.name));
        query.bindValue(4, text(entry.code));
        query.bindValue(5, text(entry.supplier));
        query.bindValue(6, text(entry.notes));
        if (!query.exec())
            return failure(query);
    }
    return okStatus();
}

Result<std::int64_t> PaletteLibrary::add(const LibraryPalette& palette)
{
    if (palette.colors.size() > kMaxLibraryColors)
        return Error{ErrorCode::LimitExceeded, "A library palette can have up to 10000 colours."};
    std::int64_t id = 0;
    const Status status = inTransaction([&]() -> Status {
        const Result<QString> name = freeName(QString::fromStdString(palette.name));
        if (!name)
            return name.error();
        QSqlQuery query(m_database.connection());
        query.prepare(u"INSERT INTO palette (name, is_book, notes) VALUES (?, ?, ?)"_s);
        query.addBindValue(name.value());
        query.addBindValue(palette.isBook ? 1 : 0);
        query.addBindValue(text(palette.notes));
        if (!query.exec())
            return failure(query);
        id = query.lastInsertId().toLongLong();
        return writeColors(palette, id);
    });
    if (!status)
        return status.error();
    return id;
}

Status PaletteLibrary::rename(std::int64_t id, const QString& name)
{
    const QString wanted = name.trimmed();
    if (wanted.isEmpty())
        return Error{ErrorCode::InvalidArgument, "A palette needs a name."};
    return inTransaction([&]() -> Status {
        QSqlQuery query(m_database.connection());
        query.prepare(u"SELECT 1 FROM palette WHERE name = ? AND id <> ?"_s);
        query.addBindValue(wanted);
        query.addBindValue(QVariant::fromValue<qlonglong>(id));
        if (!query.exec())
            return failure(query, ErrorCode::ReadFailed);
        if (query.next())
            return Error{ErrorCode::InvalidArgument, "There is already a palette with this name."};
        query.prepare(u"UPDATE palette SET name = ? WHERE id = ?"_s);
        query.addBindValue(wanted);
        query.addBindValue(QVariant::fromValue<qlonglong>(id));
        if (!query.exec())
            return failure(query);
        return query.numRowsAffected() == 1 ? okStatus() : Status(notFound());
    });
}

Status PaletteLibrary::update(const LibraryPalette& palette)
{
    if (palette.colors.size() > kMaxLibraryColors)
        return Error{ErrorCode::LimitExceeded, "A library palette can have up to 10000 colours."};
    const QString name = QString::fromStdString(palette.name).trimmed();
    if (name.isEmpty())
        return Error{ErrorCode::InvalidArgument, "A palette needs a name."};
    return inTransaction([&]() -> Status {
        QSqlQuery query(m_database.connection());
        query.prepare(u"SELECT 1 FROM palette WHERE name = ? AND id <> ?"_s);
        query.addBindValue(name);
        query.addBindValue(QVariant::fromValue<qlonglong>(palette.id));
        if (!query.exec())
            return failure(query, ErrorCode::ReadFailed);
        if (query.next())
            return Error{ErrorCode::InvalidArgument, "There is already a palette with this name."};
        query.prepare(u"UPDATE palette SET name = ?, is_book = ?, notes = ? WHERE id = ?"_s);
        query.addBindValue(name);
        query.addBindValue(palette.isBook ? 1 : 0);
        query.addBindValue(text(palette.notes));
        query.addBindValue(QVariant::fromValue<qlonglong>(palette.id));
        if (!query.exec())
            return failure(query);
        if (query.numRowsAffected() != 1)
            return notFound();
        return writeColors(palette, palette.id);
    });
}

Result<std::int64_t> PaletteLibrary::duplicate(std::int64_t id)
{
    Result<LibraryPalette> palette = load(id);
    if (!palette)
        return palette.error();
    return add(palette.value());
}

Status PaletteLibrary::remove(std::int64_t id)
{
    return inTransaction([&]() -> Status {
        QSqlQuery query(m_database.connection());
        query.prepare(u"DELETE FROM palette WHERE id = ?"_s);
        query.addBindValue(QVariant::fromValue<qlonglong>(id));
        if (!query.exec())
            return failure(query);
        return query.numRowsAffected() == 1 ? okStatus() : Status(notFound());
    });
}

} // namespace loom
