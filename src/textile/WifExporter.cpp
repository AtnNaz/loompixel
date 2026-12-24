#include "textile/WifExporter.h"

#include "colors/Color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr int kMostShafts = 1024;

/// Not locale-dependent, unlike printf.
std::string sixDecimals(double value)
{
    const std::int64_t millionths = std::llround(value * 1e6);
    const std::string rest = std::to_string(millionths % 1000000);
    return std::to_string(millionths / 1000000) + "." + std::string(6 - rest.size(), '0') + rest;
}

/// A value must stay on its line.
std::string oneLine(const std::string& text)
{
    std::string result;
    for (const char c : text)
        result += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    return result;
}

std::string joined(const std::vector<int>& numbers)
{
    std::string text;
    for (const int number : numbers)
        text += (text.empty() ? "" : ",") + std::to_string(number);
    return text;
}

/// The colours of all threads, each once, numbered from 1.
class ColorNumbers {
public:
    int number(Rgba8 color)
    {
        const std::array<int, 3> key{color.r, color.g, color.b};
        const auto [entry, isNew] = m_numbers.try_emplace(key, static_cast<int>(m_table.size()) + 1);
        if (isNew)
            m_table.push_back(key);
        return entry->second;
    }
    [[nodiscard]] const std::vector<std::array<int, 3>>& table() const { return m_table; }

private:
    std::map<std::array<int, 3>, int> m_numbers;
    std::vector<std::array<int, 3>> m_table;
};

class WifExporter final : public JacquardExporter {
public:
    std::string id() const override { return "lift.wif"; }
    std::string name() const override { return "Weaving Information File (WIF 1.1)"; }
    std::string description() const override
    {
        return "The public text format for shaft weaving, version 1.1 of 1997, read by many weaving programs. Ends that "
               "always move together share a shaft; designs that need more shafts than allowed below cannot be written. "
               "The shed is rising: shafts named for a pick are lifted. End 1 is the left end, pick 1 the first woven.";
    }
    std::string suffix() const override { return "wif"; }
    std::vector<ParamSpec> parameters() const override
    {
        std::vector<ParamSpec> list = liftParameters();
        list.push_back(ParamSpec::choice("lifting", "Lifting", "tieUp",
                                         {{"tieUp", "Tie-up and treadling"}, {"liftPlan", "Lift plan (no treadles)"}}));
        list.push_back(ParamSpec::integer("maxShafts", "Shafts at most", 40, 1, kMostShafts)
                           .withHelp("The number of shafts of the loom or program that will read the file."));
        return list;
    }

    std::vector<Finding> validate(const JacquardJob& job, const ParamSet& settings) const override
    {
        const int limit = settings.integer("maxShafts");
        const Result<ShaftDraft> draft = reduceToShafts(job.plan, limit);
        if (!draft)
            return {{Severity::Error,
                     "This design needs more than %1 shafts, so WIF cannot describe it for such a loom. Use an image or table.",
                     {std::to_string(limit)},
                     {}}};
        return {{Severity::Info, "The design needs %1 shafts and %2 different lifts.",
                 {std::to_string(draft.value().shafts), std::to_string(draft.value().treadles)}, {}}};
    }

    Status write(const JacquardJob& job, const ParamSet& settings, const ByteSink& sink,
                 const OperationContext& context) const override
    {
        Result<ShaftDraft> reduced = reduceToShafts(job.plan, settings.integer("maxShafts"), context);
        if (!reduced)
            return reduced.error();
        ShaftDraft& draft = reduced.value();
        const LiftRows rows(job.plan, settings);
        if (rows.isInverted()) {
            for (std::vector<int>& lifted : draft.tieUp) {
                std::vector<int> others;
                for (int shaft = 1; shaft <= draft.shafts; ++shaft) {
                    if (!std::binary_search(lifted.begin(), lifted.end(), shaft))
                        others.push_back(shaft);
                }
                lifted = std::move(others);
            }
        }
        const bool liftPlan = settings.text("lifting") == "liftPlan";

        ColorNumbers colors;
        std::vector<int> warp;
        std::vector<int> weft;
        for (const Rgba8 color : job.warpColors.empty() ? warpThreadColors(job.data, rows.ends()) : job.warpColors)
            warp.push_back(colors.number(color));
        const std::vector<Rgba8> wefts = weftThreadColors(job.data, rows.picks());
        for (int row = 0; row < rows.picks(); ++row)
            weft.push_back(colors.number(wefts[static_cast<std::size_t>(rows.planPick(row))]));
        const auto isPlain = [](const std::vector<int>& numbers) {
            return std::all_of(numbers.begin(), numbers.end(), [&](int n) { return n == numbers.front(); });
        };
        const bool warpColors = !isPlain(warp);
        const bool weftColors = !isPlain(weft);

        std::string out;
        const auto line = [&out](const std::string& text) { out += text + "\r\n"; };
        const auto section = [&](const char* name) {
            if (!out.empty())
                line("");
            line("[" + std::string(name) + "]");
        };
        section("WIF");
        line("Version=1.1");
        // Date and developers belong to the format, not to this file.
        line("Date=April 20, 1997");
        line("Developers=wif@mhsoft.com");
        line("Source Program=LoomPixel");
        section("CONTENTS");
        for (const char* name : {"COLOR PALETTE", "TEXT", "WEAVING", "WARP", "WEFT", "COLOR TABLE", "THREADING"})
            line(std::string(name) + "=true");
        if (liftPlan) {
            line("LIFTPLAN=true");
        } else {
            line("TIEUP=true");
            line("TREADLING=true");
        }
        if (warpColors)
            line("WARP COLORS=true");
        if (weftColors)
            line("WEFT COLORS=true");
        section("COLOR PALETTE");
        line("Entries=" + std::to_string(colors.table().size()));
        line("Form=RGB");
        line("Range=0,255");
        section("TEXT");
        line("Title=" + oneLine(job.title));
        section("WEAVING");
        line("Shafts=" + std::to_string(draft.shafts));
        line("Treadles=" + std::to_string(liftPlan ? 0 : draft.treadles));
        line("Rising Shed=true");
        const auto threads = [&](const char* name, int count, int color, double perCm) {
            section(name);
            line("Threads=" + std::to_string(count));
            line("Color=" + std::to_string(color));
            line("Units=Centimeters");
            line("Spacing=" + sixDecimals(1.0 / perCm));
        };
        threads("WARP", rows.ends(), warp.front(), job.data.endsPerCm);
        threads("WEFT", rows.picks(), weft.front(), job.data.picksPerCm);
        section("COLOR TABLE");
        for (std::size_t i = 0; i < colors.table().size(); ++i) {
            const auto& [r, g, b] = colors.table()[i];
            line(std::to_string(i + 1) + "=" + joined({r, g, b}));
        }
        const auto numbered = [&](const char* name, const std::vector<int>& values) {
            section(name);
            for (std::size_t i = 0; i < values.size(); ++i)
                line(std::to_string(i + 1) + "=" + std::to_string(values[i]));
        };
        numbered("THREADING", draft.threading);
        const auto treadleAt = [&](int row) { return draft.treadling[static_cast<std::size_t>(rows.planPick(row))]; };
        // A pick or treadle that lifts nothing is left out: a missing number means
        // "none", while an empty value upsets some readers.
        if (liftPlan) {
            section("LIFTPLAN");
            for (int row = 0; row < rows.picks(); ++row) {
                const std::vector<int>& lifted = draft.tieUp[static_cast<std::size_t>(treadleAt(row)) - 1];
                if (!lifted.empty())
                    line(std::to_string(row + 1) + "=" + joined(lifted));
            }
        } else {
            section("TIEUP");
            for (std::size_t i = 0; i < draft.tieUp.size(); ++i) {
                if (!draft.tieUp[i].empty())
                    line(std::to_string(i + 1) + "=" + joined(draft.tieUp[i]));
            }
            std::vector<int> treadling;
            for (int row = 0; row < rows.picks(); ++row)
                treadling.push_back(treadleAt(row));
            numbered("TREADLING", treadling);
        }
        if (warpColors)
            numbered("WARP COLORS", warp);
        if (weftColors)
            numbered("WEFT COLORS", weft);
        if (context.isCancelled())
            return cancelledError();
        return sink(out) ? okStatus() : Status(exportWriteError());
    }
};

} // namespace

Result<ShaftDraft> reduceToShafts(const LiftPlan& plan, int maxShafts, const OperationContext& context)
{
    ShaftDraft draft;
    if (plan.isEmpty())
        return draft;
    using Line = std::vector<std::uint64_t>;
    const auto rows = static_cast<std::size_t>(plan.blockRows());
    std::map<Line, int> shafts;
    std::vector<int> firstEnd; ///< of each shaft
    std::array<Line, LiftPlan::kBlockSide> lines;
    for (int column = 0; column < plan.blockColumns(); ++column) {
        if (context.isCancelled())
            return cancelledError();
        for (Line& line : lines)
            line.assign(rows, 0);
        for (std::size_t row = 0; row < rows; ++row) {
            const LiftPlan::Block block = transposed(plan.block(column, static_cast<int>(row)));
            for (std::size_t i = 0; i < lines.size(); ++i)
                lines[i][row] = block[i];
        }
        const int first = column * LiftPlan::kBlockSide;
        const int count = std::min(LiftPlan::kBlockSide, plan.ends() - first);
        for (int i = 0; i < count; ++i) {
            const auto [entry, isNew]
                = shafts.try_emplace(lines[static_cast<std::size_t>(i)], static_cast<int>(shafts.size()) + 1);
            if (isNew) {
                if (entry->second > maxShafts)
                    return Error{ErrorCode::LimitExceeded, "The design needs more shafts than allowed."};
                firstEnd.push_back(first + i);
            }
            draft.threading.push_back(entry->second);
        }
    }
    draft.shafts = static_cast<int>(firstEnd.size());
    std::map<std::vector<int>, int> treadles;
    for (int pick = 0; pick < plan.picks(); ++pick) {
        std::vector<int> lifted;
        for (std::size_t i = 0; i < firstEnd.size(); ++i) {
            if (plan.isWarpUp(firstEnd[i], pick))
                lifted.push_back(static_cast<int>(i) + 1);
        }
        const auto [entry, isNew] = treadles.try_emplace(std::move(lifted), static_cast<int>(treadles.size()) + 1);
        if (isNew)
            draft.tieUp.push_back(entry->first);
        draft.treadling.push_back(entry->second);
    }
    draft.treadles = static_cast<int>(draft.tieUp.size());
    return draft;
}

std::unique_ptr<JacquardExporter> createWifExporter() { return std::make_unique<WifExporter>(); }

} // namespace loom
