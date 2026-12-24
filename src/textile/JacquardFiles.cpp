#include "textile/JacquardFiles.h"

#include "files/SaveFile.h"
#include "textile/TextileJson.h"

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <memory>
#include <string_view>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

QString text(const std::string& value) { return QString::fromStdString(value); }

class PngExporter final : public JacquardExporter {
public:
    std::string id() const override { return "lift.png"; }
    std::string name() const override { return "Lift plan as 1-bit PNG image"; }
    std::string description() const override
    {
        return "A PNG image with 1 bit per pixel and a palette of two colours. One pixel is one end times one pick, the "
               "first end on the left and the first pick at the top. Palette index 1 always means \"end lifted\"; the "
               "setting below decides whether that is shown black or white. The densities are stored as resolution.";
    }
    std::string suffix() const override { return "png"; }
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
        const bool black = liftedIsBlack(settings);
        QImage image(rows.ends(), rows.picks(), QImage::Format_Mono);
        if (image.isNull())
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
        image.setColorTable({black ? qRgb(255, 255, 255) : qRgb(0, 0, 0), black ? qRgb(0, 0, 0) : qRgb(255, 255, 255)});
        image.setDotsPerMeterX(static_cast<int>(std::lround(job.data.endsPerCm * 100.0)));
        image.setDotsPerMeterY(static_cast<int>(std::lround(job.data.picksPerCm * 100.0)));
        for (int row = 0; row < rows.picks(); ++row)
            rows.packRow(row, image.scanLine(row));
        if (context.isCancelled())
            return cancelledError();
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, "png");
        writer.setText(u"Description"_s, black ? u"Lift plan. Black (index 1): end lifted. White: end down."_s
                                               : u"Lift plan. White (index 1): end lifted. Black: end down."_s);
        if (!writer.write(image))
            return exportWriteError();
        if (context.isCancelled())
            return cancelledError();
        const QByteArray& data = buffer.data();
        return sink(std::string_view(data.constData(), static_cast<std::size_t>(data.size()))) ? okStatus()
                                                                                               : Status(exportWriteError());
    }
};

QJsonObject placeToJson(const Rect& place)
{
    return {{u"end"_s, place.x + 1}, {u"pick"_s, place.y + 1}, {u"ends"_s, place.width}, {u"picks"_s, place.height}};
}

class DataSheetExporter final : public JacquardExporter {
public:
    std::string id() const override { return "sheet.json"; }
    std::string name() const override { return "Technical data sheet (JSON)"; }
    std::string description() const override
    {
        return "Everything known about the cloth except the lift plan itself, as UTF-8 JSON: densities, repeat, hooks, thread "
               "colours, weaves with their drafts, the weave of each colour, float lengths, the machine profile and the "
               "findings of the check. Ends and picks are counted from 1.";
    }
    std::string suffix() const override { return "json"; }
    Status write(const JacquardJob& job, const ParamSet&, const ByteSink& sink, const OperationContext&) const override
    {
        const TextileData& data = job.data;
        const double pixels = static_cast<double>(job.design.area());
        const auto weave = [&](const std::string& id) {
            const std::optional<Weave> draft = data.draftOf(id);
            return QJsonObject{{u"id"_s, text(id)},
                               {u"name"_s, text(data.weaveName(id))},
                               {u"draft"_s, draft ? QJsonValue(text(draft->toText())) : QJsonValue()}};
        };
        QJsonArray colors;
        for (std::size_t i = 0; i < data.assignments.size(); ++i) {
            colors.append(QJsonObject{{u"color"_s, text(toHex(data.assignments[i].color))},
                                      {u"share"_s, static_cast<double>(job.use.assigned[i]) / pixels},
                                      {u"weave"_s, weave(data.assignments[i].weave)}});
        }
        const auto threads = [](const std::vector<ThreadGroup>& sequence) {
            QJsonArray list;
            for (const ThreadGroup& group : sequence)
                list.append(QJsonObject{{u"color"_s, text(toHex(group.color))}, {u"count"_s, group.count}});
            return list;
        };
        const FloatAnalysis& floats = job.floats.summary;
        QJsonArray findings;
        for (const Finding& finding : job.findings) {
            const QString severity = finding.severity == Severity::Error ? u"error"_s
                : finding.severity == Severity::Warning                  ? u"warning"_s
                                                                         : u"info"_s;
            QJsonObject item{{u"severity"_s, severity}, {u"text"_s, text(describe(finding))}};
            if (finding.place)
                item.insert("place"_L1, placeToJson(*finding.place));
            findings.append(item);
        }
        const auto systems = [&](bool warp) {
            const SystemOrder& order = warp ? data.warpOrder : data.weftOrder;
            const double density = (warp ? data.endsPerCm : data.picksPerCm) / static_cast<double>(order.size());
            QJsonArray list;
            for (int i = 0; i < (warp ? data.warpSystems() : data.weftSystems()); ++i) {
                const ThreadSystem system = warp ? data.warpSystem(i) : data.weftSystem(i);
                list.append(QJsonObject{{u"name"_s, text(system.name)}, {u"threadsPerRound"_s, threadsOfSystem(order, i)},
                                        {u"perCm"_s, density * threadsOfSystem(order, i)}, {u"colors"_s, threads(system.colors)}});
            }
            return list;
        };
        const auto orderOf = [](const SystemOrder& order) {
            QJsonArray list;
            for (const int system : order)
                list.append(system + 1);
            return list;
        };
        const QJsonObject root{
            {u"format"_s, u"loompixel-weaving-sheet"_s},
            {u"version"_s, 1},
            {u"title"_s, text(job.title)},
            {u"design"_s, QJsonObject{{u"width"_s, job.design.width}, {u"height"_s, job.design.height}}},
            {u"repeat"_s, QJsonObject{{u"ends"_s, job.plan.ends()},
                                      {u"picks"_s, job.plan.picks()},
                                      {u"widthCm"_s, job.plan.ends() / data.endsPerCm},
                                      {u"heightCm"_s, job.plan.picks() / data.picksPerCm},
                                      {u"across"_s, data.repeatsAcross}}},
            {u"endsPerCm"_s, data.endsPerCm},
            {u"picksPerCm"_s, data.picksPerCm},
            {u"endsPerPixel"_s, data.endsPerPixel},
            {u"picksPerPixel"_s, data.picksPerPixel},
            {u"hooks"_s, data.hooks > 0 ? data.hooks : job.plan.ends()},
            {u"warp"_s, threads(data.warp)},
            {u"weft"_s, threads(data.weft)},
            {u"warpSystems"_s, systems(true)},
            {u"weftSystems"_s, systems(false)},
            {u"warpOrder"_s, orderOf(data.warpOrder)},
            {u"weftOrder"_s, orderOf(data.weftOrder)},
            {u"weaveOrigin"_s, data.origin == WeaveOrigin::Area ? u"area"_s : u"cloth"_s},
            {u"ground"_s, QJsonObject{{u"share"_s, static_cast<double>(job.use.transparent + job.use.unassigned) / pixels},
                                      {u"weave"_s, weave(data.groundWeave)}}},
            {u"colors"_s, colors},
            {u"floats"_s, QJsonObject{{u"warpFace"_s, floats.warpFace},
                                      {u"warpBack"_s, floats.warpBack},
                                      {u"weftFace"_s, floats.weftFace},
                                      {u"weftBack"_s, floats.weftBack},
                                      {u"unboundEnds"_s, floats.looseEnds},
                                      {u"unboundPicks"_s, floats.loosePicks},
                                      {u"warpShare"_s, floats.warpShare}}},
            {u"machine"_s, data.machine == MachineProfile{} ? QJsonValue() : QJsonValue(machineToJson(data.machine))},
            {u"findings"_s, findings},
        };
        return sink(QJsonDocument(root).toJson().toStdString()) ? okStatus() : Status(exportWriteError());
    }
};

} // namespace

void registerFileExporters(JacquardExporterRegistry& registry)
{
    registry.add(std::make_unique<PngExporter>());
    registry.add(std::make_unique<DataSheetExporter>());
}

Status exportJacquardFile(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings,
                          const QString& path, const OperationContext& context)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return Error{ErrorCode::WriteFailed, "The file cannot be written. Check the folder and its permissions."};
    const ByteSink sink = [&file](std::string_view bytes) {
        const auto size = static_cast<qint64>(bytes.size());
        return file.write(bytes.data(), size) == size;
    };
    const Status written = exportJacquard(exporter, job, settings, sink, context);
    if (!written)
        return written; // the temporary file goes with `file`
    if (!file.commit())
        return exportWriteError();
    return okStatus();
}

} // namespace loom
