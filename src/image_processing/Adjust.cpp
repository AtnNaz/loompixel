// Adjustments that treat every pixel by itself. Transparency never changes.

#include "image_processing/BlockFilter.h"
#include "image_processing/Groups.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace loom::image {
namespace {

using ByteTable = std::array<std::uint8_t, 256>;

template <typename Function>
ByteTable tableOf(const Function& function)
{
    ByteTable table{};
    for (std::size_t i = 0; i < table.size(); ++i)
        table[i] = toByte(function(static_cast<double>(i)));
    return table;
}

Result<DocumentState> mapChannels(DocumentState state, const ByteTable& red, const ByteTable& green,
                                  const ByteTable& blue, const OperationContext& context)
{
    return mapLayerColors(
        std::move(state), [&](Rgba8 c) { return Rgba8{red[c.r], green[c.g], blue[c.b], c.a}; }, context);
}

Result<DocumentState> brightnessContrast(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const double shift = values.integer("brightness") * 2.55;
    const int contrast = values.integer("contrast");
    // -100 leaves plain grey; +100 leaves only the darkest and lightest values.
    const double slope = contrast <= 0 ? (100.0 + contrast) / 100.0 : 100.0 / std::max(100.0 - contrast, 0.4);
    const ByteTable table = tableOf([&](double v) { return (v - 127.5) * slope + 127.5 + shift; });
    return mapChannels(std::move(state), table, table, table, context);
}

/// Spreads black..white over the whole range.
ByteTable levelsTable(int black, int white, double gamma)
{
    return tableOf([=](double v) {
        const double t = std::clamp((v - black) / (white - black), 0.0, 1.0);
        return 255.0 * (gamma == 1.0 ? t : std::pow(t, 1.0 / gamma));
    });
}

Result<DocumentState> levels(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int black = values.integer("black");
    const int white = values.integer("white");
    if (black >= white)
        return Error{ErrorCode::InvalidArgument, "The white point must be higher than the black point."};
    const ByteTable table = levelsTable(black, white, values.real("gamma"));
    const ByteTable same = tableOf([](double v) { return v; });
    const std::string channel = values.text("channel");
    const auto pick = [&](const char* name) { return channel == "all" || channel == name ? table : same; };
    return mapChannels(std::move(state), pick("red"), pick("green"), pick("blue"), context);
}

/// The range that remains after leaving out `share` of the pixels at each end.
ByteTable stretchTable(const Histograms::Channel& histogram, std::uint64_t pixels, double share)
{
    const auto skip = static_cast<std::uint64_t>(static_cast<double>(pixels) * share);
    int low = 0;
    int high = 255;
    for (std::uint64_t seen = histogram[0]; seen <= skip && low < 255;)
        seen += histogram[static_cast<std::size_t>(++low)];
    for (std::uint64_t seen = histogram[255]; seen <= skip && high > 0;)
        seen += histogram[static_cast<std::size_t>(--high)];
    if (low >= high) // a single value: nothing to stretch
        return levelsTable(0, 255, 1.0);
    return levelsTable(low, high, 1.0);
}

Result<DocumentState> autoContrast(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Result<Histograms> histograms = layerHistograms(state, context, 0.5);
    if (!histograms)
        return histograms.error();
    const Histograms& h = histograms.value();
    if (h.pixels == 0)
        return state;
    const double share = values.real("clip") / 100.0;
    if (values.text("mode") == "channels") {
        return mapChannels(std::move(state), stretchTable(h.red, h.pixels, share),
                           stretchTable(h.green, h.pixels, share), stretchTable(h.blue, h.pixels, share), context);
    }
    const ByteTable table = stretchTable(h.grey, h.pixels, share);
    return mapChannels(std::move(state), table, table, table, context);
}

using Matrix = std::array<std::array<double, 3>, 3>;

Matrix multiply(const Matrix& a, const Matrix& b)
{
    Matrix result{};
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            for (std::size_t k = 0; k < 3; ++k)
                result[i][j] += a[i][k] * b[k][j];
        }
    }
    return result;
}

/// All of it is linear, so one matrix does it without rounding in between.
/// Hue and saturation are the matrices of the SVG filter feColorMatrix, which
/// keep greys and their brightness.
Matrix correctionMatrix(double temperature, double tint, double saturation, double hueDegrees)
{
    constexpr double kRed = 0.213;
    constexpr double kGreen = 0.715;
    constexpr double kBlue = 0.072;
    double red = 1.0 + 0.3 * temperature;
    double green = 1.0 - 0.3 * tint;
    double blue = 1.0 - 0.3 * temperature;
    const double brightness = kRed * red + kGreen * green + kBlue * blue;
    red /= brightness;
    green /= brightness;
    blue /= brightness;
    const Matrix balance{{{red, 0, 0}, {0, green, 0}, {0, 0, blue}}};

    const double s = 1.0 + saturation;
    const Matrix saturate{{{kRed + (1 - kRed) * s, kGreen * (1 - s), kBlue * (1 - s)},
                           {kRed * (1 - s), kGreen + (1 - kGreen) * s, kBlue * (1 - s)},
                           {kRed * (1 - s), kGreen * (1 - s), kBlue + (1 - kBlue) * s}}};

    const double angle = hueDegrees * std::numbers::pi / 180.0;
    const double c = std::cos(angle);
    const double n = std::sin(angle);
    const Matrix rotate{{{0.213 + c * 0.787 - n * 0.213, 0.715 - c * 0.715 - n * 0.715, 0.072 - c * 0.072 + n * 0.928},
                         {0.213 - c * 0.213 + n * 0.143, 0.715 + c * 0.285 + n * 0.140, 0.072 - c * 0.072 - n * 0.283},
                         {0.213 - c * 0.213 - n * 0.787, 0.715 - c * 0.715 + n * 0.715, 0.072 + c * 0.928 + n * 0.072}}};
    return multiply(rotate, multiply(saturate, balance));
}

Result<DocumentState> colorCorrection(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Matrix m = correctionMatrix(values.integer("temperature") / 100.0, values.integer("tint") / 100.0,
                                      values.integer("saturation") / 100.0, values.integer("hue"));
    return mapLayerColors(
        std::move(state),
        [&m](Rgba8 c) {
            const auto channel = [&](std::size_t i) { return toByte(m[i][0] * c.r + m[i][1] * c.g + m[i][2] * c.b); };
            return Rgba8{channel(0), channel(1), channel(2), c.a};
        },
        context);
}

Result<DocumentState> greyscale(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const std::string method = values.text("method");
    const auto grey = [](int value, std::uint8_t alpha) {
        const auto v = static_cast<std::uint8_t>(value);
        return Rgba8{v, v, v, alpha};
    };
    if (method == "average")
        return mapLayerColors(
            std::move(state), [&](Rgba8 c) { return grey((c.r + c.g + c.b + 1) / 3, c.a); }, context);
    if (method == "lightness")
        return mapLayerColors(
            std::move(state),
            [&](Rgba8 c) { return grey((std::max({c.r, c.g, c.b}) + std::min({c.r, c.g, c.b}) + 1) / 2, c.a); }, context);
    return mapLayerColors(std::move(state), [&](Rgba8 c) { return grey(greyOf(c), c.a); }, context);
}

Result<DocumentState> invert(DocumentState state, const ParamSet&, const OperationContext& context)
{
    const ByteTable table = tableOf([](double v) { return 255.0 - v; });
    return mapChannels(std::move(state), table, table, table, context);
}

} // namespace

void addAdjustments(OperationRegistry& registry)
{
    addLayerOperation(registry, "image.brightnessContrast", "Brightness and Contrast",
                      {ParamSpec::integer("brightness", "Brightness", 0, -100, 100, " %"),
                       ParamSpec::integer("contrast", "Contrast", 0, -100, 100, " %")},
                      brightnessContrast);
    addLayerOperation(
        registry, "image.levels", "Levels",
        {ParamSpec::choice("channel", "Channel", "all",
                           {{"all", "All"}, {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}}),
         ParamSpec::integer("black", "Black point", 0, 0, 254).withHelp("This value and darker ones become black."),
         ParamSpec::integer("white", "White point", 255, 1, 255).withHelp("This value and lighter ones become white."),
         ParamSpec::real("gamma", "Gamma", 1.0, 0.1, 10.0, 2).withHelp("Above 1, the middle values become lighter.")},
        levels);
    addLayerOperation(
        registry, "image.autoContrast", "Automatic Contrast",
        {ParamSpec::choice("mode", "Stretch", "brightness",
                           {{"brightness", "All channels alike"}, {"channels", "Each channel by itself"}})
             .withHelp("Each channel by itself also removes a colour cast."),
         ParamSpec::real("clip", "Ignore", 0.5, 0.0, 20.0, 1, " %")
             .withHelp("Share of the darkest and of the lightest pixels that may become plain black or white.")},
        autoContrast);
    addLayerOperation(registry, "image.colorCorrection", "Colour Correction",
                      {ParamSpec::integer("temperature", "Temperature", 0, -100, 100)
                           .withHelp("Negative values are cooler (blue), positive ones warmer (orange)."),
                       ParamSpec::integer("tint", "Tint", 0, -100, 100)
                           .withHelp("Negative values are greener, positive ones more magenta."),
                       ParamSpec::integer("saturation", "Saturation", 0, -100, 100, " %"),
                       ParamSpec::integer("hue", "Hue", 0, -180, 180, "°")},
                      colorCorrection);
    addLayerOperation(registry, "image.greyscale", "Greyscale",
                      {ParamSpec::choice("method", "Brightness from", "perceived",
                                         {{"perceived", "Perceived brightness"},
                                          {"average", "Average of the channels"},
                                          {"lightness", "Middle of the highest and lowest channel"}})},
                      greyscale);
    addLayerOperation(registry, "image.invert", "Invert Colours", {}, invert);
}

} // namespace loom::image
