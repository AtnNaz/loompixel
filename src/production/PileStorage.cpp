#include "production/PileStorage.h"

#include "production/Json.h"

#include <cmath>
#include <optional>
#include <utility>

namespace loom::production {
namespace {

constexpr double kVersion = 1.0;

Error corrupt() { return Error{ErrorCode::CorruptData, "The data of the pile carpet is damaged."}; }

const char* nameOf(PileKind kind) { return kind == PileKind::Loop ? "loop" : "cut"; }

/// Reads members and remembers whether all of them made sense.
class Reader {
public:
    explicit Reader(const JsonValue& object) : m_object(object), m_ok(object.isObject()) {}

    void read(std::string_view name, int& value)
    {
        const std::optional<double> number = m_object[name].number();
        if (!number || *number != std::floor(*number) || std::fabs(*number) > 1e9)
            m_ok = false;
        else
            value = static_cast<int>(*number);
    }
    /// A member that may be absent.
    void read(std::string_view name, std::optional<double>& value) { value = m_object[name].number(); }
    void read(std::string_view name, Rgba8& value)
    {
        const std::optional<Rgba8> color = colorFromHex(m_object[name].string());
        m_ok = m_ok && color && color->a == 255;
        value = color.value_or(kBlack);
    }
    void read(std::string_view name, PileKind& value)
    {
        const std::string text = m_object[name].string();
        m_ok = m_ok && (text == "cut" || text == "loop");
        value = text == "loop" ? PileKind::Loop : PileKind::Cut;
    }
    [[nodiscard]] bool flag(std::string_view name) const { return m_object[name].number().value_or(0.0) != 0.0; }
    [[nodiscard]] bool ok() const { return m_ok; }

private:
    const JsonValue& m_object;
    bool m_ok;
};

} // namespace

std::string pileToJson(const PileCarpet& carpet)
{
    JsonValue root;
    root.add("version", kVersion);
    root.add("pile", nameOf(carpet.kind));
    root.add("faceToFace", carpet.faceToFace ? 1.0 : 0.0);
    root.add("substitute", carpet.substitute ? 1.0 : 0.0);
    root.add("tuftsX", double(carpet.tuftsPerPixelX));
    root.add("tuftsY", double(carpet.tuftsPerPixelY));
    root.add("machineFrames", double(carpet.machineFrames));
    if (carpet.deadCrimp)
        root.add("deadCrimp", *carpet.deadCrimp);
    JsonValue::Array frames;
    for (const PileFrame& frame : carpet.frames) {
        JsonValue::Array colors;
        for (const ThreadGroup& group : frame.colors) {
            JsonValue entry;
            entry.add("color", toHex(group.color));
            entry.add("threads", double(group.count));
            colors.push_back(std::move(entry));
        }
        JsonValue entry;
        entry.add("name", frame.name);
        entry.add("yarns", std::move(colors));
        frames.push_back(std::move(entry));
    }
    root.add("frames", std::move(frames));
    JsonValue::Array rules;
    for (const PileRule& rule : carpet.rules) {
        JsonValue entry;
        entry.add("design", toHex(rule.design));
        if (rule.yarn)
            entry.add("yarn", toHex(*rule.yarn));
        if (rule.frame >= 0)
            entry.add("frame", double(rule.frame));
        entry.add("pile", nameOf(rule.kind));
        if (rule.height)
            entry.add("height", *rule.height);
        rules.push_back(std::move(entry));
    }
    root.add("rules", std::move(rules));
    return root.toText();
}

Result<PileCarpet> pileFromJson(std::string_view text)
{
    const Result<JsonValue> parsed = JsonValue::parse(text);
    if (!parsed)
        return parsed.error();
    const JsonValue& root = parsed.value();
    const std::optional<double> version = root["version"].number();
    if (!version || *version < 1.0)
        return corrupt();
    if (*version >= kVersion + 1.0)
        return Error{ErrorCode::UnsupportedVersion, "The data of the pile carpet was written by a newer version of LoomPixel."};
    PileCarpet carpet;
    Reader reader(root);
    reader.read("pile", carpet.kind);
    carpet.faceToFace = reader.flag("faceToFace");
    carpet.substitute = reader.flag("substitute");
    reader.read("tuftsX", carpet.tuftsPerPixelX);
    reader.read("tuftsY", carpet.tuftsPerPixelY);
    reader.read("machineFrames", carpet.machineFrames);
    reader.read("deadCrimp", carpet.deadCrimp);
    if (!reader.ok() || root["frames"].array().size() > PileCarpet::kMaxFrames || root["rules"].array().size() > PileCarpet::kMaxRules)
        return corrupt();
    for (const JsonValue& entry : root["frames"].array()) {
        PileFrame frame{entry["name"].string(), {}};
        for (const JsonValue& yarn : entry["yarns"].array()) {
            ThreadGroup group;
            Reader threads(yarn);
            threads.read("color", group.color);
            threads.read("threads", group.count);
            if (!threads.ok())
                return corrupt();
            frame.colors.push_back(group);
        }
        carpet.frames.push_back(std::move(frame));
    }
    for (const JsonValue& entry : root["rules"].array()) {
        PileRule rule;
        Reader members(entry);
        members.read("design", rule.design);
        if (!entry["yarn"].string().empty()) {
            rule.yarn.emplace();
            members.read("yarn", *rule.yarn);
        }
        if (entry["frame"].number())
            members.read("frame", rule.frame);
        members.read("pile", rule.kind);
        members.read("height", rule.height);
        if (!members.ok())
            return corrupt();
        carpet.rules.push_back(rule);
    }
    if (!checkPileCarpet(carpet))
        return corrupt();
    return carpet;
}

Result<PileCarpet> pileCarpet(const DocumentState& state)
{
    const auto it = state.extensions.find(kPileExtension);
    return it == state.extensions.end() ? Result<PileCarpet>(PileCarpet{}) : pileFromJson(it->second.str());
}

void setPileCarpet(DocumentState& state, const PileCarpet& carpet)
{
    if (carpet == PileCarpet{})
        state.extensions.erase(kPileExtension);
    else
        state.extensions[kPileExtension] = pileToJson(carpet);
}

} // namespace loom::production
