#pragma once

#include "core/Result.h"
#include "database/Database.h"
#include "motifs/MotifTransform.h"
#include "raster/PixelImage.h"

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

class QSqlQuery;

namespace loom {

/// What the user can say about a motif.
struct MotifDetails {
    QString name;
    QString category; ///< empty: none
    QStringList tags;
    QString notes;
    friend bool operator==(const MotifDetails&, const MotifDetails&) = default;
};

struct MotifInfo {
    QString id;
    MotifDetails details;
    Size size;
    QString createdUtc; ///< ISO 8601
    QString changedUtc;
};

struct MotifCollection {
    qint64 id = 0;
    QString name;
    int count = 0;
};

/// Every condition that is set must hold.
struct MotifFilter {
    QString text; ///< each word must occur in the name, category, tags or notes
    std::optional<QString> category;
    std::optional<QString> tag;
    std::optional<qint64> collection;
};

/// A motif that is about to be added.
struct NewMotif {
    QString id; ///< a new one is made if this is empty, invalid or taken
    MotifDetails details;
    QStringList collections; ///< names; missing ones are created
    QString createdUtc;      ///< empty: now
    QByteArray png;
};

/// The motifs shared by all projects: an index in SQLite and one PNG file per
/// motif, named by its id, in the same folder.
///
/// Belongs to the thread that opened it, because the database does. The user
/// interface goes through MotifLibraryThread.
///
/// A crash can come between a change to a file and the change to the index.
/// Files are therefore written before the index refers to them, and set aside,
/// not deleted, until the index has forgotten them. open() completes or takes
/// back what was interrupted. All changes hold the database's write lock, so two
/// running programs do not repair each other's half-finished work.
class MotifLibrary {
public:
    static constexpr int kThumbnailSide = 128;

    /// What open() found and put right.
    struct Repair {
        int recovered = 0; ///< files without an entry, added again
        int refreshed = 0; ///< files changed outside the library
        int missing = 0;   ///< entries whose file is gone or unreadable. They are
                           ///< hidden, and come back when the file does
        [[nodiscard]] bool isEmpty() const { return recovered + refreshed + missing == 0; }
    };

    [[nodiscard]] static Result<MotifLibrary> open(const QString& directory);
    [[nodiscard]] const Repair& repair() const { return m_repair; }

    // ------------------------------------------------------------- reading
    /// Sorted by name.
    [[nodiscard]] Result<QList<MotifInfo>> find(const MotifFilter& filter = {}) const;
    [[nodiscard]] Result<MotifInfo> info(const QString& id) const;
    [[nodiscard]] Result<PixelImage> image(const QString& id) const;
    [[nodiscard]] Result<QByteArray> png(const QString& id) const;
    /// Ids that do not exist are left out.
    [[nodiscard]] Result<QMap<QString, QImage>> thumbnails(const QStringList& ids) const;
    [[nodiscard]] Result<QStringList> categories() const;
    [[nodiscard]] Result<QStringList> tags() const;
    [[nodiscard]] Result<QList<MotifCollection>> collections() const;
    [[nodiscard]] Result<QStringList> collectionsOf(const QString& id) const; ///< names

    // ------------------------------------------------------------- motifs
    [[nodiscard]] Result<QString> add(const PixelImage& image, const MotifDetails& details);
    /// Adds all or none. Returns the ids.
    [[nodiscard]] Result<QStringList> add(const QList<NewMotif>& motifs);
    [[nodiscard]] Status setDetails(const QString& id, const MotifDetails& details);
    /// Copies details and collections as well. Returns the new id.
    [[nodiscard]] Result<QString> duplicate(const QString& id, const QString& name);
    /// Replaces the motif's pixels, or makes a new motif when `name` is given.
    /// Returns the id of the result.
    [[nodiscard]] Result<QString> transform(const QString& id, const MotifTransform& transform,
                                            const std::optional<QString>& name = std::nullopt);
    [[nodiscard]] Status remove(const QStringList& ids);

    // ------------------------------------------------------------- collections
    /// Names are unique, regardless of case.
    [[nodiscard]] Result<qint64> createCollection(const QString& name);
    [[nodiscard]] Status renameCollection(qint64 id, const QString& name);
    /// The motifs stay in the library.
    [[nodiscard]] Status removeCollection(qint64 id);
    [[nodiscard]] Status addToCollection(qint64 collection, const QStringList& ids);
    [[nodiscard]] Status removeFromCollection(qint64 collection, const QStringList& ids);

    // ------------------------------------------------------------- files
    /// Adds an image in any format that importImage() reads.
    [[nodiscard]] Result<QString> importImageFile(const QString& path);
    [[nodiscard]] Status exportPng(const QString& id, const QString& path) const;

private:
    MotifLibrary(Database database, QString directory);
    [[nodiscard]] Status repairFiles();
    [[nodiscard]] QString filePath(const QString& id) const;
    [[nodiscard]] Status writeFile(const QString& id, const QByteArray& png) const;
    /// Writes the row of a motif whose file is already in place.
    [[nodiscard]] Status writeRow(const NewMotif& motif, const PixelImage& image);
    [[nodiscard]] Status writeTags(const QString& id, const QStringList& tags);
    /// Brings size, thumbnail and time stamp in line with the file.
    [[nodiscard]] Status writePixelInfo(const QString& id, const PixelImage& image);
    [[nodiscard]] Result<qint64> collectionNamed(const QString& name);

    Database m_database;
    QString m_directory;
    Repair m_repair;
};

/// Trims, shortens and removes duplicates. The name may become empty.
[[nodiscard]] MotifDetails cleanMotifDetails(const MotifDetails& details);

/// Lower case without accents, and with the Turkish dotless i as i, so that
/// "cicek" finds "Çiçek" and "isik" finds "IŞIK".
[[nodiscard]] QString foldMotifText(const QString& text);

} // namespace loom
