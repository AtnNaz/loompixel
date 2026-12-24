#include "motifs/MotifLibrary.h"

#include "core/Logger.h"
#include "fileio/ImageFile.h"
#include "motifs/Motif.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype kMaxCategoryLength = 100;
constexpr qsizetype kMaxTagLength = 60;
constexpr qsizetype kMaxTags = 64;
constexpr qsizetype kMaxNotesLength = 10000;
constexpr qsizetype kMaxCollectionLength = 100;
constexpr qint64 kMaxPngSize = qint64{512} * 1024 * 1024;

/// The full history of the schema; see Database. The thumbnail comes last, so
/// that reading the other columns does not load it.
QStringList migrations()
{
    return {uR"(CREATE TABLE motif (
    id TEXT PRIMARY KEY NOT NULL,
    name TEXT NOT NULL,
    category TEXT NOT NULL,
    notes TEXT NOT NULL,
    width INTEGER NOT NULL,
    height INTEGER NOT NULL,
    created TEXT NOT NULL,
    changed TEXT NOT NULL,
    missing INTEGER NOT NULL DEFAULT 0,
    file_size INTEGER NOT NULL,
    file_time INTEGER NOT NULL,
    folded_name TEXT NOT NULL,
    folded_text TEXT NOT NULL,
    thumbnail BLOB NOT NULL)
--
CREATE INDEX motif_order ON motif (folded_name, name, id)
--
CREATE TABLE motif_tag (
    motif TEXT NOT NULL REFERENCES motif (id) ON DELETE CASCADE,
    tag TEXT NOT NULL,
    PRIMARY KEY (motif, tag)) WITHOUT ROWID
--
CREATE INDEX motif_tag_tag ON motif_tag (tag)
--
CREATE TABLE collection (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    folded_name TEXT NOT NULL UNIQUE)
--
CREATE TABLE collection_motif (
    collection INTEGER NOT NULL REFERENCES collection (id) ON DELETE CASCADE,
    motif TEXT NOT NULL REFERENCES motif (id) ON DELETE CASCADE,
    PRIMARY KEY (collection, motif)) WITHOUT ROWID
--
CREATE INDEX collection_motif_motif ON collection_motif (motif))"_s};
}

Error databaseError(const QSqlQuery& query)
{
    return {ErrorCode::WriteFailed, "The motif library reported an error: " + query.lastError().text().toStdString()};
}
Error notFound() { return {ErrorCode::InvalidArgument, "The motif is no longer in the library."}; }

/// Runs one statement with bound values. Qt stores a null QString as NULL; here
/// an empty text is just an empty text.
Status execute(QSqlQuery& query, const QString& sql, const QVariantList& values = {})
{
    if (!query.prepare(sql))
        return databaseError(query);
    for (const QVariant& value : values) {
        const bool isNullText = value.typeId() == QMetaType::QString && value.toString().isNull();
        query.addBindValue(isNullText ? QVariant(u""_s) : value);
    }
    if (!query.exec())
        return databaseError(query);
    return okStatus();
}

/// Holds the write lock from the start; rolls back unless committed.
class Transaction {
public:
    explicit Transaction(const Database& database) : m_query(database.connection())
    {
        m_open = m_query.exec(u"BEGIN IMMEDIATE"_s);
    }
    ~Transaction()
    {
        if (m_open)
            m_query.exec(u"ROLLBACK"_s);
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    [[nodiscard]] Status status() const { return m_open ? okStatus() : Status(databaseError(m_query)); }
    [[nodiscard]] Status commit()
    {
        if (!m_query.exec(u"COMMIT"_s))
            return databaseError(m_query);
        m_open = false;
        return okStatus();
    }

private:
    QSqlQuery m_query;
    bool m_open = false;
};

QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }

QString foldedText(const MotifDetails& details)
{
    // Line breaks keep words of different fields apart.
    return foldMotifText(details.name + u'\n' + details.category + u'\n' + details.tags.join(u'\n') + u'\n'
                         + details.notes);
}

QByteArray thumbnailOf(const PixelImage& image)
{
    QImage shown(reinterpret_cast<const uchar*>(image.pixels.data()), image.size.width, image.size.height,
                 qsizetype{image.size.width} * 4, QImage::Format_RGBA8888);
    if (std::max(shown.width(), shown.height()) > MotifLibrary::kThumbnailSide) {
        // Premultiplied, so that hidden colours do not bleed into the edges.
        shown = shown.convertToFormat(QImage::Format_RGBA8888_Premultiplied)
                    .scaled(MotifLibrary::kThumbnailSide, MotifLibrary::kThumbnailSide, Qt::KeepAspectRatio,
                            Qt::SmoothTransformation)
                    .convertToFormat(QImage::Format_RGBA8888);
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    shown.save(&buffer, "PNG");
    return png;
}

struct FileState {
    qint64 size = 0;
    qint64 time = 0;
};
FileState fileState(const QString& path)
{
    const QFileInfo file(path);
    return {file.size(), file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch()};
}

Result<QByteArray> readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, "The motif's file could not be read: " + file.errorString().toStdString()};
    if (file.size() > kMaxPngSize)
        return Error{ErrorCode::LimitExceeded, "The motif's file is too large."};
    return file.readAll();
}

Result<PixelImage> readImage(const QString& path)
{
    const Result<QByteArray> png = readFile(path);
    if (!png)
        return png.error();
    return decodeMotifPng(png.value());
}

/// Reads the columns selected by kInfoColumns.
const QString kInfoColumns = u"id, name, category, notes, width, height, created, changed, "
                             "(SELECT group_concat(tag, char(31)) FROM motif_tag WHERE motif_tag.motif = motif.id)"_s;
MotifInfo infoFrom(const QSqlQuery& query)
{
    MotifInfo info;
    info.id = query.value(0).toString();
    info.details.name = query.value(1).toString();
    info.details.category = query.value(2).toString();
    info.details.notes = query.value(3).toString();
    info.size = {query.value(4).toInt(), query.value(5).toInt()};
    info.createdUtc = query.value(6).toString();
    info.changedUtc = query.value(7).toString();
    info.details.tags = query.value(8).toString().split(QChar(31), Qt::SkipEmptyParts);
    info.details.tags.sort(Qt::CaseInsensitive);
    return info;
}

} // namespace

QString foldMotifText(const QString& text)
{
    // Decomposed first: the capital I with a dot then folds like any other I.
    const QString decomposed = text.normalized(QString::NormalizationForm_KD).toCaseFolded();
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        folded.append(c == QChar(0x0131) ? QChar(u'i') : c);
    }
    return folded;
}

MotifDetails cleanMotifDetails(const MotifDetails& details)
{
    MotifDetails clean;
    clean.name = cleanMotifText(details.name, kMaxMotifNameLength);
    clean.category = cleanMotifText(details.category, kMaxCategoryLength);
    QSet<QString> seen;
    for (const QString& entry : details.tags) {
        QString tag = cleanMotifText(entry, kMaxTagLength);
        tag.remove(u','); // separates tags in the form
        if (tag.isEmpty() || clean.tags.size() >= kMaxTags || seen.contains(foldMotifText(tag)))
            continue;
        seen.insert(foldMotifText(tag));
        clean.tags << tag;
    }
    clean.tags.sort(Qt::CaseInsensitive);
    clean.notes = details.notes.trimmed().left(kMaxNotesLength);
    clean.notes.remove(QChar::Null);
    return clean;
}

// ------------------------------------------------------------------ opening

MotifLibrary::MotifLibrary(Database database, QString directory)
    : m_database(std::move(database)), m_directory(std::move(directory))
{
}

Result<MotifLibrary> MotifLibrary::open(const QString& directory)
{
    Result<Database> database = Database::open(QDir(directory).filePath(u"motifs.db"_s), migrations());
    if (!database)
        return database.error();
    MotifLibrary library(std::move(database).value(), directory);
    if (Status repaired = library.repairFiles(); !repaired)
        return repaired.error();
    if (const Repair& r = library.m_repair; !r.isEmpty()) {
        log::warning("motifs", "Repaired the library: " + std::to_string(r.recovered) + " recovered, "
                         + std::to_string(r.refreshed) + " refreshed, " + std::to_string(r.missing) + " missing");
    }
    return library;
}

QString MotifLibrary::filePath(const QString& id) const { return QDir(m_directory).filePath(id + u".png"_s); }

Status MotifLibrary::repairFiles()
{
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun;

    struct Known {
        FileState file;
        bool missing = false;
    };
    QMap<QString, Known> entries;
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT id, file_size, file_time, missing FROM motif"_s); !read)
        return read;
    while (query.next()) {
        entries.insert(query.value(0).toString(),
                       {{query.value(1).toLongLong(), query.value(2).toLongLong()}, query.value(3).toBool()});
    }

    const QDir folder(m_directory);
    // Set aside by remove(): the index decides whether the motif still exists.
    for (const QString& name : folder.entryList({u"*.deleted"_s}, QDir::Files)) {
        const QString id = name.chopped(8);
        if (!isMotifId(id))
            continue;
        if (entries.contains(id) && !QFile::exists(filePath(id)))
            QFile::rename(folder.filePath(name), filePath(id));
        else
            QFile::remove(folder.filePath(name));
    }
    QSet<QString> files;
    for (const QString& name : folder.entryList({u"*.png*"_s}, QDir::Files)) {
        const QString id = name.left(name.indexOf(u".png"_s));
        if (!isMotifId(id))
            continue;
        if (name.endsWith(u".png"_s))
            files.insert(id);
        else
            QFile::remove(folder.filePath(name)); // temporary file of an interrupted write
    }

    for (auto entry = entries.cbegin(); entry != entries.cend(); ++entry) {
        const QString& id = entry.key();
        bool usable = files.remove(id);
        const FileState current = fileState(filePath(id));
        const bool unchanged = current.size == entry->file.size && current.time == entry->file.time;
        if (usable && (entry->missing || !unchanged)) {
            const Result<PixelImage> image = readImage(filePath(id));
            usable = image.ok();
            if (usable) {
                if (Status written = writePixelInfo(id, image.value()); !written)
                    return written;
                ++m_repair.refreshed;
            }
        }
        if (!usable) {
            ++m_repair.missing;
            if (!entry->missing) {
                if (Status hidden = execute(query, u"UPDATE motif SET missing = 1 WHERE id = ?"_s, {id}); !hidden)
                    return hidden;
            }
        }
    }
    for (const QString& id : std::as_const(files)) {
        const Result<PixelImage> image = readImage(filePath(id));
        if (!image)
            continue; // not a motif; leave the file alone
        NewMotif motif;
        motif.id = id;
        motif.details.name = u"Recovered motif"_s;
        if (Status written = writeRow(motif, image.value()); !written)
            return written;
        ++m_repair.recovered;
    }
    return transaction.commit();
}

// ------------------------------------------------------------------ reading

Result<QList<MotifInfo>> MotifLibrary::find(const MotifFilter& filter) const
{
    QString sql = u"SELECT "_s + kInfoColumns + u" FROM motif WHERE missing = 0"_s;
    QVariantList values;
    for (const QString& word : foldMotifText(filter.text).split(u' ', Qt::SkipEmptyParts)) {
        sql += u" AND instr(folded_text, ?) > 0"_s;
        values << word;
    }
    if (filter.category) {
        sql += u" AND category = ?"_s;
        values << *filter.category;
    }
    if (filter.tag) {
        sql += u" AND id IN (SELECT motif FROM motif_tag WHERE tag = ?)"_s;
        values << *filter.tag;
    }
    if (filter.collection) {
        sql += u" AND id IN (SELECT motif FROM collection_motif WHERE collection = ?)"_s;
        values << *filter.collection;
    }
    sql += u" ORDER BY folded_name, name, id"_s;
    QSqlQuery query(m_database.connection());
    query.setForwardOnly(true);
    if (Status read = execute(query, sql, values); !read)
        return read.error();
    QList<MotifInfo> result;
    while (query.next())
        result << infoFrom(query);
    return result;
}

Result<MotifInfo> MotifLibrary::info(const QString& id) const
{
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT "_s + kInfoColumns + u" FROM motif WHERE missing = 0 AND id = ?"_s, {id});
        !read)
        return read.error();
    if (!query.next())
        return notFound();
    return infoFrom(query);
}

Result<QByteArray> MotifLibrary::png(const QString& id) const
{
    const Result<MotifInfo> known = info(id);
    if (!known)
        return known.error();
    return readFile(filePath(id));
}

Result<PixelImage> MotifLibrary::image(const QString& id) const
{
    const Result<QByteArray> data = png(id);
    if (!data)
        return data.error();
    return decodeMotifPng(data.value());
}

Result<QMap<QString, QImage>> MotifLibrary::thumbnails(const QStringList& ids) const
{
    QMap<QString, QImage> result;
    QSqlQuery query(m_database.connection());
    if (!query.prepare(u"SELECT thumbnail FROM motif WHERE id = ?"_s))
        return databaseError(query);
    for (const QString& id : ids) {
        query.bindValue(0, id);
        if (!query.exec())
            return databaseError(query);
        if (query.next())
            result.insert(id, QImage::fromData(query.value(0).toByteArray(), "PNG"));
    }
    return result;
}

Result<QStringList> MotifLibrary::categories() const
{
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT DISTINCT category FROM motif WHERE missing = 0 AND category <> ''"_s);
        !read)
        return read.error();
    QStringList result;
    while (query.next())
        result << query.value(0).toString();
    std::sort(result.begin(), result.end(),
              [](const QString& a, const QString& b) { return QString::localeAwareCompare(a, b) < 0; });
    return result;
}

Result<QStringList> MotifLibrary::tags() const
{
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT DISTINCT tag FROM motif_tag JOIN motif ON motif.id = motif_tag.motif "
                                     "WHERE motif.missing = 0"_s);
        !read)
        return read.error();
    QStringList result;
    while (query.next())
        result << query.value(0).toString();
    std::sort(result.begin(), result.end(),
              [](const QString& a, const QString& b) { return QString::localeAwareCompare(a, b) < 0; });
    return result;
}

Result<QList<MotifCollection>> MotifLibrary::collections() const
{
    QSqlQuery query(m_database.connection());
    if (Status read
        = execute(query, u"SELECT id, name, (SELECT count(*) FROM collection_motif JOIN motif ON motif.id = motif "
                         "WHERE collection = collection.id AND missing = 0) FROM collection ORDER BY folded_name"_s);
        !read)
        return read.error();
    QList<MotifCollection> result;
    while (query.next())
        result << MotifCollection{query.value(0).toLongLong(), query.value(1).toString(), query.value(2).toInt()};
    return result;
}

Result<QStringList> MotifLibrary::collectionsOf(const QString& id) const
{
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT name FROM collection JOIN collection_motif ON collection = collection.id "
                                     "WHERE motif = ? ORDER BY folded_name"_s,
                              {id});
        !read)
        return read.error();
    QStringList result;
    while (query.next())
        result << query.value(0).toString();
    return result;
}

// ------------------------------------------------------------------ writing

Status MotifLibrary::writeFile(const QString& id, const QByteArray& png) const
{
    QSaveFile file(filePath(id));
    if (!file.open(QIODevice::WriteOnly) || file.write(png) != png.size() || !file.commit())
        return Error{ErrorCode::WriteFailed, "The motif could not be written: " + file.errorString().toStdString()};
    return okStatus();
}

Status MotifLibrary::writeTags(const QString& id, const QStringList& tags)
{
    QSqlQuery query(m_database.connection());
    if (Status cleared = execute(query, u"DELETE FROM motif_tag WHERE motif = ?"_s, {id}); !cleared)
        return cleared;
    for (const QString& tag : tags) {
        if (Status written = execute(query, u"INSERT INTO motif_tag (motif, tag) VALUES (?, ?)"_s, {id, tag}); !written)
            return written;
    }
    return okStatus();
}

Status MotifLibrary::writeRow(const NewMotif& motif, const PixelImage& image)
{
    MotifDetails details = cleanMotifDetails(motif.details);
    if (details.name.isEmpty())
        details.name = u"Motif"_s;
    const QDateTime created = QDateTime::fromString(motif.createdUtc, Qt::ISODate);
    const FileState file = fileState(filePath(motif.id));
    // REPLACE makes room for a motif whose earlier entry had lost its file.
    QSqlQuery query(m_database.connection());
    if (Status written
        = execute(query, u"INSERT OR REPLACE INTO motif (id, name, category, notes, width, height, created, changed, "
                         "file_size, file_time, folded_name, folded_text, thumbnail) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"_s,
                  {motif.id, details.name, details.category, details.notes, image.size.width, image.size.height,
                   created.isValid() ? created.toUTC().toString(Qt::ISODate) : now(), now(), file.size, file.time,
                   foldMotifText(details.name), foldedText(details), thumbnailOf(image)});
        !written)
        return written;
    if (Status written = writeTags(motif.id, details.tags); !written)
        return written;
    for (const QString& name : motif.collections) {
        const Result<qint64> collection = collectionNamed(name);
        if (!collection)
            return collection.error();
        if (Status written = execute(query, u"INSERT OR IGNORE INTO collection_motif (collection, motif) VALUES (?, ?)"_s,
                                     {collection.value(), motif.id});
            !written)
            return written;
    }
    return okStatus();
}

Status MotifLibrary::writePixelInfo(const QString& id, const PixelImage& image)
{
    const FileState file = fileState(filePath(id));
    QSqlQuery query(m_database.connection());
    return execute(query, u"UPDATE motif SET width = ?, height = ?, file_size = ?, file_time = ?, thumbnail = ?, "
                          "changed = ?, missing = 0 WHERE id = ?"_s,
                   {image.size.width, image.size.height, file.size, file.time, thumbnailOf(image), now(), id});
}

Result<QString> MotifLibrary::add(const PixelImage& image, const MotifDetails& details)
{
    const Result<QByteArray> encoded = encodeMotifPng(image);
    if (!encoded)
        return encoded.error();
    NewMotif motif;
    motif.details = details;
    motif.png = encoded.value();
    const Result<QStringList> ids = add(QList<NewMotif>{motif});
    if (!ids)
        return ids.error();
    return ids.value().constFirst();
}

Result<QStringList> MotifLibrary::add(const QList<NewMotif>& motifs)
{
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun.error();
    QStringList written;
    const auto failed = [&](const Error& error) -> Result<QStringList> {
        for (const QString& id : std::as_const(written))
            QFile::remove(filePath(id));
        return error;
    };
    for (NewMotif motif : motifs) {
        // Never replace a file: undoing this call could not bring it back.
        if (!isMotifId(motif.id) || QFile::exists(filePath(motif.id)))
            motif.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const Result<PixelImage> image = decodeMotifPng(motif.png);
        if (!image)
            return failed(image.error());
        if (Status file = writeFile(motif.id, motif.png); !file)
            return failed(file.error());
        written << motif.id;
        if (Status row = writeRow(motif, image.value()); !row)
            return failed(row.error());
    }
    if (Status committed = transaction.commit(); !committed)
        return failed(committed.error());
    return written;
}

Status MotifLibrary::setDetails(const QString& id, const MotifDetails& details)
{
    const MotifDetails clean = cleanMotifDetails(details);
    if (clean.name.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Enter a name for the motif."};
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun;
    QSqlQuery query(m_database.connection());
    if (Status written = execute(query, u"UPDATE motif SET name = ?, category = ?, notes = ?, folded_name = ?, "
                                        "folded_text = ?, changed = ? WHERE id = ? AND missing = 0"_s,
                                 {clean.name, clean.category, clean.notes, foldMotifText(clean.name), foldedText(clean),
                                  now(), id});
        !written)
        return written;
    if (query.numRowsAffected() != 1)
        return notFound();
    if (Status written = writeTags(id, clean.tags); !written)
        return written;
    return transaction.commit();
}

Result<QString> MotifLibrary::duplicate(const QString& id, const QString& name)
{
    return transform(id, {}, name);
}

Result<QString> MotifLibrary::transform(const QString& id, const MotifTransform& change,
                                        const std::optional<QString>& name)
{
    const Result<MotifInfo> known = info(id);
    if (!known)
        return known.error();
    Result<QByteArray> encoded = png(id);
    if (!encoded)
        return encoded.error();
    Result<PixelImage> result = decodeMotifPng(encoded.value());
    if (result && change != MotifTransform{}) {
        result = transformMotif(std::make_shared<const PixelImage>(std::move(result).value()), change);
        if (result)
            encoded = encodeMotifPng(result.value());
    }
    if (!result)
        return result.error();
    if (!encoded)
        return encoded.error();

    if (name) {
        const Result<QStringList> collections = collectionsOf(id);
        if (!collections)
            return collections.error();
        NewMotif copy;
        copy.details = known.value().details;
        copy.details.name = *name;
        copy.collections = collections.value();
        copy.png = encoded.value();
        const Result<QStringList> ids = add(QList<NewMotif>{copy});
        if (!ids)
            return ids.error();
        return ids.value().constFirst();
    }

    // If the program ends between the two steps, open() sees the new time stamp
    // of the file and brings the index in line.
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun.error();
    if (Status written = writeFile(id, encoded.value()); !written)
        return written.error();
    if (Status written = writePixelInfo(id, result.value()); !written)
        return written.error();
    if (Status committed = transaction.commit(); !committed)
        return committed.error();
    return id;
}

Status MotifLibrary::remove(const QStringList& ids)
{
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun;
    const auto asidePath = [this](const QString& id) { return QDir(m_directory).filePath(id + u".deleted"_s); };
    QStringList aside;
    const auto failed = [&](const Error& error) -> Status {
        for (const QString& id : std::as_const(aside))
            QFile::rename(asidePath(id), filePath(id));
        return error;
    };
    QSqlQuery query(m_database.connection());
    for (const QString& id : ids) {
        if (!isMotifId(id))
            continue;
        if (QFile::exists(filePath(id))) {
            QFile::remove(asidePath(id));
            QFile file(filePath(id));
            if (!file.rename(asidePath(id)))
                return failed({ErrorCode::WriteFailed,
                               "The motif could not be deleted: " + file.errorString().toStdString()});
            aside << id;
        }
        if (Status removed = execute(query, u"DELETE FROM motif WHERE id = ?"_s, {id}); !removed)
            return failed(removed.error());
    }
    if (Status committed = transaction.commit(); !committed)
        return failed(committed.error());
    for (const QString& id : std::as_const(aside))
        QFile::remove(asidePath(id));
    return okStatus();
}

// -------------------------------------------------------------- collections

Result<qint64> MotifLibrary::collectionNamed(const QString& name)
{
    const QString clean = cleanMotifText(name, kMaxCollectionLength);
    if (clean.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Enter a name for the collection."};
    QSqlQuery query(m_database.connection());
    if (Status written = execute(query, u"INSERT OR IGNORE INTO collection (name, folded_name) VALUES (?, ?)"_s,
                                 {clean, foldMotifText(clean)});
        !written)
        return written.error();
    if (Status read = execute(query, u"SELECT id FROM collection WHERE folded_name = ?"_s, {foldMotifText(clean)});
        !read)
        return read.error();
    if (!query.next())
        return databaseError(query);
    return query.value(0).toLongLong();
}

Result<qint64> MotifLibrary::createCollection(const QString& name)
{
    const Result<QList<MotifCollection>> existing = collections();
    if (!existing)
        return existing.error();
    const QString folded = foldMotifText(cleanMotifText(name, kMaxCollectionLength));
    if (std::any_of(existing.value().begin(), existing.value().end(),
                    [&](const MotifCollection& c) { return foldMotifText(c.name) == folded; }))
        return Error{ErrorCode::InvalidArgument, "There is already a collection with this name."};
    return collectionNamed(name);
}

Status MotifLibrary::renameCollection(qint64 id, const QString& name)
{
    const QString clean = cleanMotifText(name, kMaxCollectionLength);
    if (clean.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Enter a name for the collection."};
    QSqlQuery query(m_database.connection());
    if (Status read = execute(query, u"SELECT 1 FROM collection WHERE folded_name = ? AND id <> ?"_s,
                              {foldMotifText(clean), id});
        !read)
        return read;
    if (query.next())
        return Error{ErrorCode::InvalidArgument, "There is already a collection with this name."};
    if (Status written = execute(query, u"UPDATE collection SET name = ?, folded_name = ? WHERE id = ?"_s,
                                 {clean, foldMotifText(clean), id});
        !written)
        return written;
    if (query.numRowsAffected() != 1)
        return Error{ErrorCode::InvalidArgument, "The collection no longer exists."};
    return okStatus();
}

Status MotifLibrary::removeCollection(qint64 id)
{
    QSqlQuery query(m_database.connection());
    return execute(query, u"DELETE FROM collection WHERE id = ?"_s, {id});
}

Status MotifLibrary::addToCollection(qint64 collection, const QStringList& ids)
{
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun;
    QSqlQuery query(m_database.connection());
    for (const QString& id : ids) {
        if (Status written = execute(query, u"INSERT OR IGNORE INTO collection_motif (collection, motif) VALUES (?, ?)"_s,
                                     {collection, id});
            !written)
            return written;
    }
    return transaction.commit();
}

Status MotifLibrary::removeFromCollection(qint64 collection, const QStringList& ids)
{
    Transaction transaction(m_database);
    if (Status begun = transaction.status(); !begun)
        return begun;
    QSqlQuery query(m_database.connection());
    for (const QString& id : ids) {
        if (Status removed = execute(query, u"DELETE FROM collection_motif WHERE collection = ? AND motif = ?"_s,
                                     {collection, id});
            !removed)
            return removed;
    }
    return transaction.commit();
}

// -------------------------------------------------------------------- files

Result<QString> MotifLibrary::importImageFile(const QString& path)
{
    const Result<DocumentState> imported = importImage(path);
    if (!imported)
        return imported.error();
    const DocumentState& state = imported.value();
    if (state.size.width > kMaxMotifSide || state.size.height > kMaxMotifSide)
        return Error{ErrorCode::LimitExceeded, "A motif can have at most " + std::to_string(kMaxMotifSide) + " x "
                         + std::to_string(kMaxMotifSide) + " pixels."};
    PixelImage image(state.size);
    state.layers.front().pixels.readRect(Rect::fromSize(state.size), image.pixels.data(), state.size.width);
    MotifDetails details;
    details.name = QFileInfo(path).completeBaseName();
    return add(image, details);
}

Status MotifLibrary::exportPng(const QString& id, const QString& path) const
{
    const Result<QByteArray> data = png(id);
    if (!data)
        return data.error();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data.value()) != data.value().size() || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom
