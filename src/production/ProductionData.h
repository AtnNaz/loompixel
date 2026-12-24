#pragma once

#include "colors/Color.h"
#include "core/Result.h"
#include "document/DocumentState.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// What the user enters about making a design, and what follows from it.
///
/// Nothing here has a made-up default: a value that was not entered is absent,
/// and everything that depends on it is reported as not available.
namespace loom::production {

enum class Construction { Unspecified, PileCarpet, Tufted, FlatWoven, Other };

/// How the fineness of a yarn is stated. For plied yarn the resultant count
/// counts: Nm 28/2 is Nm 14.
enum class DensityUnit {
    Tex,    ///< grams per 1000 m
    Dtex,   ///< grams per 10 000 m
    Denier, ///< grams per 9000 m
    Nm,     ///< metric count: metres per gram
    Ne,     ///< English cotton count: hanks of 840 yards per pound
};

enum class AreaDensityUnit { PerSquareMetre, PerSquareDecimetre, PerSquareCentimetre, PerSquareInch };

enum class TuftSource {
    Entered,
    Pixels, ///< one design pixel is one tuft or knot
};

/// Where the length of face yarn per square metre comes from.
enum class LengthMethod {
    PileGeometry, ///< tufts x (2 x pile height + length in the back)
    PerTuft,      ///< tufts x an entered length
    PerArea,      ///< entered directly
};

[[nodiscard]] double toTex(double value, DensityUnit unit); ///< `value` must be positive
[[nodiscard]] double fromTex(double tex, DensityUnit unit);
/// Factor that turns a number per `unit` into a number per square metre.
[[nodiscard]] double perSquareMetre(AreaDensityUnit unit);

using YarnId = std::uint32_t;
/// For threads of the ground: no yarn chosen. Not a valid id of a yarn.
inline constexpr YarnId kNoChoice = 0;
/// For colours of the design that take no yarn because the ground shows there.
inline constexpr YarnId kNoYarn = 0xFFFFFFFF;

struct Yarn {
    YarnId id = 0;
    std::string name;
    std::optional<double> density;
    DensityUnit unit = DensityUnit::Tex;
    std::optional<double> pricePerKg;
    friend bool operator==(const Yarn&, const Yarn&) = default;
};

/// Colours are matched without their opacity; `color` is opaque.
struct YarnAssignment {
    Rgba8 color;
    YarnId yarn = 0; ///< a yarn, or kNoYarn
    friend bool operator==(const YarnAssignment&, const YarnAssignment&) = default;
};

struct ProductionData {
    Construction construction = Construction::Unspecified;
    std::vector<Yarn> yarns;
    std::vector<YarnAssignment> assignments;

    TuftSource tuftSource = TuftSource::Entered;
    std::optional<double> tuftDensity;
    AreaDensityUnit tuftUnit = AreaDensityUnit::PerSquareMetre;
    LengthMethod lengthMethod = LengthMethod::PileGeometry;
    std::optional<double> pileHeight;     ///< mm above the ground
    std::optional<double> backLength;     ///< mm per tuft, inside and under the ground
    std::optional<double> lengthPerTuft;  ///< mm
    std::optional<double> lengthPerArea;  ///< m per square metre

    std::optional<double> warpDensity; ///< threads per cm
    std::optional<double> weftDensity;
    std::optional<double> warpCrimp; ///< percent of extra length against the fabric
    std::optional<double> weftCrimp;
    YarnId warpYarn = kNoChoice;
    YarnId weftYarn = kNoChoice;

    std::optional<double> waste;  ///< percent added to the net consumption
    std::optional<double> pieces;
    std::string currency; ///< of the yarn prices, as text
    std::string notes;

    [[nodiscard]] const Yarn* findYarn(YarnId id) const;
    [[nodiscard]] YarnId nextYarnId() const;
    /// Nothing if no choice was made for the colour, or its yarn was removed.
    [[nodiscard]] std::optional<YarnId> yarnFor(Rgba8 color) const;
    void assign(Rgba8 color, std::optional<YarnId> yarn);
    /// Also removes everything that refers to it.
    void removeYarn(YarnId id);

    friend bool operator==(const ProductionData&, const ProductionData&) = default;
};

/// The optional numbers of ProductionData: one table for storage, checking and
/// the input form.
struct NumberField {
    const char* key;   ///< in the JSON
    const char* label; ///< for the user
    const char* unit;
    const char* help;
    std::optional<double> ProductionData::*member;
    double minimum;
    double maximum;
    bool whole = false;
    [[nodiscard]] bool accepts(double value) const;
};
[[nodiscard]] const std::vector<NumberField>& numberFields();
[[nodiscard]] const NumberField& numberField(std::string_view key); ///< the key must exist

inline constexpr double kMaxYarnDensity = 1e6;
inline constexpr double kMaxPrice = 1e9;
inline constexpr std::size_t kMaxYarns = 256;
inline constexpr std::size_t kMaxYarnName = 200;       ///< bytes
inline constexpr std::size_t kMaxNotes = 100000;       ///< bytes

// ------------------------------------------------------------------- storage

/// The key in DocumentState::extensions.
inline constexpr const char* kExtension = "production";

[[nodiscard]] std::string toJson(const ProductionData& data);
/// Untrusted text. Single values that make no sense are left out, as if they
/// had not been entered. Fails when the text is no such JSON at all, or comes
/// from a newer version, which must then not be overwritten.
[[nodiscard]] Result<ProductionData> fromJson(std::string_view text);

/// Empty data if the design has none.
[[nodiscard]] Result<ProductionData> productionData(const DocumentState& state);
/// Empty data removes the entry.
void setProductionData(DocumentState& state, const ProductionData& data);

/// `profile` used for another design: its construction, yarns and parameters
/// come in; pieces and notes, which belong to one order, stay. Colours that the
/// profile does not know keep their yarn if it has one of the same name.
[[nodiscard]] ProductionData withProfile(const ProductionData& current, const ProductionData& profile);

/// Cuts text to at most `maximum` bytes without splitting a character.
[[nodiscard]] std::string limited(std::string text, std::size_t maximum);

} // namespace loom::production
