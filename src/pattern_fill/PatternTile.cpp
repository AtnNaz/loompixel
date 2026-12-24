#include "pattern_fill/PatternTile.h"

#include "operations/Operation.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace loom {
namespace {

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::size_t kMaxPalette = 256;

Error corrupt() { return {ErrorCode::CorruptData, "The pattern data is damaged."}; }
Error badSize()
{
    return {ErrorCode::LimitExceeded, "A pattern may have at most 2048 pixels on a side and 1048576 in total."};
}

bool isAllowed(Size size)
{
    return !size.isEmpty() && size.width <= kMaxPatternSide && size.height <= kMaxPatternSide
        && size.area() <= kMaxPatternPixels;
}

std::string toBase64(const std::vector<std::uint8_t>& bytes)
{
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::size_t count = std::min<std::size_t>(3, bytes.size() - i);
        std::uint32_t group = 0;
        for (std::size_t j = 0; j < 3; ++j)
            group = group << 8 | (j < count ? bytes[i + j] : 0u);
        for (std::size_t j = 0; j < 4; ++j)
            text += j <= count ? kAlphabet[(group >> (18 - 6 * j)) & 63u] : '=';
    }
    return text;
}

std::optional<std::vector<std::uint8_t>> fromBase64(std::string_view text)
{
    if (text.size() % 4 != 0)
        return std::nullopt;
    std::array<int, 256> values{};
    values.fill(-1);
    for (std::size_t i = 0; i < kAlphabet.size(); ++i)
        values[static_cast<unsigned char>(kAlphabet[i])] = static_cast<int>(i);

    std::vector<std::uint8_t> bytes;
    bytes.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4) {
        std::size_t padding = 0;
        if (i + 4 == text.size())
            padding = text[i + 3] != '=' ? 0 : (text[i + 2] != '=' ? 1 : 2);
        std::uint32_t group = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            const int value = j < 4 - padding ? values[static_cast<unsigned char>(text[i + j])] : 0;
            if (value < 0)
                return std::nullopt;
            group = group << 6 | static_cast<std::uint32_t>(value);
        }
        // Unused bits must be 0, so that a pattern has only one spelling.
        if ((padding == 1 && (group & 0xFFu) != 0) || (padding == 2 && (group & 0xFFFFu) != 0))
            return std::nullopt;
        for (std::size_t j = 0; j < 3 - padding; ++j)
            bytes.push_back(static_cast<std::uint8_t>(group >> (16 - 8 * j)));
    }
    return bytes;
}

std::string toHex8(Rgba8 color)
{
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string text;
    for (const std::uint8_t part : {color.r, color.g, color.b, color.a}) {
        text += kDigits[part >> 4];
        text += kDigits[part & 15];
    }
    return text;
}

/// A decimal number without sign, spaces or leading zeros.
std::optional<int> parseSide(std::string_view text)
{
    int value = 0;
    const char* end = text.data() + text.size();
    if (text.empty() || text.front() < '1' || text.front() > '9')
        return std::nullopt;
    const auto [stop, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || stop != end)
        return std::nullopt;
    return value;
}

} // namespace

Result<std::string> encodePattern(const PixelImage& pattern)
{
    if (pattern.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The pattern is empty."};
    if (!isAllowed(pattern.size))
        return badSize();

    std::vector<Rgba8> palette;
    std::unordered_map<std::uint32_t, std::uint8_t> places;
    for (const Rgba8 color : pattern.pixels) {
        if (places.try_emplace(std::bit_cast<std::uint32_t>(color), static_cast<std::uint8_t>(palette.size())).second) {
            if (palette.size() == kMaxPalette) {
                palette.clear();
                break;
            }
            palette.push_back(color);
        }
    }

    std::vector<std::uint8_t> runs;
    for (std::size_t i = 0; i < pattern.pixels.size();) {
        const Rgba8 color = pattern.pixels[i];
        std::size_t end = i + 1;
        while (end < pattern.pixels.size() && pattern.pixels[end] == color)
            ++end;
        if (palette.empty())
            runs.insert(runs.end(), {color.r, color.g, color.b, color.a});
        else
            runs.push_back(places.at(std::bit_cast<std::uint32_t>(color)));
        std::size_t rest = end - i - 1;
        for (; rest >= 128; rest >>= 7)
            runs.push_back(static_cast<std::uint8_t>(128 | (rest & 127)));
        runs.push_back(static_cast<std::uint8_t>(rest));
        i = end;
    }

    std::string text = "LP1;" + std::to_string(pattern.size.width) + 'x' + std::to_string(pattern.size.height) + ';';
    for (std::size_t i = 0; i < palette.size(); ++i) {
        if (i > 0)
            text += ',';
        text += toHex8(palette[i]);
    }
    text += ';';
    text += toBase64(runs);
    return text;
}

Result<PixelImage> decodePattern(std::string_view text)
{
    if (text.empty())
        return Error{ErrorCode::InvalidArgument, "Define a pattern first."};
    std::array<std::string_view, 4> parts;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::size_t end = text.find(';');
        if ((end == std::string_view::npos) != (i + 1 == parts.size()))
            return corrupt();
        parts[i] = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    if (parts[0] != "LP1")
        return corrupt();

    const std::size_t cross = parts[1].find('x');
    if (cross == std::string_view::npos)
        return corrupt();
    const std::optional<int> width = parseSide(parts[1].substr(0, cross));
    const std::optional<int> height = parseSide(parts[1].substr(cross + 1));
    if (!width || !height)
        return corrupt();
    const Size size{*width, *height};
    if (!isAllowed(size))
        return badSize();

    std::vector<Rgba8> palette;
    for (std::string_view list = parts[2]; !list.empty();) {
        const std::string_view entry = list.substr(0, 8);
        const std::optional<Rgba8> color = colorFromHex(entry);
        // colorFromHex() also takes six digits, lower case and a leading '#'.
        if (!color || toHex8(*color) != entry || palette.size() == kMaxPalette)
            return corrupt();
        palette.push_back(*color);
        list.remove_prefix(8);
        if (list.empty())
            break;
        if (list.front() != ',' || list.size() == 1)
            return corrupt();
        list.remove_prefix(1);
    }

    const std::optional<std::vector<std::uint8_t>> runs = fromBase64(parts[3]);
    if (!runs)
        return corrupt();
    PixelImage image(size);
    std::size_t filled = 0;
    const std::size_t colorBytes = palette.empty() ? 4 : 1;
    for (std::size_t at = 0; at < runs->size();) {
        const std::uint8_t* bytes = runs->data() + at;
        if (runs->size() - at <= colorBytes)
            return corrupt();
        if (!palette.empty() && bytes[0] >= palette.size())
            return corrupt();
        const Rgba8 color = palette.empty() ? Rgba8{bytes[0], bytes[1], bytes[2], bytes[3]} : palette[bytes[0]];
        at += colorBytes;
        std::size_t length = 0;
        for (unsigned shift = 0;; shift += 7) {
            if (at == runs->size() || shift > 21) // four digits reach beyond the largest pattern
                return corrupt();
            const std::uint8_t digit = (*runs)[at++];
            length |= static_cast<std::size_t>(digit & 127) << shift;
            if (digit < 128) {
                if (digit == 0 && shift > 0)
                    return corrupt(); // a leading zero
                break;
            }
        }
        ++length;
        if (length > image.pixels.size() - filled)
            return corrupt();
        std::fill_n(image.pixels.begin() + static_cast<std::ptrdiff_t>(filled), length, color);
        filled += length;
    }
    if (filled != image.pixels.size())
        return corrupt();
    return image;
}

Result<PixelImage> patternFromDesign(const DocumentState& state)
{
    const Rect area = selectionBounds(state);
    if (area.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Nothing is selected."};
    if (!isAllowed(area.size()))
        return badSize();
    PixelImage image(area.size());
    compositeStraight(state, area, image.pixels.data(), area.width);
    if (state.selection) {
        std::vector<std::uint8_t> coverage(image.pixels.size());
        state.selection->readRect(area, coverage.data(), area.width);
        for (std::size_t i = 0; i < coverage.size(); ++i) {
            if (coverage[i] < 128)
                image.pixels[i] = kTransparent;
        }
    }
    return image;
}

} // namespace loom
