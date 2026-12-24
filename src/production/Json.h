#pragma once

#include "core/Result.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace loom::production {

/// A small JSON value, because this module does not use Qt. Members keep their
/// order, so writing the same data always gives the same text.
class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<std::string, JsonValue>>;

    JsonValue() = default;
    JsonValue(bool value) : m_data(value) {}
    JsonValue(double value) : m_data(value) {}
    JsonValue(std::string value) : m_data(std::move(value)) {}
    JsonValue(const char* value) : m_data(std::string(value)) {}
    JsonValue(Array value) : m_data(std::move(value)) {}
    JsonValue(Object value) : m_data(std::move(value)) {}

    // Reading never fails: a value of another type gives an empty result.
    [[nodiscard]] std::optional<double> number() const;
    [[nodiscard]] std::string string() const;
    [[nodiscard]] const Array& array() const;
    [[nodiscard]] bool isObject() const { return std::holds_alternative<Object>(m_data); }
    /// The member of an object, or null. The last one counts if a name occurs twice.
    [[nodiscard]] const JsonValue& operator[](std::string_view name) const;

    void add(std::string name, JsonValue value); ///< turns anything else into an object

    [[nodiscard]] std::string toText() const;
    /// Refuses more than 4 MB of text and more than 32 nested levels.
    [[nodiscard]] static Result<JsonValue> parse(std::string_view text);

private:
    void write(std::string& out) const;
    std::variant<std::monostate, bool, double, std::string, Array, Object> m_data;
};

/// The shortest text that reads back as the same number, always with a point.
[[nodiscard]] std::string numberText(double value);

} // namespace loom::production
