#pragma once

#include <QSaveFile>

namespace loom {

/// A QSaveFile for every file that LoomPixel writes. Windows refuses to replace
/// a file while another program reads it, as virus scanners, search indexers and
/// cloud folders do for a moment after each change. commit() waits for them.
class SaveFile final : public QSaveFile {
public:
    using QSaveFile::QSaveFile;

    /// Like QSaveFile::commit(). May block for up to two seconds.
    bool commit();
};

/// Writes a whole file at once. Another program may open the old one in the moment
/// between the waiting and the replacing, so this tries a few times. Returns what went
/// wrong at last, or a null string.
[[nodiscard]] QString saveWholeFile(const QString& path, const QByteArray& data);

} // namespace loom
