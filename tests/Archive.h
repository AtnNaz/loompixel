#pragma once

// Independent readers for files that the program writes: deflate, ZIP and the
// streams of a PDF. Slow and strict; they share no code with the writers.

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace loom::test {

class Inflater {
public:
    /// Bare deflate data. Throws std::runtime_error if it is broken.
    static QByteArray inflate(const QByteArray& data)
    {
        Inflater inflater(data);
        while (!inflater.block()) {
        }
        return inflater.m_out;
    }

private:
    struct Codes {
        std::array<int, 16> count{};
        std::vector<int> symbols;
    };

    explicit Inflater(const QByteArray& data) : m_data(data) {}

    int bit()
    {
        if (m_position >= m_data.size() * 8)
            throw std::runtime_error("deflate data ends early");
        const int value = static_cast<unsigned char>(m_data[m_position / 8]) >> (m_position % 8) & 1;
        ++m_position;
        return value;
    }
    int bits(int count)
    {
        int value = 0;
        for (int i = 0; i < count; ++i)
            value |= bit() << i;
        return value;
    }
    static Codes codes(const std::vector<int>& lengths)
    {
        Codes result;
        for (const int length : lengths)
            ++result.count[static_cast<std::size_t>(length)];
        result.count[0] = 0;
        for (int length = 1; length < 16; ++length) {
            for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
                if (lengths[symbol] == length)
                    result.symbols.push_back(static_cast<int>(symbol));
            }
        }
        return result;
    }
    int symbol(const Codes& codes)
    {
        int code = 0;
        int first = 0;
        int index = 0;
        for (std::size_t length = 1; length < 16; ++length) {
            code |= bit();
            const int count = codes.count[length];
            if (code - first < count)
                return codes.symbols[static_cast<std::size_t>(index + code - first)];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        throw std::runtime_error("unknown deflate code");
    }
    bool block()
    {
        const bool last = bit() == 1;
        const int type = bits(2);
        if (type == 0) {
            m_position = (m_position + 7) / 8 * 8;
            const int length = bits(16);
            if ((bits(16) ^ 0xFFFF) != length)
                throw std::runtime_error("bad stored block");
            for (int i = 0; i < length; ++i)
                m_out += static_cast<char>(bits(8));
            return last;
        }
        std::vector<int> literals;
        std::vector<int> distances(30, 5);
        if (type == 1) {
            literals.assign(288, 8);
            std::fill(literals.begin() + 144, literals.begin() + 256, 9);
            std::fill(literals.begin() + 256, literals.begin() + 280, 7);
        } else if (type == 2) {
            const int literalCount = bits(5) + 257;
            const int distanceCount = bits(5) + 1;
            const int lengthCount = bits(4) + 4;
            static constexpr std::array<std::size_t, 19> kOrder{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            std::vector<int> lengths(19, 0);
            for (int i = 0; i < lengthCount; ++i)
                lengths[kOrder[static_cast<std::size_t>(i)]] = bits(3);
            const Codes lengthCodes = codes(lengths);
            std::vector<int> all;
            while (static_cast<int>(all.size()) < literalCount + distanceCount) {
                const int value = symbol(lengthCodes);
                if (value < 16) {
                    all.push_back(value);
                    continue;
                }
                const int repeated = value == 16 ? all.at(all.size() - 1) : 0;
                const int times = value == 16 ? 3 + bits(2) : value == 17 ? 3 + bits(3) : 11 + bits(7);
                all.insert(all.end(), static_cast<std::size_t>(times), repeated);
            }
            literals.assign(all.begin(), all.begin() + literalCount);
            distances.assign(all.begin() + literalCount, all.end());
        } else {
            throw std::runtime_error("bad block type");
        }
        static constexpr std::array<int, 29> kLengths{3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr std::array<int, 30> kDistances{1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                                        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        const Codes literalCodes = codes(literals);
        const Codes distanceCodes = codes(distances);
        for (int value = symbol(literalCodes); value != 256; value = symbol(literalCodes)) {
            if (value < 256) {
                m_out += static_cast<char>(value);
                continue;
            }
            const int index = value - 257;
            const int length = kLengths.at(static_cast<std::size_t>(index)) + bits(index < 8 || index == 28 ? 0 : (index - 4) / 4);
            const int code = symbol(distanceCodes);
            const int distance = kDistances.at(static_cast<std::size_t>(code)) + bits(code < 4 ? 0 : (code - 2) / 2);
            if (distance > m_out.size())
                throw std::runtime_error("bad distance");
            for (int i = 0; i < length; ++i)
                m_out += m_out[m_out.size() - distance];
        }
        return last;
    }

    const QByteArray& m_data;
    qsizetype m_position = 0;
    QByteArray m_out;
};

inline std::uint32_t slowCrc32(const QByteArray& data)
{
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char c : data) {
        crc ^= static_cast<unsigned char>(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ ((crc & 1u) != 0 ? 0xEDB88320u : 0u);
    }
    return ~crc;
}

/// Reads through the central directory and compares it with the local headers.
/// Throws if anything does not fit.
inline QMap<QString, QByteArray> unzip(const QByteArray& zip)
{
    const auto number = [&zip](qsizetype at, int bytes) {
        std::uint32_t value = 0;
        for (int i = 0; i < bytes; ++i)
            value |= std::uint32_t{static_cast<unsigned char>(zip.at(at + i))} << (8 * i);
        return value;
    };
    const auto expect = [](bool condition) {
        if (!condition)
            throw std::runtime_error("inconsistent ZIP archive");
    };
    const qsizetype end = zip.size() - 22;
    expect(end >= 0 && number(end, 4) == 0x06054B50);
    const auto count = static_cast<int>(number(end + 10, 2));
    qsizetype at = number(end + 16, 4);
    expect(at + number(end + 12, 4) == end);
    QMap<QString, QByteArray> files;
    qsizetype expectedOffset = 0;
    for (int i = 0; i < count; ++i) {
        expect(number(at, 4) == 0x02014B50);
        const std::uint32_t method = number(at + 10, 2);
        const std::uint32_t crc = number(at + 16, 4);
        const qsizetype packed = number(at + 20, 4);
        const qsizetype size = number(at + 24, 4);
        const qsizetype nameLength = number(at + 28, 2);
        const qsizetype local = number(at + 42, 4);
        const QByteArray name = zip.mid(at + 46, nameLength);
        expect(local == expectedOffset && number(local, 4) == 0x04034B50);
        expect(zip.mid(local + 4, 26) == zip.mid(at + 6, 26)); // version to extra length
        expect(zip.mid(local + 30, nameLength) == name);
        const QByteArray data = zip.mid(local + 30 + nameLength, packed);
        const QByteArray content = method == 8 ? Inflater::inflate(data) : data;
        expect((method == 0 || method == 8) && content.size() == size && slowCrc32(content) == crc);
        expect(!files.contains(QString::fromUtf8(name)));
        files.insert(QString::fromUtf8(name), content);
        expectedOffset = local + 30 + nameLength + packed;
        at += 46 + nameLength;
    }
    expect(at == end);
    return files;
}

/// The unpacked content of every deflated stream of a PDF.
inline QList<QByteArray> pdfStreams(const QByteArray& pdf)
{
    QList<QByteArray> streams;
    for (qsizetype at = pdf.indexOf("stream\n"); at >= 0; at = pdf.indexOf("stream\n", at + 7)) {
        const qsizetype end = pdf.indexOf("endstream", at);
        const qsizetype dictionary = pdf.lastIndexOf("obj", at);
        if (end < 0 || !pdf.mid(dictionary, at - dictionary).contains("FlateDecode"))
            continue;
        streams << Inflater::inflate(pdf.mid(at + 7 + 2, end - at - 9)); // without the zlib header
        at = end;
    }
    return streams;
}

} // namespace loom::test
