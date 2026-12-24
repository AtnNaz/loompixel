#include "textile/TextileJson.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QString>

#include <cmath>
#include <optional>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr int kVersion = 2;
/// More than the largest valid data needs.
constexpr std::size_t kMaxJsonBytes = std::size_t{64} * 1024 * 1024;

Error corrupt() { return {ErrorCode::CorruptData, "The weaving data of this design is damaged."}; }

QString text(const std::string& value) { return QString::fromStdString(value); }

/// Reads members of an object. Missing ones keep their value; one of a wrong
/// type makes the whole result invalid.
class Reader {
public:
    explicit Reader(QJsonObject object) : m_object(std::move(object)) {}

    void read(QLatin1StringView key, int& target)
    {
        double value = target;
        read(key, value);
        if (value != std::floor(value) || std::abs(value) > 1e9)
            m_valid = false;
        else
            target = static_cast<int>(value);
    }
    void read(QLatin1StringView key, double& target)
    {
        const QJsonValue value = m_object.value(key);
        if (value.isDouble())
            target = value.toDouble();
        else if (!value.isUndefined())
            m_valid = false;
    }
    void read(QLatin1StringView key, std::string& target)
    {
        const QJsonValue value = m_object.value(key);
        if (value.isString())
            target = value.toString().toStdString();
        else if (!value.isUndefined())
            m_valid = false;
    }
    void read(QLatin1StringView key, bool& target)
    {
        const QJsonValue value = m_object.value(key);
        if (value.isBool())
            target = value.toBool();
        else if (!value.isUndefined())
            m_valid = false;
    }
    [[nodiscard]] QJsonArray array(QLatin1StringView key)
    {
        const QJsonValue value = m_object.value(key);
        if (!value.isArray() && !value.isUndefined())
            m_valid = false;
        return value.toArray();
    }
    [[nodiscard]] QJsonObject object(QLatin1StringView key)
    {
        const QJsonValue value = m_object.value(key);
        if (!value.isObject() && !value.isUndefined())
            m_valid = false;
        return value.toObject();
    }
    [[nodiscard]] bool contains(QLatin1StringView key) const { return m_object.contains(key); }
    [[nodiscard]] bool isValid() const { return m_valid; }

private:
    QJsonObject m_object;
    bool m_valid = true;
};

QJsonArray sequenceToJson(const std::vector<ThreadGroup>& sequence)
{
    QJsonArray list;
    for (const ThreadGroup& group : sequence)
        list.append(QJsonObject{{u"color"_s, text(toHex(group.color))}, {u"count"_s, group.count}});
    return list;
}

std::optional<std::vector<ThreadGroup>> sequenceFromJson(const QJsonArray& list)
{
    if (list.size() > static_cast<qsizetype>(TextileData::kMaxThreadGroups))
        return std::nullopt;
    std::vector<ThreadGroup> sequence;
    for (const QJsonValue& value : list) {
        Reader reader(value.toObject());
        std::string color;
        ThreadGroup group;
        reader.read("color"_L1, color);
        reader.read("count"_L1, group.count);
        const std::optional<Rgba8> parsed = colorFromHex(color);
        if (!reader.isValid() || !parsed)
            return std::nullopt;
        group.color = *parsed;
        sequence.push_back(group);
    }
    return sequence;
}

/// Everything that version 1 does not know: several thread systems, compound
/// weaves and separate limits for the back.
bool needsVersion2(const TextileData& data)
{
    constexpr std::size_t kMaxGroupsBefore = 1024;
    if (data.warp.size() > kMaxGroupsBefore || data.weft.size() > kMaxGroupsBefore)
        return true;
    return data.isLayered() || data.warpOrder.size() > 1 || data.weftOrder.size() > 1 || !data.compounds.empty() || !data.yarnRules.empty() || data.harness || !data.bindings.empty()
        || !data.warpName.empty() || !data.weftName.empty() || data.machine.maxWarpFloatBack > 0
        || data.machine.maxWeftFloatBack > 0;
}

QJsonArray systemsToJson(const std::vector<ThreadSystem>& systems)
{
    QJsonArray list;
    for (const ThreadSystem& system : systems)
        list.append(QJsonObject{{u"name"_s, text(system.name)}, {u"colors"_s, sequenceToJson(system.colors)}});
    return list;
}

bool systemsFromJson(const QJsonArray& list, std::vector<ThreadSystem>& systems)
{
    if (list.size() >= TextileData::kMaxSystems)
        return false;
    for (const QJsonValue& value : list) {
        Reader reader(value.toObject());
        ThreadSystem system;
        reader.read("name"_L1, system.name);
        auto colors = sequenceFromJson(reader.array("colors"_L1));
        if (!reader.isValid() || !colors)
            return false;
        system.colors = std::move(*colors);
        systems.push_back(std::move(system));
    }
    return true;
}

QJsonArray orderToJson(const SystemOrder& order)
{
    QJsonArray list;
    for (const int system : order)
        list.append(system);
    return list;
}

bool orderFromJson(const QJsonArray& list, SystemOrder& order)
{
    if (list.isEmpty() || list.size() > static_cast<qsizetype>(TextileData::kMaxOrder))
        return false;
    order.clear();
    for (const QJsonValue& value : list) {
        const double system = value.toDouble(-1.0);
        if (system != std::floor(system) || system < 0.0 || system >= TextileData::kMaxSystems)
            return false;
        order.push_back(static_cast<int>(system));
    }
    return true;
}

QJsonObject compoundToJson(const CompoundWeave& compound)
{
    QJsonArray crossings;
    for (const Crossing& item : compound.crossings) {
        if (item.kind != Crossing::Kind::Weave) {
            crossings.append(item.kind == Crossing::Kind::WarpAbove ? u"above"_s : u"below"_s);
            continue;
        }
        crossings.append(QJsonObject{{u"weave"_s, text(item.weave)}, {u"shiftEnds"_s, item.shiftEnds},
                                     {u"shiftPicks"_s, item.shiftPicks}, {u"inverted"_s, item.inverted}});
    }
    return {{u"id"_s, text(compound.id)}, {u"name"_s, text(compound.name)}, {u"crossings"_s, crossings}};
}

/// The number of systems is not stored: it is that of the design.
bool compoundFromJson(const QJsonObject& object, CompoundWeave& compound)
{
    Reader reader(object);
    reader.read("id"_L1, compound.id);
    reader.read("name"_L1, compound.name);
    const QJsonArray crossings = reader.array("crossings"_L1);
    if (crossings.size() > TextileData::kMaxSystems * TextileData::kMaxSystems)
        return false;
    compound.crossings.clear();
    for (const QJsonValue& value : crossings) {
        Crossing item;
        if (value.isString()) {
            if (value != "above"_L1 && value != "below"_L1)
                return false;
            item.kind = value == "above"_L1 ? Crossing::Kind::WarpAbove : Crossing::Kind::WarpBelow;
        } else {
            Reader crossing(value.toObject());
            item.kind = Crossing::Kind::Weave;
            crossing.read("weave"_L1, item.weave);
            crossing.read("shiftEnds"_L1, item.shiftEnds);
            crossing.read("shiftPicks"_L1, item.shiftPicks);
            crossing.read("inverted"_L1, item.inverted);
            if (!crossing.isValid())
                return false;
        }
        compound.crossings.push_back(std::move(item));
    }
    return reader.isValid();
}

} // namespace

QJsonObject machineToJson(const MachineProfile& profile)
{
    QJsonObject object{{u"name"_s, text(profile.name)},
            {u"hooks"_s, profile.hooks},
            {u"repeatsAcross"_s, profile.repeatsAcross},
            {u"maxWarpFloat"_s, profile.maxWarpFloat},
            {u"maxWeftFloat"_s, profile.maxWeftFloat},
            {u"maxWarpColors"_s, profile.maxWarpColors},
            {u"maxWeftColors"_s, profile.maxWeftColors},
            {u"minEndsPerCm"_s, profile.minEndsPerCm},
            {u"maxEndsPerCm"_s, profile.maxEndsPerCm},
            {u"minPicksPerCm"_s, profile.minPicksPerCm},
            {u"maxPicksPerCm"_s, profile.maxPicksPerCm},
            {u"workingWidthCm"_s, profile.workingWidthCm}};
    if (profile.maxWarpFloatBack > 0)
        object.insert(u"maxWarpFloatBack"_s, profile.maxWarpFloatBack);
    if (profile.maxWeftFloatBack > 0)
        object.insert(u"maxWeftFloatBack"_s, profile.maxWeftFloatBack);
    return object;
}

Result<MachineProfile> machineFromJson(const QJsonObject& object)
{
    Reader reader(object);
    MachineProfile profile;
    reader.read("name"_L1, profile.name);
    reader.read("hooks"_L1, profile.hooks);
    reader.read("repeatsAcross"_L1, profile.repeatsAcross);
    reader.read("maxWarpFloat"_L1, profile.maxWarpFloat);
    reader.read("maxWeftFloat"_L1, profile.maxWeftFloat);
    reader.read("maxWarpFloatBack"_L1, profile.maxWarpFloatBack);
    reader.read("maxWeftFloatBack"_L1, profile.maxWeftFloatBack);
    reader.read("maxWarpColors"_L1, profile.maxWarpColors);
    reader.read("maxWeftColors"_L1, profile.maxWeftColors);
    reader.read("minEndsPerCm"_L1, profile.minEndsPerCm);
    reader.read("maxEndsPerCm"_L1, profile.maxEndsPerCm);
    reader.read("minPicksPerCm"_L1, profile.minPicksPerCm);
    reader.read("maxPicksPerCm"_L1, profile.maxPicksPerCm);
    reader.read("workingWidthCm"_L1, profile.workingWidthCm);
    if (!reader.isValid() || !checkMachineProfile(profile))
        return Error{ErrorCode::CorruptData, "The machine profile is not valid."};
    return profile;
}

namespace {

constexpr const char* kSectionKinds[] = {"straight", "pointed", "manual", "selvedge"};
constexpr const char* kReservedContents[] = {"empty", "down", "up", "weave", "weftColor"};

/// The place of a word in a list; -1 if it is not there.
template <std::size_t count>
int indexOf(const char* const (&words)[count], const std::string& word)
{
    for (std::size_t i = 0; i < count; ++i) {
        if (word == words[i])
            return static_cast<int>(i);
    }
    return -1;
}

} // namespace

QJsonObject harnessToJson(const HarnessPlan& plan)
{
    QJsonArray sections;
    for (const HarnessSection& item : plan.sections) {
        QJsonObject section{{u"kind"_s, QLatin1StringView(kSectionKinds[static_cast<std::size_t>(item.kind)])}};
        if (item.kind == HarnessSection::Kind::Manual) {
            section.insert(u"order"_s, text(item.order));
        } else {
            section.insert(u"firstHook"_s, item.firstHook + 1);
            section.insert(u"hooks"_s, item.hooks);
            section.insert(u"repeats"_s, item.repeats);
            section.insert(u"reversed"_s, item.reversed);
        }
        if (item.kind == HarnessSection::Kind::Pointed)
            section.insert(u"doublePoints"_s, item.doublePoints);
        if (item.kind == HarnessSection::Kind::Selvedge)
            section.insert(u"weave"_s, text(item.weave));
        sections.append(section);
    }
    QJsonArray reserved;
    for (const ReservedHooks& item : plan.reserved) {
        QJsonObject entry{{u"name"_s, text(item.name)},
                          {u"content"_s, QLatin1StringView(kReservedContents[static_cast<std::size_t>(item.content)])},
                          {u"firstHook"_s, item.firstHook + 1},
                          {u"hooks"_s, item.hooks}};
        if (item.content == ReservedHooks::Content::Weave)
            entry.insert(u"weave"_s, text(item.weave));
        if (item.content == ReservedHooks::Content::WeftColor)
            entry.insert(u"color"_s, text(toHex(item.color)));
        reserved.append(entry);
    }
    return {{u"name"_s, text(plan.name)}, {u"hooks"_s, plan.hooks}, {u"sections"_s, sections}, {u"reserved"_s, reserved}};
}

Result<HarnessPlan> harnessFromJson(const QJsonObject& object)
{
    const Error invalid{ErrorCode::CorruptData, "The harness plan is not valid."};
    Reader reader(object);
    HarnessPlan plan;
    reader.read("name"_L1, plan.name);
    reader.read("hooks"_L1, plan.hooks);
    const QJsonArray sections = reader.array("sections"_L1);
    const QJsonArray reserved = reader.array("reserved"_L1);
    constexpr auto kMost = static_cast<qsizetype>(HarnessPlan::kMaxSections);
    if (!reader.isValid() || sections.size() > kMost || reserved.size() > kMost)
        return invalid;
    for (const QJsonValue& value : sections) {
        Reader entry(value.toObject());
        HarnessSection item;
        std::string kind;
        int first = 1;
        entry.read("kind"_L1, kind);
        entry.read("firstHook"_L1, first);
        entry.read("hooks"_L1, item.hooks);
        entry.read("repeats"_L1, item.repeats);
        entry.read("reversed"_L1, item.reversed);
        entry.read("doublePoints"_L1, item.doublePoints);
        entry.read("order"_L1, item.order);
        entry.read("weave"_L1, item.weave);
        const int index = indexOf(kSectionKinds, kind);
        if (!entry.isValid() || index < 0)
            return invalid;
        item.kind = static_cast<HarnessSection::Kind>(index);
        item.firstHook = first - 1;
        plan.sections.push_back(std::move(item));
    }
    for (const QJsonValue& value : reserved) {
        Reader entry(value.toObject());
        ReservedHooks item;
        std::string content;
        std::string color = toHex(item.color);
        int first = 1;
        entry.read("name"_L1, item.name);
        entry.read("content"_L1, content);
        entry.read("firstHook"_L1, first);
        entry.read("hooks"_L1, item.hooks);
        entry.read("weave"_L1, item.weave);
        entry.read("color"_L1, color);
        const int index = indexOf(kReservedContents, content);
        const std::optional<Rgba8> parsed = colorFromHex(color);
        if (!entry.isValid() || index < 0 || !parsed)
            return invalid;
        item.content = static_cast<ReservedHooks::Content>(index);
        item.firstHook = first - 1;
        item.color = *parsed;
        plan.reserved.push_back(std::move(item));
    }
    if (!checkHarnessValues(plan))
        return invalid;
    return plan;
}

std::string writeTextileData(const TextileData& data)
{
    QJsonArray weaves;
    for (const DesignWeave& item : data.weaves)
        weaves.append(QJsonObject{{u"id"_s, text(item.id)}, {u"name"_s, text(item.name)}, {u"draft"_s, text(item.weave.toText())}});
    QJsonArray assignments;
    for (const WeaveAssignment& item : data.assignments)
        assignments.append(QJsonObject{{u"color"_s, text(toHex(item.color))}, {u"weave"_s, text(item.weave)}});
    // Older versions of the program can open everything that they understand.
    const bool extended = needsVersion2(data);
    QJsonObject root{
        {u"version"_s, extended ? kVersion : 1},
        {u"endsPerCm"_s, data.endsPerCm},
        {u"picksPerCm"_s, data.picksPerCm},
        {u"endsPerPixel"_s, data.endsPerPixel},
        {u"picksPerPixel"_s, data.picksPerPixel},
        {u"hooks"_s, data.hooks},
        {u"repeatsAcross"_s, data.repeatsAcross},
        {u"warp"_s, sequenceToJson(data.warp)},
        {u"weft"_s, sequenceToJson(data.weft)},
        {u"origin"_s, data.origin == WeaveOrigin::Area ? u"area"_s : u"cloth"_s},
        {u"groundWeave"_s, text(data.groundWeave)},
        {u"weaves"_s, weaves},
        {u"assignments"_s, assignments},
        {u"machine"_s, machineToJson(data.machine)},
    };
    if (extended) {
        QJsonArray compounds;
        for (const CompoundWeave& item : data.compounds)
            compounds.append(compoundToJson(item));
        root.insert(u"warpName"_s, text(data.warpName));
        root.insert(u"weftName"_s, text(data.weftName));
        root.insert(u"extraWarps"_s, systemsToJson(data.extraWarps));
        root.insert(u"extraWefts"_s, systemsToJson(data.extraWefts));
        root.insert(u"warpOrder"_s, orderToJson(data.warpOrder));
        root.insert(u"weftOrder"_s, orderToJson(data.weftOrder));
        root.insert(u"compounds"_s, compounds);
        QJsonArray rules;
        for (const YarnRule& rule : data.yarnRules)
            rules.append(QJsonObject{{u"color"_s, text(toHex(rule.design))}, {u"warp"_s, rule.warp}, {u"system"_s, rule.system},
                                     {u"yarn"_s, text(toHex(rule.yarn))}});
        root.insert(u"yarnRules"_s, rules);
        if (!data.bindings.empty()) {
            // One list of numbers: end, pick, 1 for warp up.
            QJsonArray points;
            for (const BindingPoint& point : data.bindings) {
                points.append(point.end);
                points.append(point.pick);
                points.append(point.warpUp ? 1 : 0);
            }
            root.insert(u"bindings"_s, QJsonObject{{u"ends"_s, data.bindingsSize.width}, {u"picks"_s, data.bindingsSize.height}, {u"points"_s, points}});
        }
        if (data.harness)
            root.insert(u"harness"_s, harnessToJson(*data.harness));
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

Result<TextileData> readTextileData(const std::string& json)
{
    if (json.size() > kMaxJsonBytes)
        return corrupt();
    const QJsonDocument document = QJsonDocument::fromJson(QByteArray::fromStdString(json));
    if (!document.isObject())
        return corrupt();
    Reader root(document.object());
    int version = 0;
    root.read("version"_L1, version);
    if (!root.isValid() || version < 1)
        return corrupt();
    if (version > kVersion)
        return Error{ErrorCode::UnsupportedVersion,
                     "The weaving data of this design was written by a newer version of LoomPixel."};

    TextileData data;
    root.read("endsPerCm"_L1, data.endsPerCm);
    root.read("picksPerCm"_L1, data.picksPerCm);
    root.read("endsPerPixel"_L1, data.endsPerPixel);
    root.read("picksPerPixel"_L1, data.picksPerPixel);
    root.read("hooks"_L1, data.hooks);
    root.read("repeatsAcross"_L1, data.repeatsAcross);
    root.read("groundWeave"_L1, data.groundWeave);
    std::string origin = "cloth";
    root.read("origin"_L1, origin);
    if (origin != "cloth" && origin != "area")
        return corrupt();
    data.origin = origin == "area" ? WeaveOrigin::Area : WeaveOrigin::Cloth;
    for (const auto& [key, target] : {std::pair{"warp"_L1, &data.warp}, std::pair{"weft"_L1, &data.weft}}) {
        if (!root.contains(key))
            continue;
        auto sequence = sequenceFromJson(root.array(key));
        if (!sequence)
            return corrupt();
        *target = std::move(*sequence);
    }

    if (version >= 2) {
        root.read("warpName"_L1, data.warpName);
        root.read("weftName"_L1, data.weftName);
        if (!systemsFromJson(root.array("extraWarps"_L1), data.extraWarps)
            || !systemsFromJson(root.array("extraWefts"_L1), data.extraWefts)
            || (root.contains("warpOrder"_L1) && !orderFromJson(root.array("warpOrder"_L1), data.warpOrder))
            || (root.contains("weftOrder"_L1) && !orderFromJson(root.array("weftOrder"_L1), data.weftOrder)))
            return corrupt();
        const QJsonArray compounds = root.array("compounds"_L1);
        if (compounds.size() > static_cast<qsizetype>(TextileData::kMaxCompounds))
            return corrupt();
        for (const QJsonValue& value : compounds) {
            CompoundWeave item;
            item.warps = data.warpSystems();
            item.wefts = data.weftSystems();
            if (!compoundFromJson(value.toObject(), item))
                return corrupt();
            data.compounds.push_back(std::move(item));
        }
        if (root.contains("bindings"_L1)) {
            Reader reader(root.object("bindings"_L1));
            reader.read("ends"_L1, data.bindingsSize.width);
            reader.read("picks"_L1, data.bindingsSize.height);
            const QJsonArray points = reader.array("points"_L1);
            if (!reader.isValid() || points.size() % 3 != 0 || points.size() / 3 > static_cast<qsizetype>(TextileData::kMaxBindings))
                return corrupt();
            for (qsizetype i = 0; i < points.size(); i += 3) {
                const int up = points[i + 2].toInt(-1);
                if (up != 0 && up != 1)
                    return corrupt();
                data.bindings.push_back({points[i].toInt(-1), points[i + 1].toInt(-1), up == 1});
            }
        }
        if (root.contains("harness"_L1)) {
            Result<HarnessPlan> harness = harnessFromJson(root.object("harness"_L1));
            if (!harness)
                return corrupt();
            data.harness = std::move(harness).value();
        }
        const QJsonArray rules = root.array("yarnRules"_L1);
        if (rules.size() > static_cast<qsizetype>(TextileData::kMaxYarnRules))
            return corrupt();
        for (const QJsonValue& value : rules) {
            Reader reader(value.toObject());
            YarnRule rule;
            std::string design;
            std::string yarn;
            reader.read("color"_L1, design);
            reader.read("warp"_L1, rule.warp);
            reader.read("system"_L1, rule.system);
            reader.read("yarn"_L1, yarn);
            const std::optional<Rgba8> parsedDesign = colorFromHex(design);
            const std::optional<Rgba8> parsedYarn = colorFromHex(yarn);
            if (!reader.isValid() || !parsedDesign || !parsedYarn)
                return corrupt();
            rule.design = *parsedDesign;
            rule.yarn = *parsedYarn;
            data.yarnRules.push_back(rule);
        }
    }

    const QJsonArray weaves = root.array("weaves"_L1);
    const QJsonArray assignments = root.array("assignments"_L1);
    if (weaves.size() > static_cast<qsizetype>(TextileData::kMaxWeaves)
        || assignments.size() > static_cast<qsizetype>(TextileData::kMaxAssignments))
        return corrupt();
    for (const QJsonValue& value : weaves) {
        Reader reader(value.toObject());
        DesignWeave item;
        std::string draft;
        reader.read("id"_L1, item.id);
        reader.read("name"_L1, item.name);
        reader.read("draft"_L1, draft);
        Result<Weave> weave = Weave::fromText(draft);
        if (!reader.isValid() || !weave)
            return corrupt();
        item.weave = std::move(weave).value();
        data.weaves.push_back(std::move(item));
    }
    for (const QJsonValue& value : assignments) {
        Reader reader(value.toObject());
        WeaveAssignment item;
        std::string color;
        reader.read("color"_L1, color);
        reader.read("weave"_L1, item.weave);
        const std::optional<Rgba8> parsed = colorFromHex(color);
        if (!reader.isValid() || !parsed)
            return corrupt();
        item.color = *parsed;
        data.assignments.push_back(std::move(item));
    }
    Result<MachineProfile> machine = machineFromJson(root.object("machine"_L1));
    if (!machine)
        return corrupt();
    data.machine = std::move(machine).value();
    if (!root.isValid() || !checkTextileData(data))
        return corrupt();
    return data;
}

Result<TextileData> textileDataOf(const DocumentState& state)
{
    const auto found = state.extensions.find(kTextileExtension);
    if (found == state.extensions.end())
        return defaultTextileData(state);
    return readTextileData(found->second);
}

} // namespace loom
