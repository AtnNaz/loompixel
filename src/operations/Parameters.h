#pragma once

#include "colors/Color.h"
#include "core/Result.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace loom {

/// Bool, Integer, Real, text-like values, and lists of colours as "#RRGGBB[AA]".
using ParamValue = std::variant<bool, std::int64_t, double, std::string, std::vector<std::string>>;

enum class ParamType { Bool, Integer, Real, Choice, Color, ColorList, Text };

struct ParamChoice {
    std::string id; ///< stable; stored in macros
    std::string label;
};

/// Describes one parameter well enough to build a form for it, check a value
/// and store it in a macro.
struct ParamSpec {
    std::string id; ///< stable; stored in macros
    std::string label;
    ParamType type = ParamType::Bool;
    ParamValue defaultValue;
    double minimum = 0.0;
    double maximum = 0.0;
    int decimals = 0;   ///< for Real
    std::string suffix; ///< unit shown after a number, such as " px"
    std::vector<ParamChoice> choices;
    std::string help;

    [[nodiscard]] static ParamSpec boolean(std::string id, std::string label, bool value);
    [[nodiscard]] static ParamSpec integer(std::string id, std::string label, std::int64_t value, std::int64_t minimum,
                                           std::int64_t maximum, std::string suffix = {});
    [[nodiscard]] static ParamSpec real(std::string id, std::string label, double value, double minimum, double maximum,
                                        int decimals = 2, std::string suffix = {});
    [[nodiscard]] static ParamSpec choice(std::string id, std::string label, std::string value,
                                          std::vector<ParamChoice> choices);
    [[nodiscard]] static ParamSpec color(std::string id, std::string label, Rgba8 value);
    [[nodiscard]] static ParamSpec colorList(std::string id, std::string label, const std::vector<Rgba8>& value);
    [[nodiscard]] static ParamSpec text(std::string id, std::string label, std::string value);
    [[nodiscard]] ParamSpec withHelp(std::string text) &&;
};

/// Parameter values by id. The getters return a neutral value (false, 0, "",
/// black) for a missing or differently typed entry; validate() first.
class ParamSet {
public:
    ParamSet() = default;
    ParamSet(std::initializer_list<std::pair<const std::string, ParamValue>> values) : m_values(values) {}

    void set(const std::string& id, ParamValue value) { m_values[id] = std::move(value); }
    void set(const std::string& id, const char* value) { m_values[id] = std::string(value); }
    void set(const std::string& id, int value) { m_values[id] = std::int64_t{value}; }
    // Exact matches, or true and 30.5 would silently become integers.
    void set(const std::string& id, bool value) { m_values[id] = value; }
    void set(const std::string& id, double value) { m_values[id] = value; }
    void setColor(const std::string& id, Rgba8 value) { m_values[id] = toHex(value); }
    void setColors(const std::string& id, const std::vector<Rgba8>& values);

    [[nodiscard]] bool contains(const std::string& id) const { return m_values.contains(id); }
    [[nodiscard]] bool boolean(const std::string& id) const;
    [[nodiscard]] int integer(const std::string& id) const;
    [[nodiscard]] double real(const std::string& id) const; ///< also reads Integer
    [[nodiscard]] std::string text(const std::string& id) const;
    [[nodiscard]] Rgba8 color(const std::string& id) const;
    [[nodiscard]] std::vector<Rgba8> colors(const std::string& id) const;

    [[nodiscard]] const std::map<std::string, ParamValue>& values() const { return m_values; }
    friend bool operator==(const ParamSet&, const ParamSet&) = default;

private:
    std::map<std::string, ParamValue> m_values;
};

[[nodiscard]] ParamSet defaultParameters(const std::vector<ParamSpec>& specs);

/// Fills in defaults for missing values and converts whole numbers to Real.
/// Fails on unknown ids, wrong types, unknown choices and out-of-range numbers.
[[nodiscard]] Result<ParamSet> validate(const std::vector<ParamSpec>& specs, const ParamSet& values);

} // namespace loom
