#include "colors/Color.h"

namespace loom {
namespace {

int hexDigit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

} // namespace

std::string toHex(Rgba8 color)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text = "#";
    const auto append = [&](std::uint8_t v) {
        text.push_back(digits[v >> 4]);
        text.push_back(digits[v & 15]);
    };
    append(color.r);
    append(color.g);
    append(color.b);
    if (color.a != 255)
        append(color.a);
    return text;
}

std::optional<Rgba8> colorFromHex(std::string_view text)
{
    if (!text.empty() && text.front() == '#')
        text.remove_prefix(1);
    if (text.size() != 6 && text.size() != 8)
        return std::nullopt;
    std::uint8_t channels[4] = {0, 0, 0, 255};
    for (std::size_t i = 0; i < text.size() / 2; ++i) {
        const int high = hexDigit(text[i * 2]);
        const int low = hexDigit(text[i * 2 + 1]);
        if (high < 0 || low < 0)
            return std::nullopt;
        channels[i] = static_cast<std::uint8_t>(high * 16 + low);
    }
    return Rgba8{channels[0], channels[1], channels[2], channels[3]};
}

} // namespace loom
