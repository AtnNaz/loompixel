#include "production/Json.h"

#include <cmath>
#include <cstdint>
#include <locale>
#include <sstream>

namespace loom::production {
namespace {

constexpr std::size_t kMaxText = std::size_t{4} << 20;
constexpr int kMaxDepth = 32;

// Streams with the classic locale: strtod() and printf() follow the locale of
// the process, and not every supported library has to_chars() for double.
std::optional<double> readNumber(const std::string& text)
{
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    double value = 0.0;
    stream >> value;
    if (stream.fail() || stream.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value))
        return std::nullopt;
    return value;
}

void writeString(std::string& out, const std::string& text)
{
    static constexpr char kHex[] = "0123456789abcdef";
    out += '"';
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\')
            (out += '\\') += c;
        else if (c == '\n')
            out += "\\n";
        else if (byte < 0x20)
            ((out += "\\u00") += kHex[byte >> 4]) += kHex[byte & 15];
        else
            out += c;
    }
    out += '"';
}

void appendUtf8(std::string& out, std::uint32_t code)
{
    const auto put = [&out](std::uint32_t byte) { out += static_cast<char>(static_cast<unsigned char>(byte)); };
    if (code < 0x80) {
        put(code);
    } else if (code < 0x800) {
        put(0xC0 | code >> 6);
        put(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        put(0xE0 | code >> 12);
        put(0x80 | (code >> 6 & 0x3F));
        put(0x80 | (code & 0x3F));
    } else {
        put(0xF0 | code >> 18);
        put(0x80 | (code >> 12 & 0x3F));
        put(0x80 | (code >> 6 & 0x3F));
        put(0x80 | (code & 0x3F));
    }
}

class Parser {
public:
    explicit Parser(std::string_view text) : m_text(text) {}

    std::optional<JsonValue> document()
    {
        std::optional<JsonValue> value = parseValue(0);
        skipSpace();
        return value && m_position == m_text.size() ? value : std::nullopt;
    }

private:
    void skipSpace()
    {
        while (m_position < m_text.size() && std::string_view(" \t\r\n").find(m_text[m_position]) != std::string_view::npos)
            ++m_position;
    }
    bool take(char expected)
    {
        skipSpace();
        if (m_position >= m_text.size() || m_text[m_position] != expected)
            return false;
        ++m_position;
        return true;
    }
    bool takeWord(std::string_view word)
    {
        if (m_text.substr(m_position, word.size()) != word)
            return false;
        m_position += word.size();
        return true;
    }

    std::optional<JsonValue> parseValue(int depth)
    {
        skipSpace();
        if (depth > kMaxDepth || m_position >= m_text.size())
            return std::nullopt;
        switch (m_text[m_position]) {
        case '{': return parseObject(depth);
        case '[': return parseArray(depth);
        case '"': {
            std::optional<std::string> text = parseString();
            return text ? std::optional<JsonValue>(std::move(*text)) : std::nullopt;
        }
        case 't': return takeWord("true") ? std::optional<JsonValue>(true) : std::nullopt;
        case 'f': return takeWord("false") ? std::optional<JsonValue>(false) : std::nullopt;
        case 'n': return takeWord("null") ? std::optional<JsonValue>(JsonValue()) : std::nullopt;
        default: break;
        }
        const std::size_t begin = m_position;
        while (m_position < m_text.size()
               && std::string_view("+-.0123456789eE").find(m_text[m_position]) != std::string_view::npos)
            ++m_position;
        const std::optional<double> value = readNumber(std::string(m_text.substr(begin, m_position - begin)));
        return value ? std::optional<JsonValue>(*value) : std::nullopt;
    }

    std::optional<JsonValue> parseArray(int depth)
    {
        ++m_position;
        JsonValue::Array array;
        if (take(']'))
            return JsonValue(std::move(array));
        do {
            std::optional<JsonValue> value = parseValue(depth + 1);
            if (!value)
                return std::nullopt;
            array.push_back(std::move(*value));
        } while (take(','));
        return take(']') ? std::optional<JsonValue>(std::move(array)) : std::nullopt;
    }

    std::optional<JsonValue> parseObject(int depth)
    {
        ++m_position;
        JsonValue::Object object;
        if (take('}'))
            return JsonValue(std::move(object));
        do {
            skipSpace();
            std::optional<std::string> name = parseString();
            if (!name || !take(':'))
                return std::nullopt;
            std::optional<JsonValue> value = parseValue(depth + 1);
            if (!value)
                return std::nullopt;
            object.emplace_back(std::move(*name), std::move(*value));
        } while (take(','));
        return take('}') ? std::optional<JsonValue>(std::move(object)) : std::nullopt;
    }

    std::optional<std::uint32_t> parseHex4()
    {
        if (m_text.size() - m_position < 4)
            return std::nullopt;
        std::uint32_t code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = m_text[m_position++];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0)
                return std::nullopt;
            code = code * 16 + static_cast<std::uint32_t>(digit);
        }
        return code;
    }

    std::optional<std::string> parseString()
    {
        if (m_position >= m_text.size() || m_text[m_position] != '"')
            return std::nullopt;
        ++m_position;
        std::string out;
        while (m_position < m_text.size()) {
            const char c = m_text[m_position++];
            if (c == '"')
                return out;
            if (static_cast<unsigned char>(c) < 0x20)
                return std::nullopt;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (m_position >= m_text.size())
                return std::nullopt;
            switch (m_text[m_position++]) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                std::optional<std::uint32_t> code = parseHex4();
                if (!code || (*code >= 0xDC00 && *code < 0xE000))
                    return std::nullopt;
                if (*code >= 0xD800 && *code < 0xDC00) {
                    if (!takeWord("\\u"))
                        return std::nullopt;
                    const std::optional<std::uint32_t> low = parseHex4();
                    if (!low || *low < 0xDC00 || *low >= 0xE000)
                        return std::nullopt;
                    code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
                }
                appendUtf8(out, *code);
                break;
            }
            default: return std::nullopt;
            }
        }
        return std::nullopt;
    }

    std::string_view m_text;
    std::size_t m_position = 0;
};

} // namespace

std::string numberText(double value)
{
    if (!std::isfinite(value))
        return "0";
    for (const int precision : {15, 17}) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream.precision(precision);
        stream << value;
        if (precision == 17 || readNumber(stream.str()) == value)
            return stream.str();
    }
    return "0";
}

std::optional<double> JsonValue::number() const
{
    const auto* value = std::get_if<double>(&m_data);
    return value ? std::optional<double>(*value) : std::nullopt;
}

std::string JsonValue::string() const
{
    const auto* value = std::get_if<std::string>(&m_data);
    return value ? *value : std::string();
}

const JsonValue::Array& JsonValue::array() const
{
    static const Array kEmpty;
    const auto* value = std::get_if<Array>(&m_data);
    return value ? *value : kEmpty;
}

const JsonValue& JsonValue::operator[](std::string_view name) const
{
    static const JsonValue kNull;
    if (const auto* object = std::get_if<Object>(&m_data)) {
        for (auto it = object->rbegin(); it != object->rend(); ++it) {
            if (it->first == name)
                return it->second;
        }
    }
    return kNull;
}

void JsonValue::add(std::string name, JsonValue value)
{
    if (!isObject())
        m_data = Object();
    std::get<Object>(m_data).emplace_back(std::move(name), std::move(value));
}

void JsonValue::write(std::string& out) const
{
    if (const auto* flag = std::get_if<bool>(&m_data)) {
        out += *flag ? "true" : "false";
    } else if (const auto* value = std::get_if<double>(&m_data)) {
        out += numberText(*value);
    } else if (const auto* text = std::get_if<std::string>(&m_data)) {
        writeString(out, *text);
    } else if (const auto* array = std::get_if<Array>(&m_data)) {
        out += '[';
        for (std::size_t i = 0; i < array->size(); ++i) {
            out += i == 0 ? "" : ",";
            (*array)[i].write(out);
        }
        out += ']';
    } else if (const auto* object = std::get_if<Object>(&m_data)) {
        out += '{';
        for (std::size_t i = 0; i < object->size(); ++i) {
            out += i == 0 ? "" : ",";
            writeString(out, (*object)[i].first);
            out += ':';
            (*object)[i].second.write(out);
        }
        out += '}';
    } else {
        out += "null";
    }
}

std::string JsonValue::toText() const
{
    std::string out;
    write(out);
    return out;
}

Result<JsonValue> JsonValue::parse(std::string_view text)
{
    if (text.size() > kMaxText)
        return Error{ErrorCode::LimitExceeded, "The data is too large."};
    std::optional<JsonValue> value = Parser(text).document();
    if (!value)
        return Error{ErrorCode::CorruptData, "The data is not valid JSON."};
    return std::move(*value);
}

} // namespace loom::production
