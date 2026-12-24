#include "textile/WifReader.h"

#include "textile/ThreadSelection.h"
#include "textile/WeaveTools.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;
constexpr int kMaxShafts = 4096;

Error damaged(const char* text) { return Error{ErrorCode::CorruptData, text}; }

std::string_view trimmed(std::string_view text)
{
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\0'; };
    while (!text.empty() && isSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back()))
        text.remove_suffix(1);
    return text;
}

std::string lower(std::string_view text)
{
    std::string result(text);
    for (char& c : result)
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return result;
}

std::optional<int> wholeNumber(std::string_view text)
{
    text = trimmed(text);
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() ? std::optional<int>(value) : std::nullopt;
}

/// Decimal point, whatever the language of the computer. from_chars() for doubles is
/// missing in some standard libraries.
std::optional<double> realNumber(std::string_view text)
{
    text = trimmed(text);
    if (text.size() > 60)
        return std::nullopt;
    double value = 0.0;
    double place = 0.0; ///< 0: before the point
    bool hasDigits = false;
    int significant = 0;
    for (const char c : text) {
        if (c == '.' && place == 0.0) {
            place = 1.0;
        } else if (c >= '0' && c <= '9') {
            hasDigits = true;
            significant += significant > 0 || c != '0' ? 1 : 0;
            // More digits than a double can hold are left out behind the point.
            if (significant > 17 && place > 0.0)
                continue;
            value = value * 10.0 + (c - '0');
            place *= 10.0;
        } else {
            return std::nullopt;
        }
    }
    return hasDigits ? std::optional<double>(place > 0.0 ? value / place : value) : std::nullopt;
}

std::vector<int> numbersOf(std::string_view text)
{
    std::vector<int> numbers;
    while (!text.empty() && numbers.size() < static_cast<std::size_t>(kMaxShafts)) {
        const std::size_t comma = text.find(',');
        if (const std::optional<int> number = wholeNumber(text.substr(0, comma)))
            numbers.push_back(*number);
        text = comma == std::string_view::npos ? std::string_view() : text.substr(comma + 1);
    }
    return numbers;
}

/// The sections of the file. Names are kept in lower case, since programs differ.
class Sections {
public:
    explicit Sections(std::string_view text)
    {
        std::map<std::string, std::string_view>* section = nullptr;
        bool isText = false;
        while (!text.empty()) {
            const std::size_t end = text.find_first_of("\r\n");
            std::string_view line = trimmed(text.substr(0, end));
            text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
            if (line.empty() || line.front() == ';')
                continue;
            if (line.front() == '[') {
                const std::string name = lower(trimmed(line.substr(1, line.find(']') - 1)));
                section = &m_sections[name];
                isText = name == "text" || name == "notes" || name == "wif";
                continue;
            }
            const std::size_t equals = line.find('=');
            if (!section || equals == std::string_view::npos)
                continue;
            std::string_view value = line.substr(equals + 1);
            if (!isText)
                value = value.substr(0, value.find(';')); // a remark
            section->insert_or_assign(lower(trimmed(line.substr(0, equals))), trimmed(value));
        }
    }

    [[nodiscard]] const std::map<std::string, std::string_view>* find(const std::string& section) const
    {
        const auto found = m_sections.find(section);
        return found == m_sections.end() ? nullptr : &found->second;
    }
    [[nodiscard]] std::string_view value(const std::string& section, const std::string& key) const
    {
        const auto* entries = find(section);
        if (!entries)
            return {};
        const auto found = entries->find(key);
        return found == entries->end() ? std::string_view() : found->second;
    }
    /// The numbered lines of a section as lists; line 1 comes first.
    [[nodiscard]] std::map<int, std::vector<int>> lists(const std::string& section) const
    {
        std::map<int, std::vector<int>> result;
        if (const auto* entries = find(section)) {
            for (const auto& [key, value] : *entries) {
                if (const std::optional<int> number = wholeNumber(key); number && *number > 0)
                    result[*number] = numbersOf(value);
            }
        }
        return result;
    }

private:
    std::map<std::string, std::map<std::string, std::string_view>> m_sections;
};

/// Threads for each centimetre from the spacing, if it is given with a known unit.
std::optional<double> densityOf(const Sections& file, const char* section)
{
    const std::optional<double> spacing = realNumber(file.value(section, "spacing"));
    const std::string unit = lower(file.value(section, "units"));
    const double centimetres = unit == "centimeters" ? 1.0 : unit == "inches" ? 2.54 : unit == "decipoints" ? 2.54 / 720.0 : 0.0;
    if (!spacing || *spacing <= 0.0 || centimetres == 0.0)
        return std::nullopt;
    const double density = 1.0 / (*spacing * centimetres);
    return density >= 0.01 && density <= TextileData::kMaxDensity ? std::optional<double>(density) : std::nullopt;
}

/// Colours are stated in a range of the file's own.
std::map<int, Rgba8> paletteOf(const Sections& file)
{
    const std::vector<int> range = numbersOf(file.value("color palette", "range"));
    const bool isRange = range.size() == 2 && range[1] > range[0];
    const int low = isRange ? range[0] : 0;
    const int high = isRange ? range[1] : 255;
    std::map<int, Rgba8> colors;
    for (const auto& [number, channels] : file.lists("color table")) {
        if (channels.size() != 3)
            continue;
        const auto channel = [&](int value) {
            return static_cast<std::uint8_t>(std::lround(255.0 * (std::clamp(value, low, high) - static_cast<double>(low)) / (static_cast<double>(high) - low)));
        };
        colors[number] = {channel(channels[0]), channel(channels[1]), channel(channels[2]), 255};
    }
    return colors;
}

std::vector<Rgba8> threadColorsOf(const Sections& file, const std::map<int, Rgba8>& palette, const char* section, const char* list, int threads,
                                  Rgba8 fallback)
{
    const auto known = [&](const std::vector<int>& numbers, Rgba8 otherwise) {
        const auto found = numbers.empty() ? palette.end() : palette.find(numbers.front());
        return found == palette.end() ? otherwise : found->second;
    };
    const Rgba8 usual = known(numbersOf(file.value(section, "color")), fallback);
    std::vector<Rgba8> colors(static_cast<std::size_t>(threads), usual);
    for (const auto& [number, value] : file.lists(list)) {
        if (number <= threads)
            colors[static_cast<std::size_t>(number) - 1] = known(value, usual);
    }
    return colors;
}

/// Set of shafts, as bits.
using Shafts = std::vector<std::uint64_t>;

/// The shortest distance after which all lines repeat. Something that does not come
/// at least twice is no repeat.
int periodOf(const std::vector<std::vector<std::uint64_t>>& lines)
{
    const int count = static_cast<int>(lines.size());
    // Longest border of every beginning (Knuth, Morris and Pratt).
    std::vector<int> border(lines.size() + 1, 0);
    border[0] = -1;
    int length = -1;
    for (int i = 0; i < count; ++i) {
        while (length >= 0 && lines[static_cast<std::size_t>(length)] != lines[static_cast<std::size_t>(i)])
            length = border[static_cast<std::size_t>(length)];
        border[static_cast<std::size_t>(i) + 1] = ++length;
    }
    const int period = count - border[static_cast<std::size_t>(count)];
    return 2 * period <= count ? period : count;
}

} // namespace

Result<WifDraft> readWif(std::string_view text, const OperationContext& context)
{
    if (text.size() > kMaxWifBytes)
        return Error{ErrorCode::LimitExceeded, "The WIF file is too large."};
    if (text.starts_with("\xEF\xBB\xBF"))
        text.remove_prefix(3);
    const Sections file(text);
    if (!file.find("wif"))
        return damaged("This is no Weaving Information File.");
    WifDraft draft;
    draft.title = std::string(file.value("text", "title").substr(0, 200));
    draft.program = std::string(file.value("wif", "source program").substr(0, 200));

    const std::map<int, std::vector<int>> threading = file.lists("threading");
    const std::map<int, std::vector<int>> tieUp = file.lists("tieup");
    const std::map<int, std::vector<int>> treadling = file.lists("treadling");
    const std::map<int, std::vector<int>> liftPlan = file.lists("liftplan");
    if (threading.empty())
        return damaged("The file has no threading, so the weave cannot be read.");
    const bool byTreadles = !treadling.empty() && !tieUp.empty();
    if (!byTreadles && liftPlan.empty())
        return damaged("The file has neither a lift plan nor a tie-up with treadling, so the weave cannot be read.");
    const std::map<int, std::vector<int>>& shots = byTreadles ? treadling : liftPlan;

    const int ends = std::max(wholeNumber(file.value("warp", "threads")).value_or(0), threading.rbegin()->first);
    const int picks = std::max(wholeNumber(file.value("weft", "threads")).value_or(0), shots.rbegin()->first);
    if (ends < 1 || picks < 1 || ends > LiftPlan::kMaxThreads || picks > LiftPlan::kMaxThreads)
        return Error{ErrorCode::LimitExceeded, "The draft has too many threads."};

    // Shafts and treadles are what is used, whatever the file says of the loom.
    int shafts = wholeNumber(file.value("weaving", "shafts")).value_or(0);
    const auto countShafts = [&](const std::map<int, std::vector<int>>& lists) {
        for (const auto& [number, list] : lists) {
            for (const int shaft : list)
                shafts = std::max(shafts, shaft);
        }
    };
    countShafts(threading);
    countShafts(byTreadles ? tieUp : liftPlan);
    if (shafts < 1 || shafts > kMaxShafts)
        return Error{ErrorCode::LimitExceeded, "The draft has too many shafts."};
    draft.shafts = shafts;
    draft.treadles = byTreadles ? tieUp.rbegin()->first : 0;
    const std::string rising = lower(file.value("weaving", "rising shed"));
    const bool isFalling = byTreadles && (rising == "false" || rising == "off" || rising == "no" || rising == "0");
    if (byTreadles && rising.empty())
        draft.notes.push_back({"The file does not say whether the treadles lift or lower the shafts. Lifting was assumed.", 0});

    const std::size_t words = static_cast<std::size_t>(shafts) / 64 + 1;
    const auto add = [&](Shafts& set, const std::vector<int>& list) {
        for (const int shaft : list) {
            if (shaft > 0)
                set[static_cast<std::size_t>(shaft - 1) / 64] |= std::uint64_t{1} << ((shaft - 1) % 64);
        }
    };
    // The shafts of each treadle are put together once.
    std::map<int, Shafts> tied;
    for (const auto& [treadle, list] : tieUp)
        add(tied.emplace(treadle, Shafts(words, 0)).first->second, list);
    std::vector<Shafts> lifted(static_cast<std::size_t>(picks), Shafts(words, 0));
    const std::size_t open = static_cast<std::size_t>(picks) - shots.size();
    for (const auto& [pick, list] : shots) {
        Shafts& set = lifted[static_cast<std::size_t>(pick) - 1];
        if (!byTreadles) {
            add(set, list);
            continue;
        }
        if (context.isCancelled())
            return cancelledError();
        std::vector<int> treadles = list;
        std::sort(treadles.begin(), treadles.end());
        treadles.erase(std::unique(treadles.begin(), treadles.end()), treadles.end());
        for (const int treadle : treadles) {
            if (const auto found = tied.find(treadle); found != tied.end()) {
                for (std::size_t word = 0; word < words; ++word)
                    set[word] |= found->second[word];
            }
        }
    }
    if (isFalling) {
        for (Shafts& set : lifted) {
            for (std::uint64_t& word : set)
                word = ~word;
        }
    }
    if (open > 0 && byTreadles)
        draft.notes.push_back({"%1 picks use no treadle.", open});

    struct End {
        std::size_t word = 0;
        std::uint64_t bit = 0; ///< 0: on no shaft
    };
    std::vector<End> threads(static_cast<std::size_t>(ends));
    std::size_t doubled = 0;
    std::size_t threaded = 0;
    for (const auto& [end, list] : threading) {
        const auto shaft = std::find_if(list.begin(), list.end(), [](int s) { return s > 0; });
        if (shaft == list.end())
            continue;
        ++threaded;
        doubled += list.size() > 1 ? 1 : 0;
        threads[static_cast<std::size_t>(end) - 1] = {static_cast<std::size_t>(*shaft - 1) / 64, std::uint64_t{1} << ((*shaft - 1) % 64)};
    }
    if (threaded < threads.size())
        draft.notes.push_back({"%1 ends are on no shaft and are never lifted.", threads.size() - threaded});
    if (doubled > 0)
        draft.notes.push_back({"%1 ends are on several shafts; only the first one was used.", doubled});

    Result<LiftPlan> plan = LiftPlan::build(ends, picks, [&](int row, std::vector<LiftPlan::Block>& blocks) {
        for (int line = 0; line < kSide && row * kSide + line < picks; ++line) {
            const Shafts& set = lifted[static_cast<std::size_t>(row * kSide + line)];
            for (std::size_t column = 0; column < blocks.size(); ++column) {
                std::uint64_t marks = 0;
                for (std::size_t i = 0; i < static_cast<std::size_t>(kSide) && column * kSide + i < threads.size(); ++i) {
                    const End& end = threads[column * kSide + i];
                    marks |= std::uint64_t{(set[end.word] & end.bit) != 0} << i;
                }
                blocks[column][static_cast<std::size_t>(line)] = marks;
            }
        }
    }, context);
    if (!plan)
        return plan.error();
    draft.plan = std::move(plan).value();

    const std::map<int, Rgba8> palette = paletteOf(file);
    if (palette.empty())
        draft.notes.push_back({"The file has no colours. Black warp and white weft were assumed.", 0});
    draft.warp = threadColorsOf(file, palette, "warp", "warp colors", ends, kBlack);
    draft.weft = threadColorsOf(file, palette, "weft", "weft colors", picks, kWhite);
    draft.endsPerCm = densityOf(file, "warp");
    draft.picksPerCm = densityOf(file, "weft");
    for (const auto& [section, density] : {std::pair{"warp", draft.endsPerCm}, std::pair{"weft", draft.picksPerCm}}) {
        if (!density && !file.value(section, "spacing").empty())
            draft.notes.push_back({std::string(section) == "warp" ? "The spacing of the warp could not be used. Enter the density."
                                                                  : "The spacing of the weft could not be used. Enter the density.", 0});
    }
    return draft;
}

std::optional<Weave> repeatOf(const LiftPlan& plan)
{
    if (plan.isEmpty())
        return std::nullopt;
    std::vector<std::vector<std::uint64_t>> rows(static_cast<std::size_t>(plan.picks()));
    std::vector<std::vector<std::uint64_t>> columns(static_cast<std::size_t>(plan.ends()),
                                                    std::vector<std::uint64_t>(static_cast<std::size_t>(plan.picks()) / 64 + 1, 0));
    for (int pick = 0; pick < plan.picks(); ++pick) {
        for (int column = 0; column < plan.blockColumns(); ++column) {
            std::uint64_t marks = plan.word(column, pick);
            rows[static_cast<std::size_t>(pick)].push_back(marks);
            for (; marks != 0; marks &= marks - 1) {
                const auto end = static_cast<std::size_t>(column) * kSide + static_cast<std::size_t>(std::countr_zero(marks));
                if (end < columns.size())
                    columns[end][static_cast<std::size_t>(pick) / 64] |= std::uint64_t{1} << (pick % 64);
            }
        }
    }
    const int ends = periodOf(columns);
    const int picks = periodOf(rows);
    if (ends > TextileData::kMaxWeaveThreads || picks > TextileData::kMaxWeaveThreads)
        return std::nullopt;
    return makeWeave(ends, picks, [&](int end, int pick) { return plan.isWarpUp(end, pick); });
}

Result<WifDesign> designOf(const WifDraft& draft, const OperationContext& context)
{
    const Size size{draft.plan.ends(), draft.plan.picks()};
    if (size.isEmpty() || size.width > kMaxCanvasDimension || size.height > kMaxCanvasDimension)
        return Error{ErrorCode::LimitExceeded, "The draft has too many threads."};
    // The commonest colours of the threads, as long as they can be told apart.
    const auto common = [](const std::vector<Rgba8>& colors) {
        std::map<std::uint32_t, std::size_t> counts;
        Rgba8 best = colors.front();
        std::size_t most = 0;
        for (const Rgba8 c : colors) {
            if (const std::size_t count = ++counts[std::uint32_t{c.r} << 16 | std::uint32_t{c.g} << 8 | c.b]; count > most) {
                most = count;
                best = c;
            }
        }
        return best;
    };
    Rgba8 warp = common(draft.warp);
    const Rgba8 weft = common(draft.weft);
    if (warp == weft)
        warp = weft == kBlack ? kWhite : kBlack;

    WifDesign design{DocumentState::create(size, weft), {}};
    std::vector<Rgba8> row(static_cast<std::size_t>(size.width));
    for (int pick = 0; pick < size.height; ++pick) {
        if (pick % 256 == 0 && context.isCancelled())
            return cancelledError();
        for (int end = 0; end < size.width; ++end)
            row[static_cast<std::size_t>(end)] = draft.plan.isWarpUp(end, pick) ? warp : weft;
        design.state.layers[0].pixels.writeRect(Rect{0, pick, size.width, 1}, row.data(), size.width);
    }
    TextileData& data = design.data;
    data.weaves.push_back({"wif-warp", "Warp up", Weave::fromText("1").value()});
    data.weaves.push_back({"wif-weft", "Weft up", Weave::fromText("0").value()});
    data.groundWeave = "wif-weft";
    data.assign(warp, "wif-warp");
    data.assign(weft, "wif-weft");
    data.warp = threadGroups(draft.warp);
    data.weft = threadGroups(draft.weft);
    if (data.warp.size() > TextileData::kMaxThreadGroups || data.weft.size() > TextileData::kMaxThreadGroups)
        return Error{ErrorCode::LimitExceeded, "The draft has too many colour changes."};
    if (draft.endsPerCm) {
        data.endsPerCm = *draft.endsPerCm;
        design.state.properties.pixelsPerInchX = *draft.endsPerCm * 2.54;
    }
    if (draft.picksPerCm) {
        data.picksPerCm = *draft.picksPerCm;
        design.state.properties.pixelsPerInchY = *draft.picksPerCm * 2.54;
    }
    if (const Status valid = checkTextileData(data); !valid)
        return valid.error();
    return design;
}

} // namespace loom
