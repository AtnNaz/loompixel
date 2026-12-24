#pragma once

#include "colors/Color.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace loom {

/// Hash table from colours to small values, for loops over many pixels: one
/// array, linear probing, no removal. Fully transparent colours cannot be keys.
template <typename Value>
class ColorTable {
public:
    ColorTable() : m_slots(std::size_t{1} << kInitialBits) {}

    [[nodiscard]] std::size_t size() const { return m_size; }

    /// Null if the colour is not in the table.
    [[nodiscard]] const Value* find(Rgba8 color) const
    {
        const std::uint32_t key = pack(color);
        for (std::size_t i = home(key);; i = next(i)) {
            if (m_slots[i].key == key)
                return &m_slots[i].value;
            if (m_slots[i].key == 0)
                return nullptr;
        }
    }

    /// The value for the colour, added as Value{} if it is new.
    Value& operator[](Rgba8 color)
    {
        const std::uint32_t key = pack(color);
        std::size_t i = home(key);
        while (m_slots[i].key != key && m_slots[i].key != 0)
            i = next(i);
        if (m_slots[i].key == key)
            return m_slots[i].value;
        if ((m_size + 1) * 2 > m_slots.size()) {
            grow();
            i = home(key);
            while (m_slots[i].key != 0)
                i = next(i);
        }
        ++m_size;
        m_slots[i].key = key;
        return m_slots[i].value;
    }

    /// Makes room for this many colours at once.
    void reserve(std::size_t colors)
    {
        while (colors * 2 > m_slots.size())
            grow();
    }

    void clear()
    {
        m_slots.assign(m_slots.size(), Slot{});
        m_size = 0;
    }

    /// In an order that depends on how the table was filled.
    template <typename Visitor>
    void forEach(const Visitor& visit) const
    {
        for (const Slot& slot : m_slots) {
            if (slot.key != 0)
                visit(unpack(slot.key), slot.value);
        }
    }

private:
    static constexpr int kInitialBits = 8;

    struct Slot {
        std::uint32_t key = 0; ///< 0 would be transparent black: marks a free slot
        Value value{};
    };

    static std::uint32_t pack(Rgba8 c)
    {
        return static_cast<std::uint32_t>(c.r) | static_cast<std::uint32_t>(c.g) << 8
            | static_cast<std::uint32_t>(c.b) << 16 | static_cast<std::uint32_t>(c.a) << 24;
    }
    static Rgba8 unpack(std::uint32_t key)
    {
        return {static_cast<std::uint8_t>(key & 0xFF), static_cast<std::uint8_t>(key >> 8 & 0xFF),
                static_cast<std::uint8_t>(key >> 16 & 0xFF), static_cast<std::uint8_t>(key >> 24)};
    }
    [[nodiscard]] std::size_t home(std::uint32_t key) const { return (key * 0x9E3779B1U) >> m_shift; }
    [[nodiscard]] std::size_t next(std::size_t i) const { return (i + 1) & (m_slots.size() - 1); }

    void grow()
    {
        std::vector<Slot> old(m_slots.size() * 2);
        old.swap(m_slots);
        --m_shift;
        for (Slot& slot : old) {
            if (slot.key == 0)
                continue;
            std::size_t i = home(slot.key);
            while (m_slots[i].key != 0)
                i = next(i);
            m_slots[i] = std::move(slot);
        }
    }

    std::vector<Slot> m_slots;
    std::size_t m_size = 0;
    int m_shift = 32 - kInitialBits;
};

} // namespace loom
