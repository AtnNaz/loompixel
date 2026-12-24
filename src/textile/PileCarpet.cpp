#include "textile/PileCarpet.h"

#include "color_operations/ColorCounting.h"
#include "colors/ColorScience.h"
#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

namespace loom {
namespace {

constexpr Rgba8 kGround{128, 128, 128, 255};
constexpr Rgba8 kMissingColor{255, 0, 255, 255};
constexpr int kStripe = 256; ///< design columns counted together
constexpr int kRows = 64;

std::uint32_t keyOf(Rgba8 c) { return std::uint32_t{c.r} << 16 | std::uint32_t{c.g} << 8 | c.b; }
Rgba8 opaque(Rgba8 c) { return {c.r, c.g, c.b, 255}; }

Error invalid(const char* text) { return Error{ErrorCode::InvalidArgument, text}; }

/// The colours of a design with their pixels in every column.
struct Histogram {
    std::vector<ColorCount> colors; ///< opaque, most used first
    std::unordered_map<std::uint32_t, int> index;
    std::uint64_t transparent = 0;
    std::vector<std::uint32_t> pixels; ///< colours x columns
    std::vector<std::int32_t> firstRow; ///< of the colour in the column; negative: none
};

Result<Histogram> histogram(const DocumentState& state, const OperationContext& context)
{
    const Result<ColorCounts> counted = countColors(state, CountedPixels::Design, context);
    if (!counted)
        return counted.error();
    Histogram result;
    result.transparent = counted.value().transparent;
    for (const ColorCount& entry : counted.value().colors) {
        // Opacity is no property of a yarn.
        const auto [it, isNew] = result.index.try_emplace(keyOf(entry.color), static_cast<int>(result.colors.size()));
        if (isNew)
            result.colors.push_back({opaque(entry.color), entry.pixels});
        else
            result.colors[static_cast<std::size_t>(it->second)].pixels += entry.pixels;
        if (result.colors.size() > PileCarpet::kMaxRules)
            return Error{ErrorCode::LimitExceeded, "The design has more than 256 colours. Reduce its colours to those of the yarns first."};
    }
    std::stable_sort(result.colors.begin(), result.colors.end(), [](const ColorCount& a, const ColorCount& b) { return a.pixels > b.pixels; });
    for (std::size_t i = 0; i < result.colors.size(); ++i)
        result.index[keyOf(result.colors[i].color)] = static_cast<int>(i);

    const auto width = static_cast<std::size_t>(state.size.width);
    result.pixels.assign(result.colors.size() * width, 0);
    result.firstRow.assign(result.colors.size() * width, -1);
    // Stripes of columns, so that no two threads write to the same place.
    parallelFor((width + kStripe - 1) / kStripe, [&](std::size_t stripe) {
        const int left = static_cast<int>(stripe) * kStripe;
        const int columns = std::min(kStripe, state.size.width - left);
        thread_local std::vector<Rgba8> buffer;
        buffer.resize(static_cast<std::size_t>(kStripe) * kRows);
        std::uint32_t lastKey = 0;
        int lastIndex = -1;
        for (int top = 0; top < state.size.height && !context.isCancelled(); top += kRows) {
            const int rows = std::min(kRows, state.size.height - top);
            compositeStraight(state, Rect{left, top, columns, rows}, buffer.data(), kStripe);
            for (int y = 0; y < rows; ++y) {
                for (int x = 0; x < columns; ++x) {
                    const Rgba8 pixel = buffer[static_cast<std::size_t>(y * kStripe + x)];
                    if (pixel.a == 0)
                        continue;
                    if (const std::uint32_t key = keyOf(pixel); key != lastKey || lastIndex < 0) {
                        const auto found = result.index.find(key);
                        if (found == result.index.end())
                            continue; // cannot happen: all colours have been counted
                        lastKey = key;
                        lastIndex = found->second;
                    }
                    const std::size_t at = static_cast<std::size_t>(lastIndex) * width + static_cast<std::size_t>(left + x);
                    if (result.pixels[at]++ == 0)
                        result.firstRow[at] = top + y;
                }
            }
        }
    });
    if (context.isCancelled())
        return cancelledError();
    return result;
}

std::string percent(std::uint64_t part, std::uint64_t whole)
{
    return shortNumber(whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole));
}

std::string csvField(const std::string& text)
{
    // Spreadsheets run a field that starts like a formula, even inside quotes.
    std::string safe = text;
    if (!safe.empty() && std::string_view("=+-@\t\r").find(safe.front()) != std::string_view::npos)
        safe.insert(safe.begin(), '\'');
    std::string quoted = "\"";
    for (const char c : safe)
        quoted += c == '"' ? std::string("\"\"") : std::string(1, c);
    return quoted + '"';
}

} // namespace

// ----------------------------------------------------------------------- data

const PileRule* PileCarpet::findRule(Rgba8 design) const
{
    const auto found = std::find_if(rules.begin(), rules.end(), [&](const PileRule& rule) { return keyOf(rule.design) == keyOf(design); });
    return found == rules.end() ? nullptr : &*found;
}

PileRule PileCarpet::ruleFor(Rgba8 design) const
{
    if (const PileRule* rule = findRule(design))
        return *rule;
    return {opaque(design), opaque(design), -1, kind, std::nullopt};
}

void PileCarpet::setRule(const PileRule& rule)
{
    std::erase_if(rules, [&](const PileRule& old) { return keyOf(old.design) == keyOf(rule.design); });
    if (!(ruleFor(rule.design) == rule))
        rules.push_back(rule);
}

Status checkPileCarpet(const PileCarpet& carpet)
{
    if (carpet.frames.size() > PileCarpet::kMaxFrames)
        return invalid("The carpet has too many frames.");
    if (carpet.rules.size() > PileCarpet::kMaxRules)
        return invalid("The carpet has too many colours.");
    if (carpet.tuftsPerPixelX < 1 || carpet.tuftsPerPixelY < 1 || carpet.tuftsPerPixelX > PileCarpet::kMaxTuftsPerPixel
        || carpet.tuftsPerPixelY > PileCarpet::kMaxTuftsPerPixel)
        return invalid("The number of tufts for one design pixel is not valid.");
    if (carpet.machineFrames < 0 || carpet.machineFrames > static_cast<int>(PileCarpet::kMaxFrames))
        return invalid("The number of frames of the machine is not valid.");
    if (carpet.deadCrimp && !(*carpet.deadCrimp >= 0.0 && *carpet.deadCrimp <= PileCarpet::kMaxDeadCrimp))
        return invalid("The crimp of the dead yarn is not valid.");
    std::size_t groups = 0;
    for (const PileFrame& frame : carpet.frames) {
        groups += frame.colors.size();
        if (groups > PileCarpet::kMaxGroups)
            return Error{ErrorCode::LimitExceeded, "The frames change their colours more than 100000 times. Reduce the colours of the design or use more frames."};
        if (frame.name.size() > TextileData::kMaxNameLength)
            return invalid("The name of a frame is too long.");
        if (frame.colors.empty() || frame.colors.size() > TextileData::kMaxThreadGroups)
            return invalid("The colours of a frame are not valid.");
        std::int64_t threads = 0;
        for (const ThreadGroup& group : frame.colors) {
            threads += group.count;
            if (group.count < 1 || threads > LiftPlan::kMaxThreads)
                return invalid("The colours of a frame are not valid.");
        }
    }
    for (std::size_t i = 0; i < carpet.rules.size(); ++i) {
        const PileRule& rule = carpet.rules[i];
        if (rule.frame >= static_cast<int>(PileCarpet::kMaxFrames)
            || (rule.height && !(*rule.height >= 0.0 && *rule.height <= PileCarpet::kMaxHeight)) || carpet.findRule(rule.design) != &rule)
            return invalid("A colour of the carpet is not valid.");
    }
    return okStatus();
}

// ----------------------------------------------------------------------- plan

int PilePlan::indexOf(Rgba8 pixel) const
{
    if (pixel.a == 0)
        return -1;
    const auto found = m_index.find(keyOf(pixel));
    return found == m_index.end() ? -1 : found->second;
}

std::uint8_t PilePlan::frameAt(Rgba8 pixel, int column) const
{
    const int index = indexOf(pixel);
    return index < 0 ? kNoPile
                     : m_frames[static_cast<std::size_t>(index) * static_cast<std::size_t>(m_tufts.width) + static_cast<std::size_t>(column)];
}

std::optional<Rgba8> PilePlan::wantedYarn(Rgba8 pixel) const
{
    const int index = indexOf(pixel);
    return index < 0 ? std::nullopt : m_colors[static_cast<std::size_t>(index)].rule.yarn;
}

Result<PilePlan> PilePlan::build(const DocumentState& state, const PileCarpet& carpet, const OperationContext& context)
{
    if (const Status status = checkPileCarpet(carpet); !status)
        return status.error();
    const std::int64_t across = std::int64_t{state.size.width} * carpet.tuftsPerPixelX;
    const std::int64_t along = std::int64_t{state.size.height} * carpet.tuftsPerPixelY;
    if (across > LiftPlan::kMaxThreads || along > LiftPlan::kMaxThreads)
        return Error{ErrorCode::LimitExceeded, "The carpet has too many tufts in one direction."};
    Result<Histogram> counted = histogram(state, context);
    if (!counted)
        return counted.error();
    Histogram& h = counted.value();

    PilePlan plan;
    plan.m_design = state.size;
    plan.m_tufts = {static_cast<int>(across), static_cast<int>(along)};
    plan.m_index = std::move(h.index);
    plan.m_transparent = h.transparent;
    const auto columns = static_cast<std::size_t>(across);
    const std::size_t frames = carpet.frames.size();
    for (const PileFrame& frame : carpet.frames) {
        const std::vector<Rgba8> colors = threadColors(frame.colors, static_cast<int>(across));
        plan.m_threadColors.insert(plan.m_threadColors.end(), colors.begin(), colors.end());
    }
    const auto yarnAt = [&](std::size_t frame, std::size_t column) { return plan.m_threadColors[frame * columns + column]; };

    // Similarity of yarns is asked for again and again; there are few different ones.
    std::unordered_map<std::uint32_t, Lab> labs;
    const auto labOf = [&](Rgba8 color) {
        const auto [it, isNew] = labs.try_emplace(keyOf(color));
        if (isNew)
            it->second = toLab(color);
        return it->second;
    };
    std::vector<std::uint64_t> pile(frames * columns, 0); // tufts of every thread
    plan.m_frames.assign(h.colors.size() * columns, kNoPile);
    for (std::size_t i = 0; i < h.colors.size(); ++i) {
        DesignColor color;
        color.rule = carpet.ruleFor(h.colors[i].color);
        color.pixels = h.colors[i].pixels;
        std::unordered_map<std::uint32_t, double> similarity;
        const auto distance = [&](Rgba8 yarn) {
            const auto [it, isNew] = similarity.try_emplace(keyOf(yarn));
            if (isNew)
                it->second = deltaE2000(labOf(yarn), labOf(*color.rule.yarn));
            return it->second;
        };
        for (std::size_t column = 0; column < columns && color.rule.yarn; ++column) {
            const std::size_t x = column / static_cast<std::size_t>(carpet.tuftsPerPixelX);
            const std::size_t at = i * static_cast<std::size_t>(state.size.width) + x;
            const std::uint64_t tufts = std::uint64_t{h.pixels[at]} * static_cast<std::uint64_t>(carpet.tuftsPerPixelY);
            std::size_t chosen = frames;
            const bool fixed = color.rule.frame >= 0;
            for (std::size_t frame = 0; frame < frames && chosen == frames; ++frame) {
                if ((!fixed || static_cast<std::size_t>(color.rule.frame) == frame) && keyOf(yarnAt(frame, column)) == keyOf(*color.rule.yarn))
                    chosen = frame;
            }
            const bool exact = chosen < frames;
            if (!exact && carpet.substitute) {
                double best = std::numeric_limits<double>::max();
                for (std::size_t frame = 0; frame < frames; ++frame) {
                    if (const double d = distance(yarnAt(frame, column)); d < best) {
                        best = d;
                        chosen = frame;
                    }
                }
            }
            plan.m_frames[i * columns + column] = chosen < frames ? static_cast<std::uint8_t>(chosen + 1) : kMissing;
            if (tufts == 0)
                continue;
            color.tufts += tufts;
            if (chosen < frames)
                pile[chosen * columns + column] += tufts;
            if (!exact) {
                (chosen < frames ? color.substituted : color.missing) += tufts;
                const Point place{static_cast<int>(x), h.firstRow[at]};
                if (!color.firstMissing || place.y < color.firstMissing->y)
                    color.firstMissing = place;
            }
        }
        plan.m_colors.push_back(std::move(color));
    }

    for (std::size_t frame = 0; frame < frames; ++frame) {
        std::map<std::uint32_t, ThreadUse> uses;
        for (std::size_t column = 0; column < columns; ++column) {
            const Rgba8 color = opaque(yarnAt(frame, column));
            ThreadUse& use = uses[keyOf(color)];
            use.frame = static_cast<int>(frame);
            use.color = color;
            ++use.threads;
            use.pile += pile[frame * columns + column];
            use.dead += static_cast<std::uint64_t>(along) - pile[frame * columns + column];
        }
        for (const auto& [key, use] : uses) {
            plan.m_threads.push_back(use);
            plan.m_pileTufts += use.pile;
            plan.m_deadTufts += use.dead;
        }
    }

    std::vector<std::uint32_t> yarns;
    for (int x = 0; x < state.size.width; ++x) {
        yarns.clear();
        for (std::size_t i = 0; i < plan.m_colors.size(); ++i) {
            const std::optional<Rgba8>& yarn = plan.m_colors[i].rule.yarn;
            if (yarn && h.pixels[i * static_cast<std::size_t>(state.size.width) + static_cast<std::size_t>(x)] > 0
                && std::find(yarns.begin(), yarns.end(), keyOf(*yarn)) == yarns.end())
                yarns.push_back(keyOf(*yarn));
        }
        if (static_cast<int>(yarns.size()) > plan.m_mostYarns) {
            plan.m_mostYarns = static_cast<int>(yarns.size());
            plan.m_mostYarnsColumn = x;
        }
    }
    return plan;
}

// --------------------------------------------------------------------- checks

std::vector<Finding> checkPile(const PileCarpet& carpet, const PilePlan& plan)
{
    std::vector<Finding> findings;
    const auto add = [&](Severity severity, const char* text, std::vector<std::string> values = {}, std::optional<Rect> place = std::nullopt) {
        findings.push_back({severity, text, std::move(values), place});
    };
    const auto frames = static_cast<int>(carpet.frames.size());
    if (frames == 0) {
        add(Severity::Error, "The carpet has no frames yet.");
        return findings;
    }
    if (carpet.machineFrames > 0 && frames > carpet.machineFrames)
        add(Severity::Error, "The carpet has %1 frames, but the machine takes only %2.", {std::to_string(frames), std::to_string(carpet.machineFrames)});
    if (plan.mostYarnsInColumn() > frames)
        add(Severity::Warning, "Column %1 of the design needs %2 pile yarns, but there are only %3 frames.",
            {std::to_string(plan.columnWithMostYarns() + 1), std::to_string(plan.mostYarnsInColumn()), std::to_string(frames)},
            Rect{plan.columnWithMostYarns(), 0, 1, plan.design().height});
    for (const PilePlan::DesignColor& color : plan.colors()) {
        if (!color.rule.yarn)
            continue;
        const std::string design = toHex(color.rule.design);
        const std::string yarn = toHex(*color.rule.yarn);
        std::optional<Rect> place;
        if (color.firstMissing)
            place = Rect{color.firstMissing->x, color.firstMissing->y, 1, 1};
        if (color.rule.frame >= frames && color.pixels > 0)
            add(Severity::Error, "The colour %1 is to come from frame %2, which does not exist.", {design, std::to_string(color.rule.frame + 1)}, place);
        else if (color.missing > 0 && color.missing == color.tufts)
            add(Severity::Error, "No frame has the yarn %2 where the colour %1 needs it: %3 tufts.", {design, yarn, std::to_string(color.missing)}, place);
        else if (color.missing > 0)
            add(Severity::Error, "%3 of the %4 tufts of the colour %1 stand where no frame has the yarn %2.",
                {design, yarn, std::to_string(color.missing), std::to_string(color.tufts)}, place);
        if (color.substituted > 0)
            add(Severity::Warning, "%1 tufts of the colour %2 are made with the most similar yarn at their place.",
                {std::to_string(color.substituted), design}, place);
        if (carpet.faceToFace && color.rule.kind == PileKind::Loop)
            add(Severity::Error, "The colour %1 is to have loops, but in face-to-face weaving all pile is cut.", {design});
    }
    for (int frame = 0; frame < frames; ++frame) {
        std::uint64_t pile = 0;
        for (const PilePlan::ThreadUse& use : plan.threads())
            pile += use.frame == frame ? use.pile : 0;
        if (pile == 0)
            add(Severity::Warning, "Frame %1 makes no pile at all; its yarn lies dead in the ground.", {std::to_string(frame + 1)});
    }
    for (const PilePlan::ThreadUse& use : plan.threads()) {
        const auto same = [&](const PilePlan::ThreadUse& other) { return other.frame == use.frame && other.pile > 0; };
        if (use.pile == 0 && std::any_of(plan.threads().begin(), plan.threads().end(), same))
            add(Severity::Info, "The yarn %1 in frame %2 makes no pile.", {toHex(use.color), std::to_string(use.frame + 1)});
    }
    // Reducing the colours of a scan often leaves two shades of one yarn.
    std::vector<Rgba8> yarns;
    for (const PilePlan::DesignColor& color : plan.colors()) {
        if (color.rule.yarn && std::find(yarns.begin(), yarns.end(), *color.rule.yarn) == yarns.end())
            yarns.push_back(*color.rule.yarn);
    }
    constexpr int kMostPairs = 8;
    int pairs = 0;
    for (std::size_t i = 0; i < yarns.size(); ++i) {
        for (std::size_t j = i + 1; j < yarns.size() && pairs < kMostPairs; ++j) {
            if (deltaE2000(toLab(yarns[i]), toLab(yarns[j])) < kAlikeYarns) {
                ++pairs;
                add(Severity::Warning, "The yarns %1 and %2 look almost alike. If they are one yarn, choose the same one for both colours.",
                    {toHex(yarns[i]), toHex(yarns[j])});
            }
        }
    }
    const std::uint64_t all = plan.pileTufts() + plan.deadTufts();
    add(Severity::Info, "%1 tufts, %2 across and %3 along the carpet.",
        {std::to_string(plan.pileTufts()), std::to_string(plan.tufts().width), std::to_string(plan.tufts().height)});
    add(Severity::Info, "%1 % of the places along the pile threads make pile, %2 % are dead.",
        {percent(plan.pileTufts(), all), percent(plan.deadTufts(), all)});
    if (plan.transparentPixels() > 0)
        add(Severity::Info, "%1 pixels are empty and get no pile.", {std::to_string(plan.transparentPixels())});
    if (carpet.faceToFace)
        add(Severity::Info, "The lower carpet shows the design mirrored.");
    std::stable_sort(findings.begin(), findings.end(), [](const Finding& a, const Finding& b) { return a.severity < b.severity; });
    return findings;
}

PileCarpet withJoinedYarns(PileCarpet carpet, const PilePlan& plan)
{
    std::vector<Rgba8> kept;
    for (const PilePlan::DesignColor& color : plan.colors()) { // most used first
        // The plan may be older than the carpet, so only its order counts.
        PileRule rule = carpet.ruleFor(color.rule.design);
        if (!rule.yarn)
            continue;
        const Lab own = toLab(*rule.yarn);
        const auto alike = std::find_if(kept.begin(), kept.end(), [&](Rgba8 yarn) { return deltaE2000(toLab(yarn), own) < kAlikeYarns; });
        if (alike == kept.end()) {
            kept.push_back(*rule.yarn);
        } else if (!(*alike == *rule.yarn)) {
            rule.yarn = *alike;
            rule.frame = -1; // the one it was fixed to has the other yarn
            carpet.setRule(rule);
        }
    }
    return carpet;
}

// --------------------------------------------------------------------- frames

Result<std::vector<PileFrame>> framesForDesign(const DocumentState& state, const PileCarpet& carpet, int maximum, int narrowest,
                                               const OperationContext& context)
{
    if (maximum < 1 || maximum > static_cast<int>(PileCarpet::kMaxFrames) || narrowest < 1)
        return invalid("The number of frames is not valid.");
    if (const Status status = checkPileCarpet(carpet); !status)
        return status.error();
    if (std::int64_t{state.size.width} * carpet.tuftsPerPixelX > LiftPlan::kMaxThreads)
        return Error{ErrorCode::LimitExceeded, "The carpet has too many tufts in one direction."};
    const Result<Histogram> counted = histogram(state, context);
    if (!counted)
        return counted.error();
    const Histogram& h = counted.value();
    const auto width = static_cast<std::size_t>(state.size.width);

    struct Yarn {
        Rgba8 color;
        std::uint64_t pixels = 0;
        std::vector<std::uint64_t> columns;
    };
    std::vector<Yarn> yarns;
    for (std::size_t i = 0; i < h.colors.size(); ++i) {
        const std::optional<Rgba8> wanted = carpet.ruleFor(h.colors[i].color).yarn;
        if (!wanted)
            continue;
        auto yarn = std::find_if(yarns.begin(), yarns.end(), [&](const Yarn& y) { return keyOf(y.color) == keyOf(*wanted); });
        if (yarn == yarns.end())
            yarn = yarns.insert(yarns.end(), {opaque(*wanted), 0, std::vector<std::uint64_t>(width, 0)});
        yarn->pixels += h.colors[i].pixels;
        for (std::size_t x = 0; x < width; ++x)
            yarn->columns[x] += h.pixels[i * width + x];
    }
    std::stable_sort(yarns.begin(), yarns.end(), [](const Yarn& a, const Yarn& b) { return a.pixels > b.pixels; });
    // Every column of a stripe asks for what the whole stripe needs.
    const auto stripe = static_cast<std::size_t>((narrowest + carpet.tuftsPerPixelX - 1) / carpet.tuftsPerPixelX);
    for (Yarn& yarn : yarns) {
        for (std::size_t begin = 0; stripe > 1 && begin < width; begin += stripe) {
            // What is left at the right edge belongs to the last whole stripe.
            const std::size_t end = begin + 2 * stripe > width ? width : begin + stripe;
            const auto first = yarn.columns.begin() + static_cast<std::ptrdiff_t>(begin);
            const auto last = yarn.columns.begin() + static_cast<std::ptrdiff_t>(end);
            std::fill(first, last, std::accumulate(first, last, std::uint64_t{0}));
            begin = end - stripe;
        }
    }

    std::vector<PileFrame> frames;
    const auto most = static_cast<std::size_t>(maximum);
    if (yarns.size() <= most) {
        for (const Yarn& yarn : yarns)
            frames.push_back({{}, {{yarn.color, 1}}});
        return frames;
    }
    // As many frames of one yarn as still leave room for the others in every column.
    std::size_t own = most - 1;
    std::size_t bestOwn = 0;
    std::uint64_t leastMissing = std::numeric_limits<std::uint64_t>::max();
    for (std::size_t count = own + 1; count-- > 0;) {
        std::uint64_t missing = 0;
        std::vector<std::uint64_t> rest;
        for (std::size_t x = 0; x < width; ++x) {
            rest.clear();
            for (std::size_t i = count; i < yarns.size(); ++i) {
                if (yarns[i].columns[x] > 0)
                    rest.push_back(yarns[i].columns[x]);
            }
            std::sort(rest.rbegin(), rest.rend());
            for (std::size_t i = most - count; i < rest.size(); ++i)
                missing += rest[i];
        }
        if (missing < leastMissing) {
            leastMissing = missing;
            bestOwn = count;
        }
        if (missing == 0)
            break;
    }
    own = bestOwn;
    for (std::size_t i = 0; i < own; ++i)
        frames.push_back({{}, {{yarns[i].color, 1}}});

    // The shared frames, column by column. A yarn stays in its frame as long as it
    // is needed, so that few groups have to be drawn in.
    const std::size_t shared = most - own;
    std::vector<std::vector<int>> threads(shared, std::vector<int>(width, -1));
    std::vector<int> now(shared, -1);
    std::vector<int> needed;
    for (std::size_t x = 0; x < width; ++x) {
        needed.clear();
        for (std::size_t i = own; i < yarns.size(); ++i) {
            if (yarns[i].columns[x] > 0)
                needed.push_back(static_cast<int>(i));
        }
        std::stable_sort(needed.begin(), needed.end(), [&](int a, int b) {
            return yarns[static_cast<std::size_t>(a)].columns[x] > yarns[static_cast<std::size_t>(b)].columns[x];
        });
        needed.resize(std::min(needed.size(), shared));
        std::vector<bool> taken(shared, false);
        std::vector<int> open;
        for (const int yarn : needed) {
            const auto frame = std::find(now.begin(), now.end(), yarn);
            if (frame != now.end())
                taken[static_cast<std::size_t>(frame - now.begin())] = true;
            else
                open.push_back(yarn);
        }
        for (const int yarn : open) {
            const auto frame = static_cast<std::size_t>(std::find(taken.begin(), taken.end(), false) - taken.begin());
            taken[frame] = true;
            now[frame] = yarn;
        }
        for (std::size_t frame = 0; frame < shared; ++frame)
            threads[frame][x] = now[frame];
    }
    for (std::vector<int>& row : threads) {
        // Threads before the first use take the colour that follows.
        const auto first = std::find_if(row.begin(), row.end(), [](int yarn) { return yarn >= 0; });
        if (first == row.end())
            continue; // a frame that nothing needs
        std::fill(row.begin(), first, *first);
        PileFrame frame{{}, {}};
        for (const int yarn : row) {
            const Rgba8 color = yarns[static_cast<std::size_t>(yarn)].color;
            if (frame.colors.empty() || !(frame.colors.back().color == color))
                frame.colors.push_back({color, 0});
            frame.colors.back().count += carpet.tuftsPerPixelX;
        }
        if (frame.colors.size() == 1)
            frame.colors.front().count = 1;
        frames.push_back(std::move(frame));
    }
    PileCarpet result;
    result.frames = frames;
    if (const Status status = checkPileCarpet(result); !status)
        return status.error();
    return frames;
}

// -------------------------------------------------------------------- picture

Rgba8 frameColor(int frame)
{
    static constexpr std::array<Rgba8, 8> kColors{{{228, 87, 46, 255}, {41, 128, 185, 255}, {243, 196, 15, 255}, {39, 174, 96, 255},
                                                   {142, 68, 173, 255}, {26, 188, 156, 255}, {127, 85, 57, 255}, {233, 130, 180, 255}}};
    const Rgba8 base = kColors[static_cast<std::size_t>(frame - 1) % kColors.size()];
    const int darker = (frame - 1) / static_cast<int>(kColors.size()); // 0..3
    const auto shade = [darker](std::uint8_t c) { return static_cast<std::uint8_t>(c * (5 - darker) / 5); };
    return {shade(base.r), shade(base.g), shade(base.b), 255};
}

void renderPile(const DocumentState& state, const PileCarpet& carpet, const PilePlan& plan, PileLook look, int onlyFrame, const Rect& tufts,
                Rgba8* dst, std::ptrdiff_t stride)
{
    const int px = carpet.tuftsPerPixelX;
    const int py = carpet.tuftsPerPixelY;
    const bool mirrored = look == PileLook::Lower && onlyFrame == 0;
    const int firstColumn = mirrored ? plan.tufts().width - (tufts.x + tufts.width) : tufts.x;
    const int left = firstColumn / px;
    const int right = (firstColumn + tufts.width - 1) / px;
    std::vector<Rgba8> pixels(static_cast<std::size_t>(right - left + 1));
    int shown = -1;
    for (int y = 0; y < tufts.height; ++y) {
        Rgba8* out = dst + y * stride;
        const int row = (tufts.y + y) / py;
        if (row == shown) { // rows within one pixel are alike
            std::copy_n(out - stride, tufts.width, out);
            continue;
        }
        shown = row;
        compositeStraight(state, Rect{left, row, right - left + 1, 1}, pixels.data(), right - left + 1);
        for (int x = 0; x < tufts.width; ++x) {
            const int column = firstColumn + (mirrored ? tufts.width - 1 - x : x);
            const Rgba8 pixel = pixels[static_cast<std::size_t>(column / px - left)];
            const std::uint8_t frame = plan.frameAt(pixel, column);
            if (onlyFrame > 0)
                out[x] = frame == onlyFrame ? kBlack : kWhite;
            else if (frame == PilePlan::kMissing)
                out[x] = kMissingColor;
            else if (frame == PilePlan::kNoPile)
                out[x] = kGround;
            else
                out[x] = look == PileLook::Frames ? frameColor(frame) : opaque(plan.threadColor(frame, column));
        }
    }
}

std::string creelCsv(const PileCarpet& carpet, const PilePlan& plan)
{
    std::string csv = "\xEF\xBB\xBF" "frame,name,first thread,last thread,threads,colour\r\n";
    for (std::size_t frame = 0; frame < carpet.frames.size(); ++frame) {
        const int columns = plan.tufts().width;
        for (int column = 0; column < columns;) {
            const Rgba8 color = plan.threadColor(static_cast<int>(frame) + 1, column);
            int end = column + 1;
            while (end < columns && plan.threadColor(static_cast<int>(frame) + 1, end) == color)
                ++end;
            csv += std::to_string(frame + 1) + ',' + csvField(carpet.frames[frame].name) + ',' + std::to_string(column + 1) + ','
                + std::to_string(end) + ',' + std::to_string(end - column) + ',' + toHex(color) + "\r\n";
            column = end;
        }
    }
    return csv;
}

} // namespace loom
