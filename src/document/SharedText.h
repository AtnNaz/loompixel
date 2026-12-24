#pragma once

#include <memory>
#include <string>
#include <utility>

namespace loom {

/// A text that is not changed any more. Copies share it, so that every undo step can
/// keep the data of all modules, which may be megabytes.
class SharedText {
public:
    SharedText() = default;
    SharedText(std::string text) : m_text(std::make_shared<const std::string>(std::move(text))) {}
    SharedText(const char* text) : SharedText(std::string(text)) {}

    [[nodiscard]] const std::string& str() const
    {
        static const std::string kEmpty;
        return m_text ? *m_text : kEmpty;
    }
    operator const std::string&() const { return str(); }

    friend bool operator==(const SharedText& a, const SharedText& b) { return a.m_text == b.m_text || a.str() == b.str(); }

private:
    std::shared_ptr<const std::string> m_text;
};

} // namespace loom
