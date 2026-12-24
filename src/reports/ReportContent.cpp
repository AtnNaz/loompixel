#include "reports/ReportContent.h"

#include "colorways/ColorIndexMap.h"
#include "colorways/Colorway.h"
#include "core/Parallel.h"
#include "rapport/Rapport.h"
#include "rendering/Compositor.h"
#include "reports/ReportText.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace loom::reports {
namespace {

using namespace Qt::StringLiterals;
using production::Quantity;
using production::ValueKind;

RapportSettings shownRepeat(RapportSettings settings, int columns, int rows)
{
    settings.preview = true;
    settings.repeatsX = columns;
    settings.repeatsY = rows;
    return settings;
}

/// Averages all columns and up to four rows for each pixel.
QImage renderOwnColors(const ReportContent& content, const Rect& area, QSize size, const OperationContext& context)
{
    QImage image(size, QImage::Format_RGBX8888);
    if (image.isNull())
        return {};
    const int perPixel = std::clamp(static_cast<int>(std::ceil(double(area.height) / size.height())), 1, 4);
    const std::vector<int> rows = evenSamples(area.height, size.height(), perPixel);
    uchar* const pixels = image.bits(); // detaches here, not in the threads
    const qsizetype stride = image.bytesPerLine();
    parallelFor(static_cast<std::size_t>(size.height()), [&](std::size_t y) {
        if (context.isCancelled())
            return;
        std::vector<Rgba8> line(static_cast<std::size_t>(area.width));
        std::vector<std::uint32_t> sums(static_cast<std::size_t>(size.width()) * 3);
        const auto columnStart = [&](int x) { return static_cast<int>(std::int64_t{x} * area.width / size.width()); };
        for (int sample = 0; sample < perPixel; ++sample) {
            const int row = area.y + rows[y * static_cast<std::size_t>(perPixel) + static_cast<std::size_t>(sample)];
            compositeStraight(content.state, {area.x, row, area.width, 1}, line.data(), area.width);
            for (int x = 0; x < size.width(); ++x) {
                std::uint32_t* sum = sums.data() + std::ptrdiff_t{x} * 3;
                for (int from = columnStart(x); from < columnStart(x + 1); ++from) {
                    const Rgba8 color = premultiplied(line[static_cast<std::size_t>(from)]);
                    const unsigned paper = 255u - color.a; // white
                    sum[0] += color.r + paper;
                    sum[1] += color.g + paper;
                    sum[2] += color.b + paper;
                }
            }
        }
        auto* out = reinterpret_cast<Rgba8*>(pixels + static_cast<qsizetype>(y) * stride);
        for (int x = 0; x < size.width(); ++x) {
            const auto count = static_cast<std::uint32_t>((columnStart(x + 1) - columnStart(x)) * perPixel);
            const std::uint32_t* sum = sums.data() + std::ptrdiff_t{x} * 3;
            const auto mean = [count](std::uint32_t total) { return static_cast<std::uint8_t>((total + count / 2) / count); };
            out[x] = {mean(sum[0]), mean(sum[1]), mean(sum[2]), 255};
        }
    });
    return context.isCancelled() ? QImage() : image;
}

/// Recolours only the colours that occur, not every pixel of every layer. In
/// bands, so that the samples need little memory.
QImage renderColorway(const ReportContent& content, const Rect& area, const Colorway& colorway, QSize size,
                      const OperationContext& context)
{
    QImage image(size, QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull())
        return {};
    const ColorMap map(colorway.mappings);
    const double reduction = std::max(double(area.width) / size.width(), double(area.height) / size.height());
    const int perPixel = reduction <= 1.0 ? 1 : std::clamp(static_cast<int>(std::ceil(reduction)), 2, 4);
    std::vector<int> columns = evenSamples(area.width, size.width(), perPixel);
    std::vector<int> rows = evenSamples(area.height, size.height(), perPixel);
    for (int& x : columns)
        x += area.x;
    for (int& y : rows)
        y += area.y;
    const int band = static_cast<int>(std::clamp<qint64>((qint64{4} << 20) / (qint64{size.width()} * perPixel * perPixel), 1, size.height()));
    for (int top = 0; top < size.height(); top += band) {
        if (context.isCancelled())
            return {};
        const int count = std::min(band, size.height() - top);
        const auto first = rows.begin() + std::ptrdiff_t{top} * perPixel;
        const ColorIndexMap samples(content.state, columns, std::vector<int>(first, first + std::ptrdiff_t{count} * perPixel));
        paintIndexMap(samples, samples.colors(map), perPixel, reinterpret_cast<Rgba8*>(image.scanLine(top)),
                      static_cast<std::ptrdiff_t>(image.bytesPerLine() / 4));
    }
    // Paper is white. Opaque pixels keep their exact value.
    for (int y = 0; y < size.height(); ++y) {
        auto* pixel = reinterpret_cast<Rgba8*>(image.scanLine(y));
        for (int x = 0; x < size.width(); ++x, ++pixel) {
            const int paper = 255 - pixel->a;
            const auto over = [paper](std::uint8_t channel) { return static_cast<std::uint8_t>(std::min(255, channel + paper)); };
            *pixel = {over(pixel->r), over(pixel->g), over(pixel->b), 255};
        }
    }
    image.reinterpretAsFormat(QImage::Format_RGBX8888);
    return image;
}

/// `size` is not larger than the area.
QImage renderDesign(const ReportContent& content, const Rect& area, std::uint64_t colorway, QSize size,
                    const OperationContext& context)
{
    const Colorway* chosen = colorway == 0 ? nullptr : findColorway(content.state, colorway);
    return chosen ? renderColorway(content, area, *chosen, size, context) : renderOwnColors(content, area, size, context);
}

QImage renderRepeated(const ReportContent& content, const PictureSource& source, QSize size, const OperationContext& context)
{
    // First one copy at the final resolution, then every pixel of the repeat
    // looks its place up in that copy.
    const Size design = content.state.size;
    const auto reduced = [](int length, int wanted, int whole) {
        return std::clamp(static_cast<int>(std::lround(double(length) * wanted / whole)), 1, length);
    };
    const QSize copySize(reduced(design.width, size.width(), source.area.width),
                         reduced(design.height, size.height(), source.area.height));
    const QImage copy = renderDesign(content, Rect::fromSize(design), source.colorway, copySize, context);
    QImage image(size, QImage::Format_RGBX8888);
    if (copy.isNull() || image.isNull())
        return {};
    const RapportLayout layout(content.state.rapport, design);
    const std::vector<int> columns = evenSamples(source.area.width, size.width(), 1);
    const std::vector<int> rows = evenSamples(source.area.height, size.height(), 1);
    for (int y = 0; y < size.height(); ++y) {
        if (context.isCancelled())
            return {};
        auto* out = reinterpret_cast<Rgba8*>(image.scanLine(y));
        for (int x = 0; x < size.width(); ++x) {
            const Point world{source.area.x + columns[static_cast<std::size_t>(x)],
                              source.area.y + rows[static_cast<std::size_t>(y)]};
            const Point pixel = layout.locate(world).pixel;
            const int column = static_cast<int>(qint64{pixel.x} * copySize.width() / design.width);
            const int row = static_cast<int>(qint64{pixel.y} * copySize.height() / design.height);
            out[x] = reinterpret_cast<const Rgba8*>(copy.constScanLine(row))[column];
        }
    }
    return image;
}

} // namespace

QString ReportContent::title() const
{
    const QString own = QString::fromStdString(state.metadata.title).simplified();
    return own.isEmpty() ? info.fileName : own;
}

QString ReportContent::date() const { return info.locale.toString(info.time.date(), QLocale::ShortFormat); }

QString ReportContent::kindText(ValueKind kind) const { return engineText(production::kindLabel(kind)); }

QString quantityText(const Quantity& quantity, const QLocale& locale)
{
    if (!quantity.available())
        return engineText(production::kindLabel(ValueKind::Unavailable));
    const double size = std::fabs(quantity.value);
    const int decimals = size == 0.0 ? 0 : size < 1.0 ? 4 : size < 100.0 ? 3 : size < 10000.0 ? 1 : 0;
    const QString text = locale.toString(quantity.value, 'f', decimals);
    return quantity.unit.empty() ? text : text + u' ' + engineText(quantity.unit);
}

QString ReportContent::yarnName(production::YarnId yarn) const
{
    if (yarn == production::kNoYarn)
        return reportText("No yarn");
    const production::Yarn* entry = data.findYarn(yarn);
    if (!entry)
        return reportText("Not assigned");
    const QString name = QString::fromStdString(entry->name).simplified();
    return name.isEmpty() ? reportText("Yarn %1").arg(entry->id) : name;
}

Result<ReportContentPtr> collectContent(DocumentState state, ReportInfo info, const OperationContext& context)
{
    Result<production::Measurement> design = production::measureDesign(state, context);
    if (!design)
        return design.error();
    auto content = std::make_shared<ReportContent>();
    content->design = std::move(design).value();
    if (Result<production::ProductionData> data = production::productionData(state))
        content->data = std::move(data).value();
    else
        content->dataProblem = engineText(data.error().message);
    content->production = production::analyzeProduction(content->design, content->data, info.locale.decimalPoint().toStdString());
    content->state = std::move(state);
    content->info = std::move(info);
    return ReportContentPtr(std::move(content));
}

Rect repeatArea(const ReportContent& content, int columns, int rows)
{
    return RapportLayout(shownRepeat(content.state.rapport, columns, rows), content.state.size).extent();
}

QImage renderPicture(const ReportContent& content, const PictureSource& source, QSize wanted, const OperationContext& context)
{
    if (source.area.isEmpty() || wanted.isEmpty())
        return {};
    const QSize size = wanted.boundedTo(QSize(source.area.width, source.area.height));
    return source.repeat ? renderRepeated(content, source, size, context)
                         : renderDesign(content, source.area, source.colorway, size, context);
}

QString formulaText(const std::string& formula)
{
    QString text = QString::fromStdString(formula);
    static const QRegularExpression sum(QStringLiteral("^sum of (\\d+) values"));
    if (const QRegularExpressionMatch match = sum.match(text); match.hasMatch())
        text.replace(0, match.capturedLength(), engineText("sum of %1 values").arg(match.captured(1)));
    // Longer phrases first, as some are part of others.
    const std::pair<const char*, QString> words[] = {
        {"no colour takes yarn", engineText("no colour takes yarn")},
        {"nothing uses it", engineText("nothing uses it")},
        {"1 tuft per pixel", engineText("1 tuft per pixel")},
        {"from the frames", engineText("from the frames")},
        {"dead tufts", engineText("dead tufts")},
        {"2 carpets", engineText("2 carpets")},
        {"tufts/m", engineText("tufts/m")},
        {"threads/cm", engineText("threads/cm")},
        {"no yarn", engineText("no yarn")},
        {"pieces", engineText("pieces")},
        {"per m²", engineText("per m²")},
    };
    for (const auto& [english, shown] : words)
        text.replace(QString::fromUtf8(english), shown);
    return text;
}

} // namespace loom::reports
