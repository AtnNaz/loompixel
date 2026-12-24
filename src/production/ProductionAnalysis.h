#pragma once

#include "operations/Operation.h"
#include "production/ProductionData.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The formulas, all for one piece without waste unless the name says "order":
//
//   piece area        = width x height, from the pixels and their density
//   colour area       = piece area x colour's share of all pixels
//   tufts per m²      = entered, or one per pixel
//   yarn per tuft     = 2 x pile height + length in the back, or entered
//   yarn per area     = tufts per m² x yarn per tuft, or entered
//   colour length     = piece area x share x yarn per area
//   ground length     = threads per cm x 100 x piece area x (1 + crimp)
//   mass              = length x linear density (tex = g per 1000 m)
//   order quantity    = quantity x pieces x (1 + waste)
//
// With frames of a pile carpet (textile/PileCarpet.h) the tufts follow from the
// pixels, and the yarn that lies dead in the ground is added:
//
//   dead length       = dead tufts x spacing of the tufts along the carpet x (1 + crimp)
//                       ÷ 2 for two carpets face to face, which share the dead yarn
//
//   cost              = order mass x price per kg

namespace loom::production {

enum class ValueKind {
    Measured,    ///< follows from the design alone: pixels and their density
    Entered,     ///< typed in by the user
    Calculated,  ///< an estimate from a formula
    Unavailable, ///< an input is missing
};
[[nodiscard]] const char* kindLabel(ValueKind kind); ///< for the user

/// A value that says where it comes from.
struct Quantity {
    ValueKind kind = ValueKind::Unavailable;
    double value = 0.0;
    std::string unit;
    std::string formula; ///< with the numbers put in, such as "2 × 10 mm + 3 mm = 23 mm"
    /// What to do to get the value, such as "enter the pile height".
    std::vector<std::string> missing;

    [[nodiscard]] bool available() const { return kind != ValueKind::Unavailable; }
};

/// More colours than this are counted together; no yarn chart is that long.
inline constexpr std::size_t kMaxProductionColors = 256;

struct MeasuredColor {
    Rgba8 color; ///< opaque
    std::string name; ///< from the palette, or empty
    std::uint64_t pixels = 0;
    friend bool operator==(const MeasuredColor&, const MeasuredColor&) = default;
};

/// The part of a pile carpet with frames that the analysis needs.
struct PileMeasurement {
    struct Color {
        Rgba8 design;
        std::optional<Rgba8> yarn;    ///< nothing: no pile
        std::optional<double> height; ///< mm, if not that of the whole carpet
        friend bool operator==(const Color&, const Color&) = default;
    };
    struct Dead {
        Rgba8 yarn;
        std::uint64_t tufts = 0; ///< places along its threads where another one makes the pile
        friend bool operator==(const Dead&, const Dead&) = default;
    };
    int frames = 0;
    int tuftsPerPixelX = 1;
    int tuftsPerPixelY = 1;
    bool faceToFace = false;
    std::optional<double> deadCrimp; ///< percent
    std::vector<Color> colors;
    std::vector<Dead> dead;
    std::uint64_t missing = 0;     ///< tufts for which no frame has the yarn
    std::uint64_t substituted = 0; ///< tufts made with a similar yarn
};

/// All that the analysis needs to know about the design. Counting the colours is
/// slow for large designs; everything after that is not.
struct Measurement {
    Size size;
    DesignProperties properties;
    std::size_t layers = 0;
    std::vector<MeasuredColor> colors; ///< most used first, at most kMaxProductionColors
    std::size_t distinctColors = 0;
    std::uint64_t otherPixels = 0;       ///< of the colours not listed
    std::uint64_t transparent = 0;
    std::uint64_t semiTransparent = 0;   ///< counted with their colour as well
    /// Of designs with frames. The colours then include the yarns of the frames that
    /// the design does not use, with no pixels.
    std::optional<PileMeasurement> pile;
    std::string pileProblem; ///< why the frames could not be used

    [[nodiscard]] std::uint64_t totalPixels() const { return static_cast<std::uint64_t>(size.area()); }
};
[[nodiscard]] Result<Measurement> measureDesign(const DocumentState& state, const OperationContext& context = {});

struct ColorResult {
    Rgba8 color;
    std::string name;
    std::uint64_t pixels = 0;
    bool others = false; ///< the colours beyond the limit, together
    bool dead = false;   ///< yarn of this colour that lies in the ground
    bool ownHeight = false; ///< its length does not follow from the yarn per area
    YarnId yarn = kNoChoice; ///< kNoYarn if the ground shows
    double share = 0.0;  ///< of all pixels, 0..1
    Quantity area;       ///< m²
    Quantity length;     ///< m
    Quantity mass;       ///< g
};

struct YarnResult {
    YarnId yarn = 0;
    std::vector<std::size_t> colors; ///< indices into ProductionResult::colors
    bool warp = false;
    bool weft = false;
    Quantity tex;
    Quantity length; ///< m
    Quantity mass;   ///< g
    Quantity orderLength; ///< m
    Quantity orderMass;   ///< kg
    Quantity cost;        ///< in ProductionData::currency
};

/// A text with an optional argument in place of "%1".
struct Message {
    std::string text;
    std::string argument;
    friend bool operator==(const Message&, const Message&) = default;
};

struct ProductionResult {
    Quantity width;  ///< in the design's unit
    Quantity height;
    Quantity area;   ///< m²
    Quantity tuftsPerArea; ///< per m²
    Quantity tufts;        ///< per piece
    Quantity lengthPerTuft; ///< mm
    Quantity lengthPerArea; ///< m/m²
    Quantity warpLength;    ///< m
    Quantity weftLength;
    std::vector<ColorResult> colors;
    std::vector<YarnResult> yarns; ///< in the order of ProductionData::yarns
    Quantity faceMass;     ///< g, all colours
    Quantity massPerArea;  ///< g/m² of all yarn
    Quantity mass;         ///< g, all yarn
    Quantity orderMass;    ///< kg
    Quantity cost;
    std::vector<Message> warnings;
    std::vector<std::string> assumptions;
};

/// `decimalPoint` is used in the formulas.
[[nodiscard]] ProductionResult analyzeProduction(const Measurement& design, const ProductionData& data,
                                                 const std::string& decimalPoint = ".");

/// One line per value with its kind and formula. UTF-8 with a byte order mark,
/// commas, decimal points; texts cannot be taken for formulas by a spreadsheet.
[[nodiscard]] std::string productionCsv(const Measurement& design, const ProductionData& data,
                                        const ProductionResult& result);

/// Shows a number with up to seven significant digits.
[[nodiscard]] std::string shortNumber(double value, const std::string& decimalPoint = ".");

} // namespace loom::production
