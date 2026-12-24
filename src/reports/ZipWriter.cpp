#include "reports/ZipWriter.h"

#include "fileio/Crc32.h"

#include <cstddef>
#include <utility>

namespace loom::reports {
namespace {

constexpr std::uint16_t kVersion = 20;        // deflate and folders
constexpr std::uint16_t kUtf8Names = 1 << 11;
constexpr std::uint16_t kDeflate = 8;
// The same archive for the same content: no real time, but the earliest one.
constexpr std::uint16_t kTime = 0;
constexpr std::uint16_t kDate = 1 << 5 | 1;

void put16(QByteArray& out, std::uint16_t value)
{
    out.append(static_cast<char>(value & 0xFF)).append(static_cast<char>(value >> 8));
}
void put32(QByteArray& out, std::uint32_t value)
{
    put16(out, static_cast<std::uint16_t>(value & 0xFFFF));
    put16(out, static_cast<std::uint16_t>(value >> 16));
}

} // namespace

void ZipWriter::add(const QString& name, const QByteArray& content)
{
    Entry entry;
    entry.name = name.toUtf8();
    entry.offset = static_cast<std::uint32_t>(m_data.size());
    entry.size = static_cast<std::uint32_t>(content.size());
    Crc32 crc;
    crc.add(content.constData(), static_cast<std::size_t>(content.size()));
    entry.crc = crc.value();

    // qCompress() gives 4 bytes of length and a zlib stream. ZIP wants the bare
    // deflate data: without 2 bytes of header and 4 of checksum.
    QByteArray packed = qCompress(content, 6);
    packed = packed.size() > 10 ? packed.mid(6, packed.size() - 10) : QByteArray();
    const bool worthIt = !packed.isEmpty() && packed.size() < content.size();
    entry.method = worthIt ? kDeflate : std::uint16_t{0};
    const QByteArray& stored = worthIt ? packed : content;
    entry.packed = static_cast<std::uint32_t>(stored.size());

    put32(m_data, 0x04034B50);
    put16(m_data, kVersion);
    put16(m_data, kUtf8Names);
    put16(m_data, entry.method);
    put16(m_data, kTime);
    put16(m_data, kDate);
    put32(m_data, entry.crc);
    put32(m_data, entry.packed);
    put32(m_data, entry.size);
    put16(m_data, static_cast<std::uint16_t>(entry.name.size()));
    put16(m_data, 0);
    m_data += entry.name;
    m_data += stored;
    m_entries << entry;
}

QByteArray ZipWriter::finish()
{
    const auto start = static_cast<std::uint32_t>(m_data.size());
    for (const Entry& entry : m_entries) {
        put32(m_data, 0x02014B50);
        put16(m_data, kVersion);
        put16(m_data, kVersion);
        put16(m_data, kUtf8Names);
        put16(m_data, entry.method);
        put16(m_data, kTime);
        put16(m_data, kDate);
        put32(m_data, entry.crc);
        put32(m_data, entry.packed);
        put32(m_data, entry.size);
        put16(m_data, static_cast<std::uint16_t>(entry.name.size()));
        put16(m_data, 0); // extra field
        put16(m_data, 0); // comment
        put16(m_data, 0); // disk
        put16(m_data, 0); // internal attributes
        put32(m_data, 0); // external attributes
        put32(m_data, entry.offset);
        m_data += entry.name;
    }
    const auto length = static_cast<std::uint32_t>(m_data.size()) - start;
    put32(m_data, 0x06054B50);
    put16(m_data, 0);
    put16(m_data, 0);
    put16(m_data, static_cast<std::uint16_t>(m_entries.size()));
    put16(m_data, static_cast<std::uint16_t>(m_entries.size()));
    put32(m_data, length);
    put32(m_data, start);
    put16(m_data, 0);
    m_entries.clear();
    return std::exchange(m_data, {});
}

} // namespace loom::reports
