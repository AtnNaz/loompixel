#include "production/ProductionData.h"

#include "production/Json.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <set>
#include <utility>

namespace loom::production {
namespace {

constexpr double kVersion = 1.0;
constexpr std::size_t kMaxAssignments = 4096;

template <typename E>
struct Name {
    E value;
    const char* key;
};

constexpr std::array<Name<Construction>, 5> kConstructions{{{Construction::Unspecified, ""},
                                                            {Construction::PileCarpet, "pileCarpet"},
                                                            {Construction::Tufted, "tufted"},
                                                            {Construction::FlatWoven, "flatWoven"},
                                                            {Construction::Other, "other"}}};
constexpr std::array<Name<DensityUnit>, 5> kDensityUnits{{{DensityUnit::Tex, "tex"},
                                                          {DensityUnit::Dtex, "dtex"},
                                                          {DensityUnit::Denier, "denier"},
                                                          {DensityUnit::Nm, "Nm"},
                                                          {DensityUnit::Ne, "Ne"}}};
constexpr std::array<Name<AreaDensityUnit>, 4> kAreaUnits{{{AreaDensityUnit::PerSquareMetre, "m2"},
                                                           {AreaDensityUnit::PerSquareDecimetre, "dm2"},
                                                           {AreaDensityUnit::PerSquareCentimetre, "cm2"},
                                                           {AreaDensityUnit::PerSquareInch, "in2"}}};
constexpr std::array<Name<TuftSource>, 2> kTuftSources{{{TuftSource::Entered, "entered"}, {TuftSource::Pixels, "pixels"}}};
constexpr std::array<Name<LengthMethod>, 3> kLengthMethods{{{LengthMethod::PileGeometry, "pile"},
                                                            {LengthMethod::PerTuft, "tuft"},
                                                            {LengthMethod::PerArea, "area"}}};

template <typename E, std::size_t N>
std::string keyOf(const std::array<Name<E>, N>& names, E value)
{
    for (const Name<E>& name : names) {
        if (name.value == value)
            return name.key;
    }
    return {};
}

template <typename E, std::size_t N>
void read(const std::array<Name<E>, N>& names, const JsonValue& json, E& value)
{
    const std::string key = json.string();
    for (const Name<E>& name : names) {
        if (key == name.key)
            value = name.value;
    }
}

std::optional<double> readPositive(const JsonValue& json, double maximum)
{
    const std::optional<double> value = json.number();
    return value && *value > 0.0 && *value <= maximum ? value : std::nullopt;
}

/// kNoChoice for anything that is not a whole number in range.
YarnId readId(const JsonValue& json)
{
    const double value = json.number().value_or(0.0);
    return value >= 1.0 && value <= double(kNoYarn) && value == std::floor(value) ? static_cast<YarnId>(value) : kNoChoice;
}

Rgba8 opaque(Rgba8 color)
{
    color.a = 255;
    return color;
}

} // namespace

double toTex(double value, DensityUnit unit)
{
    // 1 Ne = 840 yd / lb = 840 x 0.9144 m / 453.59237 g.
    constexpr double kNeFactor = 1000.0 * 453.59237 / (840.0 * 0.9144);
    switch (unit) {
    case DensityUnit::Tex: return value;
    case DensityUnit::Dtex: return value / 10.0;
    case DensityUnit::Denier: return value / 9.0;
    case DensityUnit::Nm: return 1000.0 / value;
    case DensityUnit::Ne: return kNeFactor / value;
    }
    return value;
}

double fromTex(double tex, DensityUnit unit)
{
    // Each count is either proportional or inversely proportional to tex.
    const double one = toTex(1.0, unit);
    return unit == DensityUnit::Nm || unit == DensityUnit::Ne ? one / tex : tex / one;
}

double perSquareMetre(AreaDensityUnit unit)
{
    switch (unit) {
    case AreaDensityUnit::PerSquareMetre: return 1.0;
    case AreaDensityUnit::PerSquareDecimetre: return 100.0;
    case AreaDensityUnit::PerSquareCentimetre: return 10000.0;
    case AreaDensityUnit::PerSquareInch: return 1.0 / (0.0254 * 0.0254);
    }
    return 1.0;
}

const Yarn* ProductionData::findYarn(YarnId id) const
{
    const auto it = std::find_if(yarns.begin(), yarns.end(), [id](const Yarn& yarn) { return yarn.id == id; });
    return it == yarns.end() ? nullptr : &*it;
}

YarnId ProductionData::nextYarnId() const
{
    YarnId highest = 0;
    for (const Yarn& yarn : yarns)
        highest = std::max(highest, yarn.id);
    if (highest < kNoYarn - 1)
        return highest + 1;
    YarnId free = 1; // only when a file used the highest id
    while (findYarn(free))
        ++free;
    return free;
}

std::optional<YarnId> ProductionData::yarnFor(Rgba8 color) const
{
    for (const YarnAssignment& assignment : assignments) {
        if (assignment.color == opaque(color))
            return assignment.yarn == kNoYarn || findYarn(assignment.yarn) ? std::optional<YarnId>(assignment.yarn)
                                                                           : std::nullopt;
    }
    return std::nullopt;
}

void ProductionData::assign(Rgba8 color, std::optional<YarnId> yarn)
{
    color = opaque(color);
    const auto it = std::find_if(assignments.begin(), assignments.end(),
                                 [color](const YarnAssignment& assignment) { return assignment.color == color; });
    if (!yarn) {
        if (it != assignments.end())
            assignments.erase(it);
    } else if (it != assignments.end()) {
        it->yarn = *yarn;
    } else {
        assignments.push_back({color, *yarn});
    }
}

void ProductionData::removeYarn(YarnId id)
{
    std::erase_if(yarns, [id](const Yarn& yarn) { return yarn.id == id; });
    std::erase_if(assignments, [id](const YarnAssignment& assignment) { return assignment.yarn == id; });
    for (YarnId* ground : {&warpYarn, &weftYarn}) {
        if (*ground == id)
            *ground = kNoChoice;
    }
}

bool NumberField::accepts(double value) const
{
    return std::isfinite(value) && value >= minimum && value <= maximum && (!whole || value == std::floor(value));
}

const std::vector<NumberField>& numberFields()
{
    using D = ProductionData;
    static const std::vector<NumberField> kFields{
        {"pileHeight", "Pile height", "mm", "Height of the pile above the ground.", &D::pileHeight, 0.01, 1000.0},
        {"backLength", "Yarn in the back", "mm per tuft",
         "Length of one tuft or knot inside and under the ground. Enter 0 to leave it out.", &D::backLength, 0.0, 1000.0},
        {"tuftDensity", "Tufts or knots", "", "Number of tufts or knots per area.", &D::tuftDensity, 0.001, 1e9},
        {"lengthPerTuft", "Yarn per tuft", "mm", "Length of face yarn that one tuft or knot takes.", &D::lengthPerTuft,
         0.001, 10000.0},
        {"lengthPerArea", "Yarn per area", "m/m²", "Length of face yarn in one square metre that is fully covered.",
         &D::lengthPerArea, 0.001, 1e7},
        {"warpDensity", "Warp density", "threads/cm", "Threads of the ground warp per centimetre of width.",
         &D::warpDensity, 0.001, 10000.0},
        {"weftDensity", "Weft density", "threads/cm", "Threads of the ground weft per centimetre of length.",
         &D::weftDensity, 0.001, 10000.0},
        {"warpCrimp", "Warp crimp", "%", "How much longer the warp yarn is than the fabric.", &D::warpCrimp, 0.0, 1000.0},
        {"weftCrimp", "Weft crimp", "%", "How much longer the weft yarn is than the fabric is wide.", &D::weftCrimp, 0.0,
         1000.0},
        {"waste", "Waste", "%", "Added to the net consumption. Enter 0 for none.", &D::waste, 0.0, 1000.0},
        {"pieces", "Pieces", "", "How many pieces of the whole design will be made.", &D::pieces, 1.0, 1e9, true},
    };
    return kFields;
}

const NumberField& numberField(std::string_view key)
{
    const std::vector<NumberField>& fields = numberFields();
    const auto it = std::find_if(fields.begin(), fields.end(), [key](const NumberField& f) { return key == f.key; });
    assert(it != fields.end());
    return *it;
}

std::string limited(std::string text, std::size_t maximum)
{
    if (text.size() <= maximum)
        return text;
    while (maximum > 0 && (static_cast<unsigned char>(text[maximum]) & 0xC0) == 0x80)
        --maximum;
    text.resize(maximum);
    return text;
}

std::string toJson(const ProductionData& data)
{
    JsonValue root;
    root.add("version", kVersion);
    root.add("construction", keyOf(kConstructions, data.construction));
    JsonValue::Array yarns;
    for (const Yarn& yarn : data.yarns) {
        JsonValue entry;
        entry.add("id", double(yarn.id));
        entry.add("name", yarn.name);
        entry.add("unit", keyOf(kDensityUnits, yarn.unit));
        if (yarn.density)
            entry.add("density", *yarn.density);
        if (yarn.pricePerKg)
            entry.add("pricePerKg", *yarn.pricePerKg);
        yarns.push_back(std::move(entry));
    }
    root.add("yarns", std::move(yarns));
    JsonValue::Array colors;
    for (const YarnAssignment& assignment : data.assignments) {
        JsonValue entry;
        entry.add("color", toHex(assignment.color));
        entry.add("yarn", assignment.yarn == kNoYarn ? JsonValue("none") : JsonValue(double(assignment.yarn)));
        colors.push_back(std::move(entry));
    }
    root.add("colors", std::move(colors));
    root.add("tuftSource", keyOf(kTuftSources, data.tuftSource));
    root.add("tuftUnit", keyOf(kAreaUnits, data.tuftUnit));
    root.add("lengthMethod", keyOf(kLengthMethods, data.lengthMethod));
    for (const NumberField& field : numberFields()) {
        if (const std::optional<double> value = data.*field.member)
            root.add(field.key, *value);
    }
    if (data.warpYarn != kNoChoice)
        root.add("warpYarn", double(data.warpYarn));
    if (data.weftYarn != kNoChoice)
        root.add("weftYarn", double(data.weftYarn));
    root.add("currency", data.currency);
    root.add("notes", data.notes);
    return root.toText();
}

Result<ProductionData> fromJson(std::string_view text)
{
    const Result<JsonValue> parsed = JsonValue::parse(text);
    if (!parsed)
        return parsed.error();
    const JsonValue& root = parsed.value();
    const std::optional<double> version = root["version"].number();
    if (!version || *version < 1.0)
        return Error{ErrorCode::CorruptData, "This is not production data."};
    if (*version >= kVersion + 1.0)
        return Error{ErrorCode::UnsupportedVersion, "The production data was written by a newer version of LoomPixel."};

    ProductionData data;
    read(kConstructions, root["construction"], data.construction);
    std::set<YarnId> known;
    for (const JsonValue& entry : root["yarns"].array()) {
        Yarn yarn;
        yarn.id = readId(entry["id"]);
        if (data.yarns.size() == kMaxYarns || yarn.id == kNoChoice || yarn.id == kNoYarn || !known.insert(yarn.id).second)
            continue;
        yarn.name = limited(entry["name"].string(), kMaxYarnName);
        read(kDensityUnits, entry["unit"], yarn.unit);
        yarn.density = readPositive(entry["density"], kMaxYarnDensity);
        const std::optional<double> price = entry["pricePerKg"].number();
        if (price && *price >= 0.0 && *price <= kMaxPrice)
            yarn.pricePerKg = price;
        data.yarns.push_back(std::move(yarn));
    }
    std::set<std::string> colors;
    for (const JsonValue& entry : root["colors"].array()) {
        const std::optional<Rgba8> color = colorFromHex(entry["color"].string());
        const YarnId yarn = entry["yarn"].string() == "none" ? kNoYarn : readId(entry["yarn"]);
        if (color && (yarn == kNoYarn || known.contains(yarn)) && data.assignments.size() < kMaxAssignments
            && colors.insert(toHex(opaque(*color))).second)
            data.assignments.push_back({opaque(*color), yarn});
    }
    read(kTuftSources, root["tuftSource"], data.tuftSource);
    read(kAreaUnits, root["tuftUnit"], data.tuftUnit);
    read(kLengthMethods, root["lengthMethod"], data.lengthMethod);
    for (const NumberField& field : numberFields()) {
        const std::optional<double> value = root[field.key].number();
        if (value && field.accepts(*value))
            data.*field.member = value;
    }
    const YarnId warp = readId(root["warpYarn"]);
    const YarnId weft = readId(root["weftYarn"]);
    data.warpYarn = known.contains(warp) ? warp : kNoChoice;
    data.weftYarn = known.contains(weft) ? weft : kNoChoice;
    data.currency = limited(root["currency"].string(), 16);
    data.notes = limited(root["notes"].string(), kMaxNotes);
    return data;
}

Result<ProductionData> productionData(const DocumentState& state)
{
    const auto it = state.extensions.find(kExtension);
    return it == state.extensions.end() ? Result<ProductionData>(ProductionData{}) : fromJson(it->second.str());
}

void setProductionData(DocumentState& state, const ProductionData& data)
{
    if (data == ProductionData{})
        state.extensions.erase(kExtension);
    else
        state.extensions[kExtension] = toJson(data);
}

ProductionData withProfile(const ProductionData& current, const ProductionData& profile)
{
    ProductionData result = profile;
    result.pieces = current.pieces;
    result.notes = current.notes;
    for (const YarnAssignment& assignment : current.assignments) {
        if (result.yarnFor(assignment.color))
            continue;
        if (assignment.yarn == kNoYarn) {
            result.assign(assignment.color, kNoYarn);
            continue;
        }
        const Yarn* old = current.findYarn(assignment.yarn);
        for (const Yarn& yarn : profile.yarns) {
            if (old && !old->name.empty() && yarn.name == old->name) {
                result.assign(assignment.color, yarn.id);
                break;
            }
        }
    }
    return result;
}

} // namespace loom::production
