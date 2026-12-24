#include "production/ProductionAnalysis.h"

#include "color_operations/ColorCounting.h"
#include "production/Json.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <locale>
#include <optional>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace loom::production {
namespace {

const char* const kEnterDensity = "enter the linear density of the yarn";
const char* const kAssignYarns = "assign a yarn to every colour";

Quantity unavailable(std::string unit, std::vector<std::string> missing)
{
    Quantity result;
    result.unit = std::move(unit);
    result.missing = std::move(missing);
    return result;
}

void addMissing(std::vector<std::string>& list, const std::vector<std::string>& more)
{
    for (const std::string& text : more) {
        if (std::find(list.begin(), list.end(), text) == list.end())
            list.push_back(text);
    }
}

std::vector<std::string> missingOf(std::initializer_list<const Quantity*> inputs)
{
    std::vector<std::string> missing;
    for (const Quantity* input : inputs)
        addMissing(missing, input->missing);
    return missing;
}

bool allAvailable(std::initializer_list<const Quantity*> inputs)
{
    return std::all_of(inputs.begin(), inputs.end(), [](const Quantity* q) { return q->available(); });
}

class Analysis {
public:
    Analysis(const Measurement& design, const ProductionData& data, const std::string& decimalPoint)
        : m_design(design), m_data(data), m_point(decimalPoint)
    {
    }

    ProductionResult run()
    {
        dimensions();
        faceYarn();
        ground();
        colors();
        yarns();
        totals();
        warnings();
        assumptions();
        return std::move(m_result);
    }

private:
    [[nodiscard]] std::string text(double value) const { return shortNumber(value, m_point); }
    [[nodiscard]] std::string text(const Quantity& q) const { return q.unit.empty() ? text(q.value) : text(q.value) + " " + q.unit; }

    /// `formula` is the right-hand side; the result is appended to it.
    [[nodiscard]] Quantity known(ValueKind kind, double value, std::string unit, const std::string& formula) const
    {
        Quantity result;
        result.kind = kind;
        result.value = value;
        result.unit = std::move(unit);
        result.formula = formula.empty() ? std::string() : formula + " = " + text(result);
        return result;
    }
    [[nodiscard]] Quantity calculated(double value, std::string unit, const std::string& formula) const
    {
        return known(ValueKind::Calculated, value, std::move(unit), formula);
    }
    /// A number typed in by the user, or what to do about it.
    [[nodiscard]] Quantity entered(const std::optional<double>& value, std::string unit, const char* missing) const
    {
        return value ? known(ValueKind::Entered, *value, std::move(unit), {}) : unavailable(std::move(unit), {missing});
    }

    void dimensions()
    {
        const DesignProperties& p = m_design.properties;
        const std::string unit(unitSymbol(p.unit));
        const auto side = [&](int pixels, double density) {
            const double value = pixelsToLength(pixels, density, p.unit);
            const std::string perInch = text(pixels) + " px ÷ " + text(density) + " px/in";
            return known(ValueKind::Measured, value, unit,
                         p.unit == LengthUnit::Inch ? perInch
                                                    : perInch + " × " + text(25.4 / millimetersPerUnit(p.unit)) + " " + unit + "/in");
        };
        m_result.width = side(m_design.size.width, p.pixelsPerInchX);
        m_result.height = side(m_design.size.height, p.pixelsPerInchY);
        const double width = pixelsToLength(m_design.size.width, p.pixelsPerInchX, LengthUnit::Meter);
        const double height = pixelsToLength(m_design.size.height, p.pixelsPerInchY, LengthUnit::Meter);
        m_result.area = known(ValueKind::Measured, width * height, "m²", text(width) + " m × " + text(height) + " m");
    }

    void faceYarn()
    {
        ProductionResult& r = m_result;
        const bool pile = m_data.construction != Construction::FlatWoven;
        const std::vector<std::string> noTufts{"a flat woven design has no tufts"};
        if (!pile) {
            r.tuftsPerArea = unavailable("per m²", noTufts);
        } else if (m_data.tuftSource == TuftSource::Pixels) {
            const double x = m_design.properties.pixelsPerInchX / 0.0254;
            const double y = m_design.properties.pixelsPerInchY / 0.0254;
            r.tuftsPerArea = calculated(x * y, "per m²", "1 tuft per pixel: " + text(x) + " px/m × " + text(y) + " px/m");
        } else if (!m_data.tuftDensity) {
            r.tuftsPerArea = unavailable("per m²", {"enter the number of tufts or knots per area"});
        } else {
            const double factor = perSquareMetre(m_data.tuftUnit);
            r.tuftsPerArea = known(ValueKind::Entered, *m_data.tuftDensity * factor, "per m²",
                                   m_data.tuftUnit == AreaDensityUnit::PerSquareMetre
                                       ? std::string()
                                       : text(*m_data.tuftDensity) + " × " + text(factor));
        }
        r.tufts = r.tuftsPerArea.available()
            ? calculated(r.tuftsPerArea.value * r.area.value, "", text(r.tuftsPerArea) + " × " + text(r.area))
            : unavailable("", r.tuftsPerArea.missing);

        if (!pile) {
            r.lengthPerTuft = unavailable("mm", noTufts);
        } else if (m_data.lengthMethod == LengthMethod::PileGeometry) {
            const Quantity height = entered(m_data.pileHeight, "mm", "enter the pile height");
            const Quantity back = entered(m_data.backLength, "mm", "enter the yarn length in the back");
            r.lengthPerTuft = allAvailable({&height, &back})
                ? calculated(2.0 * height.value + back.value, "mm", "2 × " + text(height) + " + " + text(back))
                : unavailable("mm", missingOf({&height, &back}));
        } else if (m_data.lengthMethod == LengthMethod::PerTuft) {
            r.lengthPerTuft = entered(m_data.lengthPerTuft, "mm", "enter the yarn length per tuft");
        } else {
            r.lengthPerTuft = unavailable("mm", {"not needed, because the yarn length is entered per area"});
        }

        if (m_data.lengthMethod == LengthMethod::PerArea) {
            r.lengthPerArea = entered(m_data.lengthPerArea, "m/m²", "enter the yarn length per area");
        } else if (!pile) {
            r.lengthPerArea = unavailable("m/m²", {"choose “Entered per area” for the yarn length of a flat woven design"});
        } else if (allAvailable({&r.tuftsPerArea, &r.lengthPerTuft})) {
            r.lengthPerArea = calculated(r.tuftsPerArea.value * r.lengthPerTuft.value / 1000.0, "m/m²",
                                         text(r.tuftsPerArea) + " × " + text(r.lengthPerTuft) + " ÷ 1000");
        } else {
            r.lengthPerArea = unavailable("m/m²", missingOf({&r.tuftsPerArea, &r.lengthPerTuft}));
        }
    }

    [[nodiscard]] Quantity groundLength(const std::optional<double>& threads, const std::optional<double>& crimp,
                                        const char* threadsMissing, const char* crimpMissing) const
    {
        const Quantity density = entered(threads, "threads/cm", threadsMissing);
        const Quantity extra = entered(crimp, "%", crimpMissing);
        if (!allAvailable({&density, &extra}))
            return unavailable("m", missingOf({&density, &extra}));
        return calculated(density.value * 100.0 * m_result.area.value * (1.0 + extra.value / 100.0), "m",
                          text(density) + " × 100 cm/m × " + text(m_result.area) + " × (1 + " + text(extra) + ")");
    }

    void ground()
    {
        m_result.warpLength = groundLength(m_data.warpDensity, m_data.warpCrimp, "enter the warp density", "enter the warp crimp");
        m_result.weftLength = groundLength(m_data.weftDensity, m_data.weftCrimp, "enter the weft density", "enter the weft crimp");
    }

    [[nodiscard]] Quantity texOf(const Yarn& yarn) const
    {
        if (!yarn.density)
            return unavailable("tex", {kEnterDensity});
        const double tex = toTex(*yarn.density, yarn.unit);
        const std::string count = text(*yarn.density);
        switch (yarn.unit) {
        case DensityUnit::Tex: return known(ValueKind::Entered, tex, "tex", {});
        case DensityUnit::Dtex: return known(ValueKind::Entered, tex, "tex", count + " dtex ÷ 10");
        case DensityUnit::Denier: return known(ValueKind::Entered, tex, "tex", count + " denier ÷ 9");
        case DensityUnit::Nm: return known(ValueKind::Entered, tex, "tex", "1000 ÷ Nm " + count);
        case DensityUnit::Ne:
            return known(ValueKind::Entered, tex, "tex", text(toTex(1.0, DensityUnit::Ne)) + " ÷ Ne " + count);
        }
        return unavailable("tex", {kEnterDensity});
    }

    [[nodiscard]] Quantity massOf(const Quantity& length, const Quantity& tex) const
    {
        if (!allAvailable({&length, &tex}))
            return unavailable("g", missingOf({&length, &tex}));
        return calculated(length.value * tex.value / 1000.0, "g", text(length) + " × " + text(tex) + " ÷ 1000");
    }

    void addColor(ColorResult color)
    {
        const Quantity& area = m_result.area;
        const std::uint64_t total = m_design.totalPixels();
        color.share = total == 0 ? 0.0 : double(color.pixels) / double(total);
        const std::string share = text(color.share * 100.0) + " %";
        color.area = known(ValueKind::Measured, area.value * color.share, "m²", share + " × " + text(area));
        if (color.yarn == kNoYarn) {
            color.length = calculated(0.0, "m", "no yarn");
            color.mass = calculated(0.0, "g", "no yarn");
        } else {
            const Quantity& perArea = m_result.lengthPerArea;
            color.length = perArea.available()
                ? calculated(area.value * color.share * perArea.value, "m",
                             share + " × " + text(area) + " × " + text(perArea))
                : unavailable("m", perArea.missing);
            if (const Yarn* yarn = m_data.findYarn(color.yarn)) {
                color.mass = massOf(color.length, texOf(*yarn));
            } else {
                std::vector<std::string> missing{color.others ? "reduce the number of colours" : "assign a yarn to this colour"};
                addMissing(missing, color.length.missing);
                color.mass = unavailable("g", std::move(missing));
            }
        }
        m_result.colors.push_back(std::move(color));
    }

    void colors()
    {
        for (const MeasuredColor& measured : m_design.colors) {
            ColorResult color;
            color.color = measured.color;
            color.name = measured.name;
            color.pixels = measured.pixels;
            color.yarn = m_data.yarnFor(measured.color).value_or(kNoChoice);
            addColor(std::move(color));
        }
        if (m_design.otherPixels > 0) {
            ColorResult others;
            others.others = true;
            others.pixels = m_design.otherPixels;
            addColor(std::move(others));
        }
    }

    /// Sum of the available parts, or everything that is missing in the others.
    [[nodiscard]] Quantity sum(const std::vector<const Quantity*>& parts, const std::string& unit) const
    {
        double total = 0.0;
        std::string formula;
        std::vector<std::string> missing;
        for (const Quantity* part : parts) {
            addMissing(missing, part->missing);
            total += part->value;
            // A long list of numbers explains nothing.
            if (parts.size() <= 12)
                formula += (formula.empty() ? "" : " + ") + text(*part);
        }
        if (!missing.empty())
            return unavailable(unit, std::move(missing));
        if (parts.size() > 12)
            formula = "sum of " + std::to_string(parts.size()) + " values";
        if (parts.size() == 1)
            return *parts.front(); // its own formula says more
        return calculated(total, unit, parts.empty() ? "nothing uses it" : formula);
    }

    void yarns()
    {
        ProductionResult& r = m_result;
        const Quantity pieces = entered(m_data.pieces, "", "enter the number of pieces");
        const Quantity waste = entered(m_data.waste, "%", "enter the waste percentage");
        const auto ordered = [&](const Quantity& net, double divisor, const std::string& unit) {
            if (!allAvailable({&net, &pieces, &waste}))
                return unavailable(unit, missingOf({&net, &pieces, &waste}));
            return calculated(net.value * pieces.value * (1.0 + waste.value / 100.0) / divisor, unit,
                              text(net) + " × " + text(pieces) + " pieces × (1 + " + text(waste) + ")"
                                  + (divisor == 1.0 ? "" : " ÷ " + text(divisor)));
        };
        for (const Yarn& yarn : m_data.yarns) {
            YarnResult result;
            result.yarn = yarn.id;
            result.tex = texOf(yarn);
            result.warp = m_data.warpYarn == yarn.id;
            result.weft = m_data.weftYarn == yarn.id;
            std::vector<const Quantity*> parts;
            for (std::size_t i = 0; i < r.colors.size(); ++i) {
                if (r.colors[i].yarn == yarn.id) {
                    result.colors.push_back(i);
                    parts.push_back(&r.colors[i].length);
                }
            }
            if (result.warp)
                parts.push_back(&r.warpLength);
            if (result.weft)
                parts.push_back(&r.weftLength);
            result.length = sum(parts, "m");
            result.mass = parts.empty() ? calculated(0.0, "g", "nothing uses it") : massOf(result.length, result.tex);
            result.orderLength = ordered(result.length, 1.0, "m");
            result.orderMass = ordered(result.mass, 1000.0, "kg");
            const Quantity price = entered(yarn.pricePerKg, "per kg", "enter the price of the yarn");
            result.cost = allAvailable({&result.orderMass, &price})
                ? calculated(result.orderMass.value * price.value, m_data.currency, text(result.orderMass) + " × " + text(price))
                : unavailable(m_data.currency, missingOf({&result.orderMass, &price}));
            r.yarns.push_back(std::move(result));
        }
    }

    void totals()
    {
        ProductionResult& r = m_result;
        std::vector<const Quantity*> face;
        const Quantity assign = unavailable("g", {kAssignYarns});
        for (const ColorResult& color : r.colors) {
            if (color.yarn != kNoYarn)
                face.push_back(color.yarn == kNoChoice ? &assign : &color.mass);
        }
        const auto total = [this](std::vector<const Quantity*> parts, const std::string& unit) {
            return parts.empty() ? unavailable(unit, {"add a yarn"}) : sum(parts, unit);
        };
        const bool unassigned = std::find(face.begin(), face.end(), &assign) != face.end();
        r.faceMass = face.empty() ? calculated(0.0, "g", "no colour takes yarn") : sum(face, "g");

        // Yarns that nothing uses need no data.
        std::vector<const Quantity*> mass;
        std::vector<const Quantity*> order;
        std::vector<const Quantity*> cost;
        for (const YarnResult& yarn : r.yarns) {
            if (yarn.colors.empty() && !yarn.warp && !yarn.weft)
                continue;
            mass.push_back(&yarn.mass);
            order.push_back(&yarn.orderMass);
            cost.push_back(&yarn.cost);
        }
        if (unassigned) {
            for (auto* parts : {&mass, &order, &cost})
                parts->push_back(&assign);
        }
        r.mass = total(mass, "g");
        r.orderMass = total(order, "kg");
        r.cost = total(cost, m_data.currency);
        r.massPerArea = r.mass.available() && r.area.value > 0.0
            ? calculated(r.mass.value / r.area.value, "g/m²", text(r.mass) + " ÷ " + text(r.area))
            : unavailable("g/m²", r.mass.missing);
    }

    void warnings()
    {
        std::vector<Message>& list = m_result.warnings;
        const auto open = std::count_if(m_result.colors.begin(), m_result.colors.end(), [](const ColorResult& color) {
            return color.yarn == kNoChoice && !color.others;
        });
        if (open > 0)
            list.push_back({"Colours without a yarn: %1.", std::to_string(open)});
        if (m_design.otherPixels > 0)
            list.push_back({"The design has %1 colours. Only the 256 most used are listed; reduce the colours for production.",
                            std::to_string(m_design.distinctColors)});
        if (m_design.semiTransparent > 0)
            list.push_back({"%1 pixels are partly transparent. They count as fully covered.",
                            std::to_string(m_design.semiTransparent)});
        if (m_design.transparent > 0)
            list.push_back({"%1 pixels are empty and take no yarn.", std::to_string(m_design.transparent)});
        for (const YarnResult& yarn : m_result.yarns) {
            if (yarn.colors.empty() && !yarn.warp && !yarn.weft)
                list.push_back({"Nothing uses the yarn “%1”.", m_data.findYarn(yarn.yarn)->name});
        }
        if ((m_data.warpDensity || m_data.warpCrimp) && m_data.warpYarn == kNoChoice)
            list.push_back({"No yarn is chosen for the warp, so the totals leave it out.", {}});
        if ((m_data.weftDensity || m_data.weftCrimp) && m_data.weftYarn == kNoChoice)
            list.push_back({"No yarn is chosen for the weft, so the totals leave it out.", {}});
        for (const MeasuredColor& color : m_design.colors) {
            if (color.pixels < 10)
                list.push_back({"The colour %1 covers fewer than 10 pixels. It may be a leftover.", toHex(color.color)});
            if (list.size() >= 50)
                break;
        }
    }

    void assumptions()
    {
        std::vector<std::string>& list = m_result.assumptions;
        list.push_back("One piece is the whole design at its physical size.");
        list.push_back("A colour takes yarn in proportion to its share of the pixels.");
        if (m_data.construction != Construction::FlatWoven && m_data.lengthMethod != LengthMethod::PerArea) {
            if (m_data.tuftSource == TuftSource::Pixels)
                list.push_back("One pixel is one tuft or knot.");
            if (m_data.lengthMethod == LengthMethod::PileGeometry)
                list.push_back("A tuft takes twice the pile height plus the yarn in the back. Shearing loss is not included "
                               "unless it is part of the waste.");
        }
        if (m_data.warpYarn != kNoChoice || m_data.weftYarn != kNoChoice)
            list.push_back("Crimp is the extra length of the yarn, as a percentage of the length of the fabric. Selvedges, "
                           "fringes and loom waste are not included.");
        list.push_back("Waste is added to the net consumption: net × (1 + waste).");
        list.push_back("Calculated values are estimates. Check them against a sample.");
    }

    const Measurement& m_design;
    const ProductionData& m_data;
    std::string m_point;
    ProductionResult m_result;
};

// ----------------------------------------------------------------------- CSV

std::string csvField(const std::string& text)
{
    // Spreadsheets run a field that starts like a formula, even inside quotes.
    std::string safe = text;
    if (!safe.empty() && std::string_view("=+-@\t\r").find(safe.front()) != std::string_view::npos)
        safe.insert(safe.begin(), '\'');
    if (safe.find_first_of(",\"\r\n") == std::string::npos)
        return safe;
    std::string quoted = "\"";
    for (const char c : safe)
        quoted += c == '"' ? std::string("\"\"") : std::string(1, c);
    return quoted + '"';
}

} // namespace

const char* kindLabel(ValueKind kind)
{
    switch (kind) {
    case ValueKind::Measured: return "Measured from the design";
    case ValueKind::Entered: return "Entered by the user";
    case ValueKind::Calculated: return "Calculated estimate";
    case ValueKind::Unavailable: return "Not available";
    }
    return "";
}

std::string shortNumber(double value, const std::string& decimalPoint)
{
    if (!std::isfinite(value))
        return "–";
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    const double size = std::fabs(value);
    const int whole = size < 1.0 ? 1 : static_cast<int>(std::floor(std::log10(size))) + 1;
    // Very small values need their digits after the zeros.
    const int zeros = size > 0.0 && size < 0.1 ? static_cast<int>(std::floor(-std::log10(size))) : 0;
    stream.setf(std::ios::fixed);
    stream.precision(std::clamp(size < 1.0 ? 6 + zeros : 7 - whole, 0, 12));
    stream << value;
    std::string text = stream.str();
    if (const std::size_t point = text.find('.'); point != std::string::npos) {
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.')
            text.pop_back();
        else
            text.replace(point, 1, decimalPoint);
    }
    return text == "-0" ? "0" : text;
}

Result<Measurement> measureDesign(const DocumentState& state, const OperationContext& context)
{
    const Result<ColorCounts> counted = countColors(state, CountedPixels::Design, context);
    if (!counted)
        return counted.error();
    Measurement result;
    result.size = state.size;
    result.properties = state.properties;
    result.layers = state.layers.size();
    result.transparent = counted.value().transparent;

    // Opacity is no property of a yarn: join what differs only in that.
    std::vector<MeasuredColor>& colors = result.colors;
    std::unordered_map<std::uint32_t, std::size_t> known;
    for (const ColorCount& entry : counted.value().colors) {
        const Rgba8 c = entry.color;
        if (c.a != 255)
            result.semiTransparent += entry.pixels;
        const std::uint32_t key = std::uint32_t{c.r} << 16 | std::uint32_t{c.g} << 8 | c.b;
        const auto [it, isNew] = known.try_emplace(key, colors.size());
        if (isNew)
            colors.push_back({{c.r, c.g, c.b, 255}, {}, entry.pixels});
        else
            colors[it->second].pixels += entry.pixels;
    }
    std::stable_sort(colors.begin(), colors.end(),
                     [](const MeasuredColor& a, const MeasuredColor& b) { return a.pixels > b.pixels; });
    result.distinctColors = colors.size();
    if (colors.size() > kMaxProductionColors) {
        for (std::size_t i = kMaxProductionColors; i < colors.size(); ++i)
            result.otherPixels += colors[i].pixels;
        colors.resize(kMaxProductionColors);
        colors.shrink_to_fit();
    }
    for (MeasuredColor& color : colors) {
        if (const auto index = state.palette.indexOf(color.color))
            color.name = state.palette.entries[*index].name;
    }
    return result;
}

ProductionResult analyzeProduction(const Measurement& design, const ProductionData& data, const std::string& decimalPoint)
{
    return Analysis(design, data, decimalPoint).run();
}

std::string productionCsv(const Measurement& design, const ProductionData& data, const ProductionResult& result)
{
    std::string csv = "\xEF\xBB\xBFsection,item,quantity,value,unit,kind,formula\r\n";
    const auto line = [&csv](const std::string& section, const std::string& item, const std::string& what, const Quantity& q) {
        std::string note = q.formula;
        for (const std::string& missing : q.missing)
            note += (note.empty() ? "" : "; ") + missing;
        csv += csvField(section) + ',' + csvField(item) + ',' + csvField(what) + ','
            + (q.available() ? numberText(q.value) : std::string()) + ',' + csvField(q.unit) + ',' + kindLabel(q.kind) + ','
            + csvField(note) + "\r\n";
    };
    const auto plain = [&](const std::string& section, const std::string& what, double value, const std::string& unit) {
        Quantity q;
        q.kind = ValueKind::Measured;
        q.value = value;
        q.unit = unit;
        line(section, {}, what, q);
    };
    plain("design", "width in pixels", design.size.width, "px");
    plain("design", "height in pixels", design.size.height, "px");
    plain("design", "colours", double(design.distinctColors), "");
    plain("design", "empty pixels", double(design.transparent), "px");
    line("design", {}, "width", result.width);
    line("design", {}, "height", result.height);
    line("design", {}, "area", result.area);
    line("construction", {}, "tufts per area", result.tuftsPerArea);
    line("construction", {}, "tufts per piece", result.tufts);
    line("construction", {}, "yarn per tuft", result.lengthPerTuft);
    line("construction", {}, "yarn per area", result.lengthPerArea);
    line("construction", {}, "warp length", result.warpLength);
    line("construction", {}, "weft length", result.weftLength);
    for (const ColorResult& color : result.colors) {
        const std::string item = color.others ? std::string("other colours")
                                              : toHex(color.color) + (color.name.empty() ? "" : " " + color.name);
        const Yarn* yarn = data.findYarn(color.yarn);
        Quantity share;
        share.kind = ValueKind::Measured;
        share.value = color.share * 100.0;
        share.unit = "%";
        share.formula = std::to_string(color.pixels) + " px ÷ " + std::to_string(design.totalPixels()) + " px";
        line("colour", item, "share", share);
        line("colour", item, "area", color.area);
        const std::string of = yarn ? " of " + yarn->name : std::string();
        line("colour", item, "yarn length" + of, color.length);
        line("colour", item, "yarn mass" + of, color.mass);
    }
    for (const YarnResult& yarn : result.yarns) {
        const std::string& name = data.findYarn(yarn.yarn)->name;
        line("yarn", name, "linear density", yarn.tex);
        line("yarn", name, "length per piece", yarn.length);
        line("yarn", name, "mass per piece", yarn.mass);
        line("yarn", name, "length to order", yarn.orderLength);
        line("yarn", name, "mass to order", yarn.orderMass);
        line("yarn", name, "cost", yarn.cost);
    }
    line("total", {}, "face yarn per piece", result.faceMass);
    line("total", {}, "yarn per piece", result.mass);
    line("total", {}, "yarn per area", result.massPerArea);
    line("total", {}, "mass to order", result.orderMass);
    line("total", {}, "cost", result.cost);
    return csv;
}

} // namespace loom::production
