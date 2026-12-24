#include "reports/ReportTemplate.h"

#include "reports/ReportText.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPageSize>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

namespace loom::reports {
namespace {

using namespace Qt::StringLiterals;

constexpr int kVersion = 1;
constexpr qsizetype kMaxLine = 500; ///< characters in names, headings and headers

struct TypeInfo {
    BlockType type;
    const char* key;
    const char* name;
};
constexpr TypeInfo kTypes[] = {
    {BlockType::Title, "title", "Title"},
    {BlockType::DesignPreview, "design", "Design"},
    {BlockType::RepeatPreview, "repeat", "Repeat"},
    {BlockType::Palette, "palette", "Colour palette"},
    {BlockType::ColorStatistics, "statistics", "Colour statistics"},
    {BlockType::Colorways, "colorways", "Colourways"},
    {BlockType::Dimensions, "dimensions", "Physical dimensions"},
    {BlockType::TechnicalSpecification, "specification", "Technical specification"},
    {BlockType::YarnConsumption, "yarn", "Yarn consumption"},
    {BlockType::ProductionNotes, "notes", "Production notes"},
    {BlockType::Metadata, "metadata", "Project"},
    {BlockType::FreeText, "text", "Text"},
    {BlockType::PageBreak, "pageBreak", "Page break"},
};

struct Paper {
    const char* name;
    QPageSize::PageSizeId id;
    double width; ///< mm; QPageSize rounds some of them
    double height;
};
constexpr Paper kPapers[] = {
    {"A5", QPageSize::A5, 148.0, 210.0},        {"A4", QPageSize::A4, 210.0, 297.0},
    {"A3", QPageSize::A3, 297.0, 420.0},        {"A2", QPageSize::A2, 420.0, 594.0},
    {"A1", QPageSize::A1, 594.0, 841.0},        {"A0", QPageSize::A0, 841.0, 1189.0},
    {"Letter", QPageSize::Letter, 215.9, 279.4}, {"Legal", QPageSize::Legal, 215.9, 355.6},
    {"Tabloid", QPageSize::Tabloid, 279.4, 431.8},
};

const Paper* findPaper(const QString& name)
{
    const auto it = std::find_if(std::begin(kPapers), std::end(kPapers),
                                 [&name](const Paper& paper) { return name == QLatin1StringView(paper.name); });
    return it == std::end(kPapers) ? nullptr : it;
}

double within(double value, double low, double high) { return std::isfinite(value) ? std::clamp(value, low, high) : low; }

Error corrupt(const char* message) { return {ErrorCode::CorruptData, message}; }

ReportBlock block(BlockType type)
{
    ReportBlock result;
    result.type = type;
    return result;
}

} // namespace

const QList<BlockType>& allBlockTypes()
{
    static const QList<BlockType> kAll = [] {
        QList<BlockType> list;
        for (const TypeInfo& info : kTypes)
            list << info.type;
        return list;
    }();
    return kAll;
}

QString blockTypeName(BlockType type)
{
    for (const TypeInfo& info : kTypes) {
        if (info.type == type)
            return reportText(info.name);
    }
    return {};
}

bool blockUses(BlockType type, BlockOption option)
{
    switch (option) {
    case BlockOption::Text: return type == BlockType::Title || type == BlockType::FreeText;
    case BlockOption::Scale: return type == BlockType::DesignPreview;
    case BlockOption::Height: return type == BlockType::DesignPreview || type == BlockType::RepeatPreview;
    case BlockOption::Repeats: return type == BlockType::RepeatPreview;
    case BlockOption::Columns: return type == BlockType::Palette || type == BlockType::Colorways;
    case BlockOption::Rows: return type == BlockType::ColorStatistics;
    case BlockOption::Formulas: return type == BlockType::YarnConsumption;
    }
    return false;
}

QSizeF ReportTemplate::paperSize() const
{
    const Paper* paper = findPaper(pageSize);
    const QSizeF size = paper ? QSizeF(paper->width, paper->height) : customSize;
    return landscape ? size.transposed() : size;
}

QPageLayout ReportTemplate::pageLayout() const
{
    const Paper* paper = findPaper(pageSize);
    // Exact match: otherwise Qt replaces a custom size by a similar standard one.
    const QPageSize size = paper ? QPageSize(paper->id)
                                 : QPageSize(customSize, QPageSize::Millimeter, QString(), QPageSize::ExactMatch);
    return {size, landscape ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF()};
}

QStringList paperSizes()
{
    QStringList names;
    for (const Paper& paper : kPapers)
        names << QString::fromLatin1(paper.name);
    return names << u"Custom"_s;
}

ReportTemplate normalized(ReportTemplate report)
{
    report.name = report.name.simplified().left(100);
    if (!findPaper(report.pageSize) && report.pageSize != "Custom"_L1)
        report.pageSize = u"A4"_s;
    report.customSize = {within(report.customSize.width(), kMinPaperSide, kMaxPaperSide),
                         within(report.customSize.height(), kMinPaperSide, kMaxPaperSide)};
    const QSizeF paper = report.paperSize();
    const auto fit = [](double& first, double& second, double side) {
        first = within(first, 0.0, kMaxMargin);
        second = within(second, 0.0, kMaxMargin);
        if (const double room = side - kMinContentSide; first + second > room) {
            const double factor = room / (first + second);
            first *= factor;
            second *= factor;
        }
    };
    double left = report.margins.left();
    double right = report.margins.right();
    double top = report.margins.top();
    double bottom = report.margins.bottom();
    fit(left, right, paper.width());
    fit(top, bottom, paper.height());
    report.margins = {left, top, right, bottom};
    for (QString* line : {&report.header[0], &report.header[1], &report.header[2], &report.footer[0], &report.footer[1],
                          &report.footer[2]})
        *line = line->simplified().left(kMaxLine);
    if (report.blocks.size() > kMaxBlocks)
        report.blocks.resize(kMaxBlocks);
    for (ReportBlock& b : report.blocks) {
        b.heading = b.heading.simplified().left(kMaxLine);
        b.text = b.text.left(kMaxTemplateText);
        b.reduction = within(b.reduction, 0.1, 1000.0);
        b.overlap = within(b.overlap, 0.0, 30.0);
        b.height = within(b.height, 0.0, kMaxPaperSide);
        b.repeatsX = std::clamp(b.repeatsX, 1, 20);
        b.repeatsY = std::clamp(b.repeatsY, 1, 20);
        b.columns = std::clamp(b.columns, 1, 12);
        b.rows = std::clamp(b.rows, 1, 256);
    }
    return report;
}

QByteArray templateToJson(const ReportTemplate& report)
{
    QJsonArray blocks;
    for (const ReportBlock& b : report.blocks) {
        const auto info = std::find_if(std::begin(kTypes), std::end(kTypes),
                                       [&b](const TypeInfo& candidate) { return candidate.type == b.type; });
        blocks.append(QJsonObject{{u"type"_s, QString::fromLatin1(info->key)},
                                  {u"showHeading"_s, b.showHeading},
                                  {u"heading"_s, b.heading},
                                  {u"text"_s, b.text},
                                  {u"trueToScale"_s, b.trueToScale},
                                  {u"reduction"_s, b.reduction},
                                  {u"overlap"_s, b.overlap},
                                  {u"height"_s, b.height},
                                  {u"repeatsX"_s, b.repeatsX},
                                  {u"repeatsY"_s, b.repeatsY},
                                  {u"columns"_s, b.columns},
                                  {u"rows"_s, b.rows},
                                  {u"formulas"_s, b.formulas}});
    }
    const auto line = [](const QString (&parts)[3]) { return QJsonArray{parts[0], parts[1], parts[2]}; };
    return QJsonDocument(QJsonObject{{u"format"_s, u"loompixel-report"_s},
                                     {u"version"_s, kVersion},
                                     {u"name"_s, report.name},
                                     {u"pageSize"_s, report.pageSize},
                                     {u"customSize"_s, QJsonArray{report.customSize.width(), report.customSize.height()}},
                                     {u"landscape"_s, report.landscape},
                                     {u"margins"_s, QJsonArray{report.margins.left(), report.margins.top(),
                                                               report.margins.right(), report.margins.bottom()}},
                                     {u"header"_s, line(report.header)},
                                     {u"footer"_s, line(report.footer)},
                                     {u"blocks"_s, blocks}})
        .toJson();
}

Result<ReportTemplate> templateFromJson(const QByteArray& json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    if (root["format"_L1].toString() != "loompixel-report"_L1)
        return corrupt("This is not a report template.");
    if (root["version"_L1].toInt() > kVersion)
        return Error{ErrorCode::UnsupportedVersion, "The report template was written by a newer version of LoomPixel."};
    if (root["version"_L1].toInt() < 1)
        return corrupt("This is not a report template.");
    ReportTemplate report;
    report.name = root["name"_L1].toString();
    report.pageSize = root["pageSize"_L1].toString();
    const QJsonArray size = root["customSize"_L1].toArray();
    report.customSize = {size.at(0).toDouble(210.0), size.at(1).toDouble(297.0)};
    report.landscape = root["landscape"_L1].toBool();
    const QJsonArray margins = root["margins"_L1].toArray();
    report.margins = {margins.at(0).toDouble(15.0), margins.at(1).toDouble(15.0), margins.at(2).toDouble(15.0),
                      margins.at(3).toDouble(15.0)};
    const QJsonArray header = root["header"_L1].toArray();
    const QJsonArray footer = root["footer"_L1].toArray();
    for (int i = 0; i < 3; ++i) {
        report.header[i] = header.at(i).toString();
        report.footer[i] = footer.at(i).toString();
    }
    const QJsonArray blocks = root["blocks"_L1].toArray();
    for (const QJsonValue& value : blocks) {
        const QJsonObject object = value.toObject();
        const QString key = object["type"_L1].toString();
        const auto info = std::find_if(std::begin(kTypes), std::end(kTypes),
                                       [&key](const TypeInfo& candidate) { return key == QLatin1StringView(candidate.key); });
        if (info == std::end(kTypes) || report.blocks.size() == kMaxBlocks)
            continue;
        ReportBlock b = block(info->type);
        b.showHeading = object["showHeading"_L1].toBool(b.showHeading);
        b.heading = object["heading"_L1].toString();
        b.text = object["text"_L1].toString();
        b.trueToScale = object["trueToScale"_L1].toBool(b.trueToScale);
        b.reduction = object["reduction"_L1].toDouble(b.reduction);
        b.overlap = object["overlap"_L1].toDouble(b.overlap);
        b.height = object["height"_L1].toDouble(b.height);
        b.repeatsX = object["repeatsX"_L1].toInt(b.repeatsX);
        b.repeatsY = object["repeatsY"_L1].toInt(b.repeatsY);
        b.columns = object["columns"_L1].toInt(b.columns);
        b.rows = object["rows"_L1].toInt(b.rows);
        b.formulas = object["formulas"_L1].toBool(b.formulas);
        report.blocks << b;
    }
    report = normalized(std::move(report));
    if (report.name.isEmpty())
        return corrupt("The report template has no name.");
    return report;
}

QList<ReportTemplate> builtInTemplates()
{
    const auto create = [](const char* name, const QList<BlockType>& types) {
        ReportTemplate report;
        report.name = reportText(name);
        report.header[0] = u"{title}"_s;
        report.header[2] = u"{date}"_s;
        report.footer[0] = u"{author}"_s;
        report.footer[2] = reportText("Page {page} of {pages}");
        for (const BlockType type : types)
            report.blocks << block(type);
        return report;
    };
    using enum BlockType;
    ReportTemplate production = create("Production sheet", {Title, DesignPreview, Dimensions, TechnicalSpecification,
                                                            YarnConsumption, ColorStatistics, ProductionNotes, Metadata});
    production.blocks[1].height = 120.0;
    ReportTemplate colors = create("Colour card", {Title, DesignPreview, Palette, ColorStatistics, Colorways});
    colors.blocks[1].height = 90.0;
    colors.blocks[4].columns = 3;
    ReportTemplate presentation = create("Presentation", {Title, DesignPreview, PageBreak, RepeatPreview, PageBreak, Colorways});
    presentation.landscape = true;
    presentation.blocks[5].columns = 3;
    ReportTemplate fullSize = create("Full-size print", {DesignPreview});
    fullSize.margins = {10.0, 10.0, 10.0, 10.0};
    fullSize.blocks[0].trueToScale = true;
    fullSize.blocks[0].showHeading = false;
    return {production, colors, presentation, fullSize};
}

} // namespace loom::reports
