#include "textile/PlanCheck.h"

#include "core/Parallel.h"
#include "core/Units.h"
#include "textile/HarnessLift.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <mutex>
#include <numeric>
#include <tuple>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;

/// Longest first, then by position, so that the list is always the same.
bool worse(const Float& a, const Float& b)
{
    return std::tuple(-a.length, a.pick, a.end, a.face) < std::tuple(-b.length, b.pick, b.end, b.face);
}

void keepWorst(std::vector<Float>& list, std::size_t count)
{
    if (list.size() <= count)
        return;
    std::nth_element(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(count), list.end(), worse);
    list.resize(count);
}

/// What one job finds along its ends or picks.
struct ThreadScan {
    bool warp = false;
    int faceLimit = 0;
    int backLimit = 0;
    bool keepAll = false; ///< list every float, not only the worst
    bool onlySet = false; ///< take no notice of cleared marks and of loose threads
    int longestFace = 0;
    int longestBack = 0;
    int loose = 0;
    std::uint64_t count = 0;
    const std::function<bool(const FloatRuns::Run&)>* wanted = nullptr; ///< for ends only
    std::vector<Float> list;

    void report(int thread, int start, int length, bool warpUp, bool isLoose)
    {
        const bool face = warpUp == warp;
        if (onlySet && (!warpUp || isLoose))
            return;
        if (isLoose) {
            ++loose;
        } else {
            int& longest = face ? longestFace : longestBack;
            longest = std::max(longest, length);
            const int limit = face ? faceLimit : backLimit;
            if (limit == 0 || length <= limit)
                return;
        }
        ++count;
        if (wanted && !(*wanted)({thread, start, length}))
            return;
        list.push_back({warp, face, warp ? thread : start, warp ? start : thread, length});
        if (!keepAll && list.size() >= 4 * PlanFloats::kMaxListed)
            keepWorst(list, PlanFloats::kMaxListed);
    }

    /// `line` holds `length` bits along the thread.
    void scan(int thread, const std::uint64_t* line, int length)
    {
        const auto bit = [&](int at) { return (line[at / kSide] >> (at % kSide) & 1U) != 0; };
        std::uint64_t previous = bit(length - 1) ? 1 : 0; // the repeat goes on
        int first = -1;
        int start = -1;
        const int words = (length + kSide - 1) / kSide;
        for (int w = 0; w < words; ++w) {
            const std::uint64_t word = line[w];
            std::uint64_t changes = word ^ (word << 1 | previous);
            previous = word >> (kSide - 1);
            if (w == words - 1 && length % kSide != 0)
                changes &= (std::uint64_t{1} << (length % kSide)) - 1;
            while (changes != 0) {
                const int at = w * kSide + std::countr_zero(changes);
                changes &= changes - 1;
                if (first < 0)
                    first = at;
                else
                    report(thread, start, at - start, bit(start), false);
                start = at;
            }
        }
        if (first < 0)
            report(thread, 0, length, bit(0), true);
        else
            report(thread, start, first + length - start, bit(start), false);
    }
};

std::string number(std::int64_t value) { return std::to_string(value); }

int leastCommonMultiple(int a, int b)
{
    if (a == 0)
        return 0;
    const std::int64_t value = std::lcm(std::int64_t{a}, std::int64_t{b});
    return value > LiftPlan::kMaxThreads ? 0 : static_cast<int>(value);
}

AxisFit fitAxis(int pixels, int factor, int period)
{
    AxisFit fit;
    fit.threads = pixels * factor;
    fit.period = period;
    if (period == 0)
        return fit;
    fit.fits = fit.threads % period == 0;
    const int step = period / std::gcd(period, factor); // in pixels
    fit.smaller = pixels / step * step;
    const std::int64_t larger = std::int64_t{(pixels + step - 1) / step} * step;
    if (larger * factor <= LiftPlan::kMaxThreads)
        fit.larger = static_cast<int>(larger);
    return fit;
}

/// Weaves that occur in the plan, by id.
std::vector<std::string> usedWeaves(const TextileData& data, const WeaveUse& use)
{
    std::vector<std::string> ids;
    const auto add = [&](const std::string& id) {
        if (std::find(ids.begin(), ids.end(), id) == ids.end())
            ids.push_back(id);
    };
    if (use.transparent + use.unassigned > 0)
        add(data.groundWeave);
    for (std::size_t i = 0; i < data.assignments.size() && i < use.assigned.size(); ++i) {
        if (use.assigned[i] > 0)
            add(data.assignments[i].weave);
    }
    return ids;
}

/// The part of the plan that one design pixel became.
Rect threadsOf(Point pixel, const TextileData& data)
{
    return {pixel.x * data.threadsPerPixelX(), pixel.y * data.threadsPerPixelY(), data.threadsPerPixelX(),
            data.threadsPerPixelY()};
}

} // namespace

std::string describe(const Finding& finding)
{
    std::string text;
    for (std::size_t i = 0; i < finding.text.size(); ++i) {
        const char c = finding.text[i];
        const char next = i + 1 < finding.text.size() ? finding.text[i + 1] : '\0';
        if (c == '%' && next >= '1' && next <= '9' && static_cast<std::size_t>(next - '1') < finding.values.size()) {
            text += finding.values[static_cast<std::size_t>(next - '1')];
            ++i;
        } else {
            text += c;
        }
    }
    return text;
}

std::string shortNumber(double value)
{
    const auto hundredths = static_cast<std::int64_t>(std::llround(std::abs(value) * 100.0));
    std::string text = (value < 0 && hundredths > 0 ? "-" : "") + std::to_string(hundredths / 100);
    if (const std::int64_t rest = hundredths % 100; rest != 0) {
        text += '.';
        text += static_cast<char>('0' + rest / 10);
        if (rest % 10 != 0)
            text += static_cast<char>('0' + rest % 10);
    }
    return text;
}

FloatLimits floatLimits(const MachineProfile& machine)
{
    const auto back = [](int own, int face) { return own > 0 ? own : face; };
    return {machine.maxWarpFloat, back(machine.maxWarpFloatBack, machine.maxWarpFloat), machine.maxWeftFloat,
            back(machine.maxWeftFloatBack, machine.maxWeftFloat)};
}

Result<FloatRuns> longRuns(const LiftPlan& plan, int limit, const OperationContext& context, bool all,
                           const std::function<bool(const FloatRuns::Run&)>& wanted)
{
    FloatRuns result;
    std::vector<Float> found;
    std::mutex mutex;
    const int blocks = plan.blockRows();
    parallelFor(static_cast<std::size_t>(plan.blockColumns()), [&](std::size_t job) {
        if (context.isCancelled())
            return;
        ThreadScan scan;
        scan.warp = true;
        scan.onlySet = true;
        scan.keepAll = all;
        scan.wanted = wanted ? &wanted : nullptr;
        scan.faceLimit = limit;
        const int column = static_cast<int>(job);
        std::vector<std::uint64_t> lines(static_cast<std::size_t>(blocks) * kSide);
        for (int i = 0; i < blocks; ++i) {
            const LiftPlan::Block block = transposed(plan.block(column, i));
            for (std::size_t line = 0; line < block.size(); ++line)
                lines[line * static_cast<std::size_t>(blocks) + static_cast<std::size_t>(i)] = block[line];
        }
        for (int i = 0; i < std::min(kSide, plan.ends() - column * kSide); ++i)
            scan.scan(column * kSide + i, lines.data() + static_cast<std::ptrdiff_t>(i) * blocks, plan.picks());
        const std::lock_guard lock(mutex);
        result.longest = std::max(result.longest, scan.longestFace);
        result.count += scan.count;
        found.insert(found.end(), scan.list.begin(), scan.list.end());
        if (!all)
            keepWorst(found, PlanFloats::kMaxListed);
    });
    if (context.isCancelled())
        return cancelledError();
    std::sort(found.begin(), found.end(), worse);
    for (const Float& item : found)
        result.worst.push_back({item.end, item.pick, item.length});
    return result;
}

Result<PlanFloats> analyseFloats(const LiftPlan& plan, const FloatLimits& limits, const OperationContext& context)
{
    PlanFloats result;
    if (plan.isEmpty())
        return result;
    const int columns = plan.blockColumns();
    const int rows = plan.blockRows();
    std::mutex mutex;
    std::uint64_t marks = 0;
    const std::size_t jobs = static_cast<std::size_t>(columns + rows); // 64 ends or 64 picks each
    parallelFor(jobs, [&](std::size_t job) {
        if (context.isCancelled())
            return;
        ThreadScan scan;
        std::uint64_t up = 0;
        scan.warp = job < static_cast<std::size_t>(columns);
        const int across = scan.warp ? static_cast<int>(job) : static_cast<int>(job) - columns;
        const int blocks = scan.warp ? rows : columns;
        const int length = scan.warp ? plan.picks() : plan.ends();
        const int threads = std::min(kSide, (scan.warp ? plan.ends() : plan.picks()) - across * kSide);
        scan.faceLimit = scan.warp ? limits.warpFace : limits.weftFace;
        scan.backLimit = scan.warp ? limits.warpBack : limits.weftBack;
        std::vector<std::uint64_t> lines(static_cast<std::size_t>(blocks) * kSide);
        for (int i = 0; i < blocks; ++i) {
            const LiftPlan::Block block = scan.warp ? transposed(plan.block(across, i)) : plan.block(i, across);
            for (std::size_t line = 0; line < block.size(); ++line) {
                lines[line * static_cast<std::size_t>(blocks) + static_cast<std::size_t>(i)] = block[line];
                if (scan.warp)
                    up += static_cast<std::uint64_t>(std::popcount(block[line]));
            }
        }
        for (int i = 0; i < threads; ++i)
            scan.scan(across * kSide + i, lines.data() + static_cast<std::ptrdiff_t>(i) * blocks, length);

        const std::lock_guard lock(mutex);
        marks += up;
        FloatAnalysis& total = result.summary;
        std::vector<Float>& list = scan.warp ? result.warp : result.weft;
        int& face = scan.warp ? total.warpFace : total.weftFace;
        int& back = scan.warp ? total.warpBack : total.weftBack;
        face = std::max(face, scan.longestFace);
        back = std::max(back, scan.longestBack);
        (scan.warp ? total.looseEnds : total.loosePicks) += scan.loose;
        (scan.warp ? result.warpCount : result.weftCount) += scan.count;
        list.insert(list.end(), scan.list.begin(), scan.list.end());
        keepWorst(list, PlanFloats::kMaxListed);
    });
    if (context.isCancelled())
        return cancelledError();
    std::sort(result.warp.begin(), result.warp.end(), worse);
    std::sort(result.weft.begin(), result.weft.end(), worse);
    result.summary.warpShare = static_cast<double>(marks) / (static_cast<double>(plan.ends()) * plan.picks());
    return result;
}

RepeatFit fitRepeat(Size design, const TextileData& data, const WeaveUse& use)
{
    int ends = 1;
    int picks = 1;
    for (const std::string& id : usedWeaves(data, use)) {
        if (const std::optional<Weave> weave = data.draftOf(id)) {
            ends = leastCommonMultiple(ends, weave->ends());
            picks = leastCommonMultiple(picks, weave->picks());
        }
    }
    return {fitAxis(design.width, data.threadsPerPixelX(), ends), fitAxis(design.height, data.threadsPerPixelY(), picks)};
}

std::vector<Finding> checkPlan(const DocumentState& state, const TextileData& data, const WovenPlan& woven,
                               const PlanFloats& floats, const std::vector<MissingYarn>& missing)
{
    std::vector<Finding> list;
    const auto add = [&](Severity severity, std::string text, std::vector<std::string> values = {},
                         std::optional<Rect> place = std::nullopt) {
        list.push_back({severity, std::move(text), std::move(values), place});
    };
    const MachineProfile& machine = data.machine;
    const LiftPlan& plan = woven.plan;

    for (const std::string& id : usedWeaves(data, woven.use)) {
        if (!data.hasWeave(id))
            add(Severity::Error, "The weave \"%1\" is missing. The ground weave is used in its place.", {id});
        else if (!data.draftOf(id))
            add(Severity::Error,
                "The compound weave \"%1\" cannot be built: a base weave is missing, or together they repeat too late. The "
                "ground weave is used in its place.",
                {data.weaveName(id)});
        else if (data.isLayered() && !data.findCompound(id))
            add(Severity::Warning,
                "\"%1\" is not a compound weave. It is woven over the threads of all systems, one after another.",
                {data.weaveName(id)});
    }
    if (woven.use.firstUnassigned) {
        const double share = 100.0 * static_cast<double>(woven.use.unassigned) / static_cast<double>(state.size.area());
        add(Severity::Warning, "Pixels whose colour has no weave: %1 (%2 %). They get the ground weave.",
            {number(static_cast<std::int64_t>(woven.use.unassigned)), share < 0.01 ? "< 0.01" : shortNumber(share)},
            threadsOf(*woven.use.firstUnassigned, data));
    }

    // Hooks and width.
    const double widthCm = plan.ends() / data.endsPerCm;
    if (data.harness) {
        const std::vector<Finding> found = checkHarness(*data.harness, data, plan.ends());
        list.insert(list.end(), found.begin(), found.end());
    } else {
        const int hooks = data.hooks > 0 ? data.hooks : plan.ends();
        if (hooks < plan.ends())
            add(Severity::Error, "One repeat has %1 ends, but the harness uses only %2 hooks for it.",
                {number(plan.ends()), number(hooks)});
        else if (hooks > plan.ends())
            add(Severity::Info, "%2 hooks are set for one repeat of %1 ends; %3 of them stay idle.",
                {number(plan.ends()), number(hooks), number(hooks - plan.ends())});
        if (machine.hooks > 0 && std::max(hooks, plan.ends()) > machine.hooks)
            add(Severity::Error, "One repeat needs %1 hooks, but the machine has %2.",
                {number(std::max(hooks, plan.ends())), number(machine.hooks)});
        if (machine.repeatsAcross > 0 && data.repeatsAcross > machine.repeatsAcross)
            add(Severity::Error, "The cloth has %1 repeats across, but the harness makes only %2.",
                {number(data.repeatsAcross), number(machine.repeatsAcross)});
        if (machine.workingWidthCm > 0.0 && widthCm * data.repeatsAcross > machine.workingWidthCm)
            add(Severity::Error, "The cloth is %1 cm wide, but the machine weaves only %2 cm.",
                {shortNumber(widthCm * data.repeatsAcross), shortNumber(machine.workingWidthCm)});
    }

    // Density.
    const auto density = [&](double value, double minimum, double maximum, const char* low, const char* high) {
        if (minimum > 0.0 && value < minimum)
            add(Severity::Error, low, {shortNumber(value), shortNumber(minimum)});
        if (maximum > 0.0 && value > maximum)
            add(Severity::Error, high, {shortNumber(value), shortNumber(maximum)});
    };
    density(data.endsPerCm, machine.minEndsPerCm, machine.maxEndsPerCm,
            "The warp density of %1 ends per cm is below the lowest one of the machine, %2.",
            "The warp density of %1 ends per cm is above the highest one of the machine, %2.");
    density(data.picksPerCm, machine.minPicksPerCm, machine.maxPicksPerCm,
            "The weft density of %1 picks per cm is below the lowest one of the machine, %2.",
            "The weft density of %1 picks per cm is above the highest one of the machine, %2.");
    const double heightCm = plan.picks() / data.picksPerCm;
    const double designWidth = pixelsToLength(state.size.width, state.properties.pixelsPerInchX, LengthUnit::Centimeter);
    const double designHeight = pixelsToLength(state.size.height, state.properties.pixelsPerInchY, LengthUnit::Centimeter);
    if (std::abs(widthCm - designWidth) > 0.01 * designWidth || std::abs(heightCm - designHeight) > 0.01 * designHeight)
        add(Severity::Warning, "One repeat becomes %1 x %2 cm of cloth, but the design is set to %3 x %4 cm.",
            {shortNumber(widthCm), shortNumber(heightCm), shortNumber(designWidth), shortNumber(designHeight)});

    // Colours.
    // Every colour beyond the limit is shown where it comes in first.
    const auto tooManyColors = [&](const std::vector<Rgba8>& threads, int limit, bool warp) {
        std::vector<Rgba8> seen;
        std::vector<int> places;
        for (std::size_t i = 0; i < threads.size(); ++i) {
            if (i > 0 && threads[i] == threads[i - 1])
                continue;
            if (std::find(seen.begin(), seen.end(), threads[i]) == seen.end()) {
                seen.push_back(threads[i]);
                places.push_back(static_cast<int>(i));
            }
        }
        const int colors = static_cast<int>(seen.size());
        if (limit <= 0 || colors <= limit)
            return;
        const auto placeOf = [&](int thread) { return warp ? Rect{thread, 0, 1, plan.picks()} : Rect{0, thread, plan.ends(), 1}; };
        add(Severity::Error, warp ? "The warp has %1 colours, but the machine takes only %2."
                                  : "The weft has %1 colours, but the machine takes only %2.",
            {number(colors), number(limit)}, placeOf(places[static_cast<std::size_t>(limit)]));
        constexpr int kMaxListedColors = 20;
        for (int i = limit; i < std::min(colors, limit + kMaxListedColors); ++i) {
            const auto at = static_cast<std::size_t>(i);
            add(Severity::Error, warp ? "Colour %1 of the warp, %2, comes in at end %3 for the first time."
                                      : "Colour %1 of the weft, %2, comes in at pick %3 for the first time.",
                {number(i + 1), toHex(seen[at]), number(places[at] + 1)}, placeOf(places[at]));
        }
    };
    tooManyColors(warpThreadColors(data, plan.ends()), machine.maxWarpColors, true);
    tooManyColors(weftThreadColors(data, plan.picks()), machine.maxWeftColors, false);
    for (const MissingYarn& item : missing) {
        const Point pixel = item.warp ? Point{item.line, item.first} : Point{item.first, item.line};
        Rect place = threadsOf(pixel, data);
        (item.warp ? place.width : place.height) *= item.lines;
        add(Severity::Warning,
            item.warp ? "The design needs the yarn %1 in columns %2 to %3, but no end of warp system %4 has it there."
                      : "The design needs the yarn %1 in rows %2 to %3, but no pick of weft system %4 has it there.",
            {toHex(item.yarn), number(item.line + 1), number(item.line + item.lines), number(item.system + 1)}, place);
    }
    const auto addSequence = [&](const ThreadSystem& system, const SystemOrder& order, int index, int threads, const char* text,
                                 const char* named, const Rect& edge) {
        const int length = sequenceLength(system.colors);
        const int own = threads / static_cast<int>(order.size()) * threadsOfSystem(order, index);
        if (distinctColors(system.colors) < 2 || own % length == 0)
            return;
        if (order.size() == 1)
            add(Severity::Warning, text, {number(length), number(own)}, edge);
        else
            add(Severity::Warning, named, {number(length), number(own), number(index + 1)}, edge);
    };
    for (int i = 0; i < data.warpSystems(); ++i)
        addSequence(data.warpSystem(i), data.warpOrder, i, plan.ends(),
                    "The warp colours repeat after %1 ends, which does not divide the %2 ends of the design.",
                    "The colours of warp system %3 repeat after %1 ends, which does not divide its %2 ends in the design.",
                    Rect{plan.ends() - 1, 0, 1, plan.picks()});
    for (int i = 0; i < data.weftSystems(); ++i)
        addSequence(data.weftSystem(i), data.weftOrder, i, plan.picks(),
                    "The weft colours repeat after %1 picks, which does not divide the %2 picks of the design.",
                    "The colours of weft system %3 repeat after %1 picks, which does not divide its %2 picks in the design.",
                    Rect{0, plan.picks() - 1, plan.ends(), 1});

    // Weave repeats. A weave that begins anew in every area needs no fitting size.
    if (data.origin == WeaveOrigin::Cloth) {
        const RepeatFit fit = fitRepeat(state.size, data, woven.use);
        const auto misfit = [&](const AxisFit& axis, const char* text, const char* endless, const Rect& edge) {
            if (axis.fits)
                return;
            if (axis.period == 0)
                add(Severity::Warning, endless, {}, edge);
            else
                add(Severity::Warning, text, {number(axis.threads), number(axis.period)}, edge);
        };
        misfit(fit.ends, "The weaves repeat after %2 ends, which does not divide the %1 ends of the design. They break at the "
                         "left and right edges.",
               "Together the weaves repeat only after more than 32768 ends. They break at the left and right edges.",
               Rect{plan.ends() - 1, 0, 1, plan.picks()});
        misfit(fit.picks, "The weaves repeat after %2 picks, which does not divide the %1 picks of the design. They break at "
                          "the top and bottom edges.",
               "Together the weaves repeat only after more than 32768 picks. They break at the top and bottom edges.",
               Rect{0, plan.picks() - 1, plan.ends(), 1});
    }

    if (!data.bindings.empty()) {
        if (data.bindingsSize == Size{plan.ends(), plan.picks()})
            add(Severity::Info, "%1 binding points were added to the weaves. They stay where they are when the design changes.",
                {number(static_cast<std::int64_t>(data.bindings.size()))});
        else
            add(Severity::Warning, "The %1 binding points that were added belong to a cloth of another size and are not used.",
                {number(static_cast<std::int64_t>(data.bindings.size()))});
    }

    // Floats.
    const FloatLimits limits = floatLimits(machine);
    const auto addFloats = [&](const std::vector<Float>& floatsFound, std::uint64_t count, bool warp) {
        const PlanFloats::Round round = warp ? floats.warpRound : floats.weftRound;
        for (const Float& item : floatsFound) {
            const int limit = warp ? (item.face ? limits.warpFace : limits.warpBack) : (item.face ? limits.weftFace : limits.weftBack);
            const int threads = warp ? plan.picks() : plan.ends();
            const int start = warp ? item.pick : item.end;
            const int passed = item.length == threads ? threads : (item.length * round.threads + round.cells - 1) / round.cells;
            const Rect place = warp ? Rect{item.end, start, 1, std::min(passed, threads - start)}
                                    : Rect{start, item.pick, std::min(passed, threads - start), 1};
            const std::string thread = number((warp ? item.end : item.pick) + 1);
            if (item.length == threads)
                add(Severity::Error, warp ? "End %1 is never bound." : "Pick %1 is never bound.", {thread}, place);
            else if (warp)
                add(Severity::Error,
                    item.face ? "End %1, pick %3: warp float over %2 picks on the face. The limit is %4."
                              : "End %1, pick %3: warp float over %2 picks on the back. The limit is %4.",
                    {thread, number(item.length), number(start + 1), number(limit)}, place);
            else
                add(Severity::Error,
                    item.face ? "Pick %1, end %3: weft float over %2 ends on the face. The limit is %4."
                              : "Pick %1, end %3: weft float over %2 ends on the back. The limit is %4.",
                    {thread, number(item.length), number(start + 1), number(limit)}, place);
        }
        if (count > floatsFound.size())
            add(Severity::Error, warp ? "%1 more warp floats are too long. The longest are listed."
                                      : "%1 more weft floats are too long. The longest are listed.",
                {number(static_cast<std::int64_t>(count - floatsFound.size()))});
    };
    addFloats(floats.warp, floats.warpCount, true);
    addFloats(floats.weft, floats.weftCount, false);

    std::stable_sort(list.begin(), list.end(), [](const Finding& a, const Finding& b) { return a.severity < b.severity; });
    return list;
}

} // namespace loom
