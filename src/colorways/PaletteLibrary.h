#pragma once

#include "colorways/LibraryPalette.h"
#include "core/Result.h"
#include "database/Database.h"

#include <QString>

#include <cstdint>
#include <vector>

namespace loom {

/// The user's palettes and colour books, shared by all designs and stored in one
/// SQLite file. Belongs to the thread that opened it. Names are unique.
class PaletteLibrary {
public:
    struct Summary {
        std::int64_t id = 0;
        QString name;
        bool isBook = false;
        int colorCount = 0;
        std::vector<Rgba8> firstColors; ///< for a small preview
    };

    [[nodiscard]] static Result<PaletteLibrary> open(const QString& path = defaultPath());
    /// "colors.db" in the folder for libraries.
    [[nodiscard]] static QString defaultPath();

    /// Sorted by name. With a search text, only palettes that contain it in
    /// their name or notes, or in any text or hex value of a colour.
    [[nodiscard]] Result<std::vector<Summary>> list(const QString& search = {}) const;
    [[nodiscard]] Result<LibraryPalette> load(std::int64_t id) const;

    /// Stores a new palette, with a number added to its name if that is taken.
    [[nodiscard]] Result<std::int64_t> add(const LibraryPalette& palette);
    /// Replaces the palette with the same id as a whole.
    [[nodiscard]] Status update(const LibraryPalette& palette);
    [[nodiscard]] Status rename(std::int64_t id, const QString& name);
    [[nodiscard]] Result<std::int64_t> duplicate(std::int64_t id);
    [[nodiscard]] Status remove(std::int64_t id);

private:
    explicit PaletteLibrary(Database database) : m_database(std::move(database)) {}
    [[nodiscard]] Status writeColors(const LibraryPalette& palette, std::int64_t id);
    [[nodiscard]] Result<QString> freeName(const QString& wanted) const;
    template <typename Change>
    [[nodiscard]] Status inTransaction(const Change& change);

    Database m_database;
};

} // namespace loom
