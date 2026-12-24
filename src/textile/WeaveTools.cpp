#include "textile/WeaveTools.h"

#include "textile/TextileData.h"

#include "pattern_fill/PatternOperations.h"

#include <vector>
#include <numeric>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace loom {
namespace {

std::string ratio(int up, int down) { return std::to_string(up) + "/" + std::to_string(down); }

/// 0, 1, ... half, ... 1: the threading of a pointed draft.
int pointed(int thread, int repeat)
{
    const int at = thread % repeat;
    return std::min(at, repeat - at);
}

std::vector<WeavePreset> createPresets()
{
    const std::string plain = "Plain weaves and ribs";
    const std::string twills = "Twills";
    const std::string satins = "Satins and sateens";
    const std::string baskets = "Baskets and hopsacks";
    const std::string fancy = "Fancy weaves";

    std::vector<WeavePreset> list;
    for (const NamedWeave& item : weaveLibrary()) {
        const std::string& group = item.id.starts_with("twill") ? twills
            : item.id.starts_with("sat")                        ? satins
            : item.id.starts_with("basket")                     ? baskets
                                                                : plain;
        list.push_back({item.id, item.label, group, item.weave});
    }
    for (const int threads : {2, 3}) {
        const std::string number = std::to_string(threads);
        list.push_back({"warpRib" + number, "Warp rib " + ratio(threads, threads), plain,
                        makeWeave(2, 2 * threads, [=](int end, int pick) { return (end == 0) == (pick < threads); })});
        list.push_back({"weftRib" + number, "Weft rib " + ratio(threads, threads), plain,
                        makeWeave(2 * threads, 2, [=](int end, int pick) { return (end < threads) == (pick == 0); })});
    }
    for (const auto& [up, down] : {std::pair{1, 2}, std::pair{1, 3}, std::pair{3, 3}, std::pair{4, 4}}) {
        const std::string id = "twill" + std::to_string(up) + std::to_string(down);
        list.push_back({id + "s", "Twill " + ratio(up, down) + " S", twills, Weave::twill(up, down, TwillLine::S)});
        list.push_back({id + "z", "Twill " + ratio(up, down) + " Z", twills, Weave::twill(up, down, TwillLine::Z)});
    }
    for (const auto& [threads, step] : {std::pair{7, 3}, std::pair{10, 3}, std::pair{12, 5}, std::pair{16, 5}}) {
        const std::string number = std::to_string(threads);
        list.push_back({"satin" + number, "Satin, " + number + " ends", satins, Weave::satin(threads, step, true).value()});
        list.push_back({"sateen" + number, "Sateen (weft), " + number + " ends", satins,
                        Weave::satin(threads, step, false).value()});
    }
    list.push_back({"basket44", "Basket 4 x 4", baskets, Weave::basket(4)});
    list.push_back({"hopsack21", "Hopsack 2/1, uneven", baskets,
                    makeWeave(3, 3, [](int end, int pick) { return (end < 2) == (pick < 2); })});
    list.push_back({"hopsack42", "Hopsack 4 x 2", baskets,
                    makeWeave(8, 4, [](int end, int pick) { return (end < 4) == (pick < 2); })});

    const Weave twill = Weave::twill(2, 2, TwillLine::Z);
    // The second half shows the opposite of the mirrored first half, so that
    // every float ends where the direction changes.
    list.push_back({"herringbone", "Herringbone 2/2", fancy, makeWeave(16, 4, [&](int end, int pick) {
                        return end < 8 ? twill.isWarpUp(end, pick) : !twill.isWarpUp(15 - end, pick);
                    })});
    list.push_back({"pointedTwill", "Pointed twill 2/2", fancy,
                    makeWeave(8, 4, [&](int end, int pick) { return twill.isWarpUp(pointed(end, 8), pick); })});
    list.push_back({"diamondTwill", "Diamond twill 2/2", fancy, makeWeave(8, 8, [&](int end, int pick) {
                        return twill.isWarpUp(pointed(end, 8), pointed(pick, 8));
                    })});
    constexpr int kBroken[] = {0, 1, 3, 2};
    list.push_back({"brokenTwill31", "Broken twill 3/1", fancy,
                    makeWeave(4, 4, [&](int end, int pick) { return end != kBroken[pick]; })});
    list.push_back({"brokenTwill13", "Broken twill 1/3", fancy,
                    makeWeave(4, 4, [&](int end, int pick) { return end == kBroken[pick]; })});
    // A lozenge of warp floats inside a lattice of single binding points; the
    // ground between them is weft floats. That difference makes the cells.
    list.push_back({"honeycomb8", "Honeycomb 8 x 8", fancy, makeWeave(8, 8, [](int end, int pick) {
                        const int distance = pointed(end, 8) + pointed(pick, 8);
                        return distance <= 2 || distance == 4;
                    })});

    std::vector<WeavePreset> sorted;
    for (const std::string& group : {plain, twills, satins, baskets, fancy}) {
        for (const WeavePreset& item : list) {
            if (item.group == group)
                sorted.push_back(item);
        }
    }
    return sorted;
}

} // namespace

const std::vector<WeavePreset>& weavePresets()
{
    static const std::vector<WeavePreset> presets = createPresets();
    return presets;
}

const WeavePreset* findWeavePreset(const std::string& id)
{
    const auto& presets = weavePresets();
    const auto found = std::find_if(presets.begin(), presets.end(), [&](const WeavePreset& item) { return item.id == id; });
    return found == presets.end() ? nullptr : &*found;
}

Weave makeWeave(int ends, int picks, const std::function<bool(int end, int pick)>& isWarpUp)
{
    std::vector<std::uint8_t> marks;
    marks.reserve(static_cast<std::size_t>(ends) * static_cast<std::size_t>(picks));
    for (int pick = 0; pick < picks; ++pick) {
        for (int end = 0; end < ends; ++end)
            marks.push_back(isWarpUp(end, pick) ? std::uint8_t{1} : std::uint8_t{0});
    }
    return Weave::create(ends, picks, std::move(marks)).value();
}

Weave withMark(const Weave& weave, int end, int pick, bool warpUp)
{
    return makeWeave(weave.ends(), weave.picks(),
                     [&](int e, int p) { return e == end && p == pick ? warpUp : weave.isWarpUp(e, p); });
}

Weave shifted(const Weave& weave, int ends, int picks)
{
    return makeWeave(weave.ends(), weave.picks(), [&](int e, int p) { return weave.isWarpUp(e - ends, p - picks); });
}

Weave mirroredEnds(const Weave& weave)
{
    return makeWeave(weave.ends(), weave.picks(),
                     [&](int e, int p) { return weave.isWarpUp(weave.ends() - 1 - e, p); });
}

Weave mirroredPicks(const Weave& weave)
{
    return makeWeave(weave.ends(), weave.picks(),
                     [&](int e, int p) { return weave.isWarpUp(e, weave.picks() - 1 - p); });
}

Weave rotated(const Weave& weave)
{
    return makeWeave(weave.picks(), weave.ends(),
                     [&](int e, int p) { return weave.isWarpUp(p, weave.picks() - 1 - e); });
}

Weave resized(const Weave& weave, int ends, int picks)
{
    return makeWeave(ends, picks,
                     [&](int e, int p) { return e < weave.ends() && p < weave.picks() && weave.isWarpUp(e, p); });
}

Result<std::vector<int>> parseFirstPick(std::string_view text)
{
    std::vector<int> numbers;
    int total = 0;
    for (std::size_t at = 0; at < text.size();) {
        const char c = text[at];
        if (c == ' ' || c == '/' || c == ',' || c == '-') {
            ++at;
            continue;
        }
        int number = 0;
        const std::size_t begin = at;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9' && number <= TextileData::kMaxWeaveThreads)
            number = number * 10 + (text[at++] - '0');
        if (at == begin)
            return Error{ErrorCode::InvalidArgument, "Write numbers of ends above and below in turn, such as 3/1 1/3."};
        total += number;
        if (number < 1 || total > TextileData::kMaxWeaveThreads)
            return Error{ErrorCode::InvalidArgument, "Every number must be at least 1, and all together at most 256."};
        numbers.push_back(number);
    }
    if (numbers.empty() || numbers.size() % 2 != 0)
        return Error{ErrorCode::InvalidArgument, "Write numbers of ends above and below in turn, such as 3/1 1/3."};
    return numbers;
}

Result<Weave> weaveFrom(const WeaveFormula& formula)
{
    std::vector<bool> line;
    bool up = true;
    for (const int number : formula.firstPick) {
        if (number < 1 || number > TextileData::kMaxWeaveThreads)
            return Error{ErrorCode::InvalidArgument, "Every number must be at least 1, and all together at most 256."};
        line.insert(line.end(), static_cast<std::size_t>(number), up);
        up = !up;
    }
    const int ends = static_cast<int>(line.size());
    if (ends < 2 || !up || ends > TextileData::kMaxWeaveThreads)
        return Error{ErrorCode::InvalidArgument, "Write numbers of ends above and below in turn, such as 3/1 1/3."};
    const int step = ((formula.step % ends) + ends) % ends;
    // Also a step that is a whole repeat within the first pick.
    const auto moved = [&](int end) { return line[static_cast<std::size_t>((end - step + ends) % ends)]; };
    bool isAlike = true;
    for (int end = 0; end < ends && isAlike; ++end)
        isAlike = moved(end) == line[static_cast<std::size_t>(end)];
    if (isAlike)
        return Error{ErrorCode::InvalidArgument, "With this step all picks are alike, so the weft binds nothing."};
    const int picks = ends / std::gcd(ends, step);
    // Back again without doubling the first and the last thread.
    const auto there = [](int count, bool pointed) { return pointed && count > 1 ? 2 * count - 2 : count; };
    const auto fold = [](int at, int count) { return at < count ? at : 2 * count - 2 - at; };
    const int allEnds = there(ends, formula.pointedEnds);
    const int allPicks = there(picks, formula.pointedPicks);
    if (allEnds > TextileData::kMaxWeaveThreads || allPicks > TextileData::kMaxWeaveThreads)
        return Error{ErrorCode::LimitExceeded, "The weave would have more than 256 threads in a repeat."};
    return makeWeave(allEnds, allPicks, [&](int end, int pick) {
        const std::int64_t at = fold(end, ends) - std::int64_t{step} * fold(pick, picks);
        return line[static_cast<std::size_t>(((at % ends) + ends) % ends)];
    });
}

} // namespace loom
