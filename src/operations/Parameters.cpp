#include "operations/Parameters.h"

#include <algorithm>
#include <cmath>

namespace loom {
namespace {

std::vector<std::string> toHexList(const std::vector<Rgba8>& colors)
{
    std::vector<std::string> list;
    list.reserve(colors.size());
    for (const Rgba8 color : colors)
        list.push_back(toHex(color));
    return list;
}

Error invalid(const ParamSpec& spec, const std::string& problem)
{
    return {ErrorCode::InvalidArgument, "\"" + spec.label + "\" " + problem};
}

} // namespace

ParamSpec ParamSpec::boolean(std::string id, std::string label, bool value)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Bool;
    spec.defaultValue = value;
    return spec;
}

ParamSpec ParamSpec::integer(std::string id, std::string label, std::int64_t value, std::int64_t minimum,
                             std::int64_t maximum, std::string suffix)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Integer;
    spec.defaultValue = value;
    spec.minimum = static_cast<double>(minimum);
    spec.maximum = static_cast<double>(maximum);
    spec.suffix = std::move(suffix);
    return spec;
}

ParamSpec ParamSpec::real(std::string id, std::string label, double value, double minimum, double maximum, int decimals,
                          std::string suffix)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Real;
    spec.defaultValue = value;
    spec.minimum = minimum;
    spec.maximum = maximum;
    spec.decimals = decimals;
    spec.suffix = std::move(suffix);
    return spec;
}

ParamSpec ParamSpec::choice(std::string id, std::string label, std::string value, std::vector<ParamChoice> choices)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Choice;
    spec.defaultValue = std::move(value);
    spec.choices = std::move(choices);
    return spec;
}

ParamSpec ParamSpec::color(std::string id, std::string label, Rgba8 value)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Color;
    spec.defaultValue = toHex(value);
    return spec;
}

ParamSpec ParamSpec::colorList(std::string id, std::string label, const std::vector<Rgba8>& value)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::ColorList;
    spec.defaultValue = toHexList(value);
    return spec;
}

ParamSpec ParamSpec::text(std::string id, std::string label, std::string value)
{
    ParamSpec spec;
    spec.id = std::move(id);
    spec.label = std::move(label);
    spec.type = ParamType::Text;
    spec.defaultValue = std::move(value);
    return spec;
}

ParamSpec ParamSpec::withHelp(std::string text) &&
{
    help = std::move(text);
    return std::move(*this);
}

void ParamSet::setColors(const std::string& id, const std::vector<Rgba8>& values) { m_values[id] = toHexList(values); }

bool ParamSet::boolean(const std::string& id) const
{
    const auto it = m_values.find(id);
    const bool* value = it == m_values.end() ? nullptr : std::get_if<bool>(&it->second);
    return value && *value;
}

int ParamSet::integer(const std::string& id) const
{
    const auto it = m_values.find(id);
    const std::int64_t* value = it == m_values.end() ? nullptr : std::get_if<std::int64_t>(&it->second);
    return value ? static_cast<int>(*value) : 0;
}

double ParamSet::real(const std::string& id) const
{
    const auto it = m_values.find(id);
    if (it == m_values.end())
        return 0.0;
    if (const double* value = std::get_if<double>(&it->second))
        return *value;
    const std::int64_t* whole = std::get_if<std::int64_t>(&it->second);
    return whole ? static_cast<double>(*whole) : 0.0;
}

std::string ParamSet::text(const std::string& id) const
{
    const auto it = m_values.find(id);
    const std::string* value = it == m_values.end() ? nullptr : std::get_if<std::string>(&it->second);
    return value ? *value : std::string();
}

Rgba8 ParamSet::color(const std::string& id) const { return colorFromHex(text(id)).value_or(kBlack); }

std::vector<Rgba8> ParamSet::colors(const std::string& id) const
{
    std::vector<Rgba8> result;
    const auto it = m_values.find(id);
    if (it == m_values.end())
        return result;
    if (const auto* list = std::get_if<std::vector<std::string>>(&it->second)) {
        for (const std::string& text : *list) {
            if (const auto color = colorFromHex(text))
                result.push_back(*color);
        }
    }
    return result;
}

ParamSet defaultParameters(const std::vector<ParamSpec>& specs)
{
    ParamSet values;
    for (const ParamSpec& spec : specs)
        values.set(spec.id, spec.defaultValue);
    return values;
}

Result<ParamSet> validate(const std::vector<ParamSpec>& specs, const ParamSet& values)
{
    for (const auto& [id, value] : values.values()) {
        if (std::none_of(specs.begin(), specs.end(), [&](const ParamSpec& s) { return s.id == id; }))
            return Error{ErrorCode::InvalidArgument, "Unknown parameter \"" + id + "\"."};
    }
    ParamSet result;
    for (const ParamSpec& spec : specs) {
        const auto it = values.values().find(spec.id);
        ParamValue value = it == values.values().end() ? spec.defaultValue : it->second;
        switch (spec.type) {
        case ParamType::Bool:
            if (!std::holds_alternative<bool>(value))
                return invalid(spec, "must be yes or no.");
            break;
        case ParamType::Integer:
            // JSON readers may deliver 16 as 16.0.
            if (const double* d = std::get_if<double>(&value); d && std::floor(*d) == *d && std::abs(*d) < 1e15)
                value = static_cast<std::int64_t>(*d);
            if (!std::holds_alternative<std::int64_t>(value))
                return invalid(spec, "must be a whole number.");
            if (const auto number = static_cast<double>(std::get<std::int64_t>(value));
                number < spec.minimum || number > spec.maximum)
                return invalid(spec, "is out of range.");
            break;
        case ParamType::Real:
            if (const std::int64_t* whole = std::get_if<std::int64_t>(&value))
                value = static_cast<double>(*whole);
            if (!std::holds_alternative<double>(value) || !std::isfinite(std::get<double>(value)))
                return invalid(spec, "must be a number.");
            if (std::get<double>(value) < spec.minimum || std::get<double>(value) > spec.maximum)
                return invalid(spec, "is out of range.");
            break;
        case ParamType::Choice:
            if (!std::holds_alternative<std::string>(value)
                || std::none_of(spec.choices.begin(), spec.choices.end(),
                                [&](const ParamChoice& c) { return c.id == std::get<std::string>(value); }))
                return invalid(spec, "has an unknown value.");
            break;
        case ParamType::Color:
            if (!std::holds_alternative<std::string>(value) || !colorFromHex(std::get<std::string>(value)))
                return invalid(spec, "must be a colour.");
            break;
        case ParamType::ColorList:
            if (!std::holds_alternative<std::vector<std::string>>(value))
                return invalid(spec, "must be a list of colours.");
            for (const std::string& text : std::get<std::vector<std::string>>(value)) {
                if (!colorFromHex(text))
                    return invalid(spec, "contains something that is not a colour.");
            }
            break;
        case ParamType::Text:
            if (!std::holds_alternative<std::string>(value))
                return invalid(spec, "must be text.");
            break;
        }
        result.set(spec.id, std::move(value));
    }
    return result;
}

} // namespace loom
