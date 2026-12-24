#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <cstdint>

namespace loom::reports {

/// Builds a ZIP archive in memory, as needed for Office files: no encryption,
/// no ZIP64, at most 65535 entries and 4 GB.
class ZipWriter {
public:
    /// `name` is a relative path with forward slashes.
    void add(const QString& name, const QByteArray& content);
    [[nodiscard]] QByteArray finish();

private:
    struct Entry {
        QByteArray name;
        std::uint32_t crc = 0;
        std::uint32_t packed = 0;
        std::uint32_t size = 0;
        std::uint32_t offset = 0;
        std::uint16_t method = 0;
    };
    QByteArray m_data;
    QList<Entry> m_entries;
};

} // namespace loom::reports
