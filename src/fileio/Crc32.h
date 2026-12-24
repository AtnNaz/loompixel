#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace loom {

/// CRC-32 as used by zlib and PNG (reflected polynomial 0xEDB88320).
class Crc32 {
public:
    void add(const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i)
            m_state = kTable[(m_state ^ bytes[i]) & 0xFFu] ^ (m_state >> 8);
    }
    [[nodiscard]] std::uint32_t value() const { return m_state ^ 0xFFFFFFFFu; }

private:
    static constexpr std::array<std::uint32_t, 256> kTable = [] {
        std::array<std::uint32_t, 256> table{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit)
                c = (c & 1u) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        return table;
    }();
    std::uint32_t m_state = 0xFFFFFFFFu;
};

} // namespace loom
