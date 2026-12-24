#include "simulation/LinearColor.h"

#include <cmath>

namespace loom::simulation {

const std::array<float, 256>& linearTable()
{
    static const std::array<float, 256> table = [] {
        std::array<float, 256> result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            const double v = static_cast<double>(i) / 255.0;
            result[i] = static_cast<float>(v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
        }
        return result;
    }();
    return table;
}

const std::array<std::uint8_t, 65536>& encodingTable()
{
    static const std::array<std::uint8_t, 65536> table = [] {
        std::array<std::uint8_t, 65536> result{};
        for (std::size_t i = 0; i < result.size(); ++i) {
            const double v = static_cast<double>(i) / 65535.0;
            const double encoded = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
            result[i] = static_cast<std::uint8_t>(encoded * 255.0 + 0.5);
        }
        return result;
    }();
    return table;
}

} // namespace loom::simulation
