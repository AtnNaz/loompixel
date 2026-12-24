#include "textile/JacquardExporter.h"

#include "textile/HarnessLift.h"
#include "textile/WifExporter.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace loom {
namespace {

/// Bytes collected before they are passed on.
constexpr std::size_t kChunk = std::size_t{1} << 20;
/// Beyond this many marks a text file is of no use to anybody.
constexpr std::int64_t kMaxTextMarks = std::int64_t{1} << 26;

std::vector<Finding> checkTextSize(const JacquardJob& job)
{
    if (std::int64_t{job.plan.ends()} * job.plan.picks() <= kMaxTextMarks)
        return {};
    return {{Severity::Error, "The plan has more than 67 million marks, too many for a text file. Use an image.", {}, {}}};
}

/// A Windows bitmap with one bit per pixel (BITMAPINFOHEADER, no compression).
class BmpExporter final : public JacquardExporter {
public:
    std::string id() const override { return "lift.bmp"; }
    std::string name() const override { return "Lift plan as 1-bit BMP image"; }
    std::string description() const override
    {
        return "An uncompressed Windows bitmap with 1 bit per pixel. One pixel is one end times one pick, the first end "
               "on the left and the first pick at the top. Palette index 1 always means \"end lifted\"; the setting "
               "below decides whether that is shown black or white.";
    }
    std::string suffix() const override { return "bmp"; }
    std::vector<ParamSpec> parameters() const override
    {
        std::vector<ParamSpec> list = liftParameters();
        list.push_back(blackParameter());
        return list;
    }
    Status write(const JacquardJob& job, const ParamSet& settings, const ByteSink& sink,
                 const OperationContext& context) const override
    {
        const LiftRows rows(job.plan, settings);
        const auto width = static_cast<std::uint32_t>(rows.ends());
        const auto height = static_cast<std::uint32_t>(rows.picks());
        const std::uint32_t stride = (width + 31) / 32 * 4;
        constexpr std::uint32_t kHeader = 14 + 40 + 8;
        std::string out;
        out.reserve(kChunk + stride);
        const auto put = [&out](std::uint32_t value, int bytes) {
            for (int i = 0; i < bytes; ++i)
                out += static_cast<char>(static_cast<unsigned char>(value >> (8 * i) & 0xFFU));
        };
        const auto perMetre = [](double perCm) { return static_cast<std::uint32_t>(std::llround(perCm * 100.0)); };
        out += "BM";
        put(kHeader + stride * height, 4);
        put(0, 4);
        put(kHeader, 4);
        put(40, 4);
        put(width, 4);
        put(height, 4); // positive: the rows follow from the bottom up
        put(1, 2);
        put(1, 2);
        put(0, 4);
        put(stride * height, 4);
        put(perMetre(job.data.endsPerCm), 4);
        put(perMetre(job.data.picksPerCm), 4);
        put(2, 4);
        put(2, 4);
        const bool black = liftedIsBlack(settings);
        put(black ? 0x00FFFFFFU : 0U, 4);
        put(black ? 0U : 0x00FFFFFFU, 4);

        std::vector<std::uint8_t> line(stride);
        for (int row = rows.picks() - 1; row >= 0; --row) {
            rows.packRow(row, line.data());
            out.append(reinterpret_cast<const char*>(line.data()), line.size());
            if (out.size() >= kChunk || row == 0) {
                if (context.isCancelled())
                    return cancelledError();
                if (!sink(out))
                    return exportWriteError();
                out.clear();
                context.report(1.0 - static_cast<double>(row) / rows.picks());
            }
        }
        return okStatus();
    }
};

/// Writes one line of text per pick.
class TextExporter final : public JacquardExporter {
public:
    explicit TextExporter(bool csv) : m_csv(csv) {}

    std::string id() const override { return m_csv ? "lift.csv" : "lift.text"; }
    std::string name() const override { return m_csv ? "Lift plan as CSV table" : "Lift plan as plain text"; }
    std::string description() const override
    {
        return m_csv ? "A table with commas (RFC 4180). One line is one pick, one column one end. 1: end lifted, 0: end "
                       "down. The first line and the first column can hold the numbers of the threads, counted from 1."
                     : "One line per pick with one digit per end. 1: end lifted, 0: end down. Weaves of this kind can be "
                       "pasted into the weave editor.";
    }
    std::string suffix() const override { return m_csv ? "csv" : "txt"; }
    std::vector<ParamSpec> parameters() const override
    {
        std::vector<ParamSpec> list = liftParameters();
        if (m_csv)
            list.push_back(ParamSpec::boolean("numbers", "With thread numbers", true));
        return list;
    }
    std::vector<Finding> validate(const JacquardJob& job, const ParamSet&) const override { return checkTextSize(job); }
    Status write(const JacquardJob& job, const ParamSet& settings, const ByteSink& sink,
                 const OperationContext& context) const override
    {
        const LiftRows rows(job.plan, settings);
        const bool numbers = m_csv && settings.boolean("numbers");
        std::string out;
        if (numbers) {
            out += "pick";
            for (int end = 1; end <= rows.ends(); ++end)
                out += "," + std::to_string(end);
            out += "\r\n";
        }
        for (int row = 0; row < rows.picks(); ++row) {
            if (numbers)
                out += std::to_string(row + 1) + ",";
            for (int end = 0; end < rows.ends(); ++end) {
                if (m_csv && end > 0)
                    out += ',';
                out += rows.isLifted(end, row) ? '1' : '0';
            }
            out += "\r\n";
            if (out.size() >= kChunk || row == rows.picks() - 1) {
                if (context.isCancelled())
                    return cancelledError();
                if (!sink(out))
                    return exportWriteError();
                out.clear();
                context.report(static_cast<double>(row + 1) / rows.picks());
            }
        }
        return okStatus();
    }

private:
    bool m_csv;
};

} // namespace

std::vector<Finding> JacquardExporter::validate(const JacquardJob&, const ParamSet&) const { return {}; }

bool JacquardExporterRegistry::add(std::unique_ptr<JacquardExporter> exporter)
{
    if (!exporter || exporter->id().empty() || find(exporter->id()))
        return false;
    m_exporters.push_back(std::move(exporter));
    return true;
}

const JacquardExporter* JacquardExporterRegistry::find(const std::string& id) const
{
    const auto found = std::find_if(m_exporters.begin(), m_exporters.end(), [&](const auto& item) { return item->id() == id; });
    return found == m_exporters.end() ? nullptr : found->get();
}

JacquardExporterRegistry& jacquardExporters()
{
    static JacquardExporterRegistry registry = [] {
        JacquardExporterRegistry created;
        created.add(std::make_unique<BmpExporter>());
        created.add(std::make_unique<TextExporter>(true));
        created.add(std::make_unique<TextExporter>(false));
        created.add(createWifExporter());
        return created;
    }();
    return registry;
}

namespace {

constexpr const char* kColumns = "columns";
constexpr const char* kNoHarness = "The design has no harness plan. Create one first, or export the ends of the design.";

/// "design" for formats that do not ask.
std::string columnsOf(const ParamSet& settings)
{
    const std::string choice = settings.text(kColumns); // empty if there is none
    return choice.empty() ? "design" : choice;
}

/// The job with the plan of the hooks or of the whole cloth in place of the design's.
/// Then the side that faces up is taken care of here, hook by hook, and `settings` say
/// "face" so that the format does not invert everything once more.
Result<std::shared_ptr<const JacquardJob>> throughHarness(const JacquardJob& job, ParamSet& settings, const OperationContext& context)
{
    const std::string columns = columnsOf(settings);
    if (columns == "design" || !job.data.harness)
        return std::shared_ptr<const JacquardJob>(std::shared_ptr<void>(), &job); // not owned
    const bool faceDown = settings.text("side") == "back";
    if (faceDown)
        settings.set("side", "face");
    Result<LiftPlan> plan = hookPlan(job.plan, *job.data.harness, job.data, faceDown, context);
    if (plan && columns == "cloth")
        plan = clothPlan(plan.value(), HarnessMap(*job.data.harness), context);
    if (!plan)
        return plan.error();
    auto arranged = std::make_shared<JacquardJob>(job);
    arranged->plan = std::move(plan).value();
    arranged->warpColors = harnessColors(HarnessMap(*job.data.harness), job.data, job.plan.ends(), columns == "cloth");
    arranged->overviews.reset(); // belong to the other plan
    return std::shared_ptr<const JacquardJob>(std::move(arranged));
}

} // namespace

std::vector<Finding> checkExport(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings)
{
    if (columnsOf(settings) != "design" && !job.data.harness)
        return {{Severity::Error, kNoHarness, {}, {}}};
    ParamSet used = settings;
    Result<std::shared_ptr<const JacquardJob>> arranged = throughHarness(job, used, {});
    if (!arranged)
        return {{Severity::Error, arranged.error().message, {}, {}}};
    return exporter.validate(*arranged.value(), used);
}

Status exportJacquard(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings,
                      const ByteSink& sink, const OperationContext& context)
{
    if (job.plan.isEmpty())
        return Error{ErrorCode::InvalidArgument, "There is no lift plan to export."};
    const Result<ParamSet> values = validate(exporter.parameters(), settings);
    if (!values)
        return values.error();
    if (columnsOf(values.value()) != "design" && !job.data.harness)
        return Error{ErrorCode::InvalidArgument, kNoHarness};
    ParamSet used = values.value();
    Result<std::shared_ptr<const JacquardJob>> arranged = throughHarness(job, used, context);
    if (!arranged)
        return arranged.error();
    for (const Finding& finding : exporter.validate(*arranged.value(), used)) {
        if (finding.severity == Severity::Error)
            return Error{ErrorCode::UnsupportedFormat, describe(finding)};
    }
    return exporter.write(*arranged.value(), used, sink, context);
}

Error exportWriteError() { return {ErrorCode::WriteFailed, "The file could not be written. The disk may be full."}; }

std::vector<ParamSpec> liftParameters()
{
    return {ParamSpec::choice("firstPick", "First pick in the file", "top",
                              {{"top", "Top edge of the design"}, {"bottom", "Bottom edge of the design"}})
                .withHelp("The edge that is woven first."),
            ParamSpec::choice("side", "Side facing up in the loom", "face",
                              {{"face", "Face: lifted ends show on the face"}, {"back", "Back: all marks are inverted"}})
                .withHelp("Heavy or weft-faced cloth is often woven with its face down."),
            ParamSpec::choice("columns", "Columns", "design",
                              {{"design", "Ends of one repeat of the design"},
                               {"hooks", "Hooks, as the harness plan says"},
                               {"cloth", "All ends of the cloth, through the harness"}})
                .withHelp("Hooks include those for selvedges and with special functions.")};
}

LiftRows::LiftRows(const LiftPlan& plan, const ParamSet& settings)
    : m_plan(plan), m_reversed(settings.text("firstPick") == "bottom"), m_inverted(settings.text("side") == "back")
{
    const int tail = plan.ends() % LiftPlan::kBlockSide;
    m_lastMask = tail == 0 ? ~std::uint64_t{0} : (std::uint64_t{1} << tail) - 1;
}

std::uint64_t LiftRows::word(int column, int row) const
{
    std::uint64_t marks = m_plan.word(column, planPick(row));
    if (m_inverted) {
        marks = ~marks;
        if (column == m_plan.blockColumns() - 1)
            marks &= m_lastMask;
    }
    return marks;
}

void LiftRows::packRow(int row, std::uint8_t* bytes) const
{
    const int count = (m_plan.ends() + 7) / 8;
    std::uint64_t marks = 0;
    for (int i = 0; i < count; ++i) {
        if (i % 8 == 0)
            marks = word(i / 8, row);
        auto byte = static_cast<unsigned>(marks >> (i % 8 * 8) & 0xFFU);
        byte = (byte & 0xF0U) >> 4 | (byte & 0x0FU) << 4;
        byte = (byte & 0xCCU) >> 2 | (byte & 0x33U) << 2;
        byte = (byte & 0xAAU) >> 1 | (byte & 0x55U) << 1;
        bytes[i] = static_cast<std::uint8_t>(byte);
    }
}

ParamSpec blackParameter()
{
    return ParamSpec::choice("black", "Black pixels mean", "lifted", {{"lifted", "End lifted"}, {"down", "End down"}});
}

bool liftedIsBlack(const ParamSet& settings) { return settings.text("black") != "down"; }

} // namespace loom
