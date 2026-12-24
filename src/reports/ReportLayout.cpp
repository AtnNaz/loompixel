#include "reports/ReportLayout.h"

#include "colorways/Colorway.h"
#include "core/Units.h"
#include "reports/ReportText.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QPen>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace loom::reports {
namespace {

using namespace Qt::StringLiterals;
using production::DensityUnit;
using production::ProductionData;
using production::ProductionResult;
using production::Quantity;
using production::ValueKind;

constexpr double kBody = 9.0; // points
constexpr double kSmall = 7.5;
constexpr double kHeading = 13.0;
constexpr double kTitle = 22.0;
const QColor kGrey(0x60, 0x60, 0x60);
const QColor kRule(0xB0, 0xB0, 0xB0);

/// The same font on screen, printer and in the PDF. Its size is given in dots,
/// so its measures do not depend on any screen.
QFont fontFor(double points, bool bold)
{
    QFont font;
    font.setFamilies({u"Arial"_s, u"Liberation Sans"_s, u"Helvetica"_s, u"DejaVu Sans"_s});
    font.setPixelSize(std::max(1, static_cast<int>(std::lround(points * kDotsPerInch / 72.0))));
    font.setBold(bold);
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

QColor toQColor(Rgba8 color) { return {color.r, color.g, color.b}; }

struct Column {
    QString title;
    double weight = 1.0;
    bool right = false; ///< numbers
};
struct Cell {
    QString text;
    std::optional<Rgba8> swatch = std::nullopt;
    bool bold = false;
};
using Row = QList<Cell>;

class Layouter {
public:
    Layouter(const ReportTemplate& report, ReportContentPtr content, const OperationContext& context)
        : m_report(report), m_content(std::move(content)), m_c(*m_content), m_context(context)
    {
    }

    Result<ReportDocument> run()
    {
        m_document.title = m_c.title();
        m_document.author = m_c.author();
        m_document.paper = m_report.paperSize();
        m_document.pageLayout = m_report.pageLayout();
        m_document.content = m_content;

        const QSizeF paper = m_document.paper;
        const QMarginsF margins = m_report.margins;
        const QRectF inside(dotsFromMm(margins.left()), dotsFromMm(margins.top()),
                            dotsFromMm(paper.width() - margins.left() - margins.right()),
                            dotsFromMm(paper.height() - margins.top() - margins.bottom()));
        const double line = lineHeight(kSmall) + mm(3.0);
        m_area = inside.adjusted(0.0, hasText(m_report.header) ? line : 0.0, 0.0, hasText(m_report.footer) ? -line : 0.0);
        newPage();
        for (const ReportBlock& block : m_report.blocks) {
            if (!m_error)
                add(block);
        }
        if (m_error)
            return *m_error;
        if (page().isEmpty() && m_document.pages.size() > 1)
            m_document.pages.removeLast();
        for (qsizetype i = 0; i < m_document.pages.size(); ++i) {
            headerLine(m_document.pages[i], m_report.header, inside.top() + ascent(kSmall), inside, i);
            headerLine(m_document.pages[i], m_report.footer, inside.bottom() - lineHeight(kSmall) + ascent(kSmall), inside, i);
        }
        return std::move(m_document);
    }

private:
    static double mm(double value) { return dotsFromMm(value); }
    static bool hasText(const QString (&parts)[3]) { return !parts[0].isEmpty() || !parts[1].isEmpty() || !parts[2].isEmpty(); }

    // ------------------------------------------------------------------ text

    const QFontMetricsF& metrics(double points, bool bold = false)
    {
        const int key = static_cast<int>(points * 100.0) * 2 + (bold ? 1 : 0);
        const auto it = m_metrics.constFind(key);
        return it != m_metrics.constEnd() ? it.value() : m_metrics.insert(key, QFontMetricsF(fontFor(points, bold))).value();
    }
    double ascent(double points, bool bold = false) { return metrics(points, bold).ascent(); }
    double lineHeight(double points, bool bold = false)
    {
        const QFontMetricsF& m = metrics(points, bold);
        return (m.ascent() + m.descent()) * 1.12;
    }

    static QStringList wrapped(const QString& text, double points, bool bold, double width)
    {
        QStringList lines;
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        const QFont font = fontFor(points, bold);
        QString normalizedText = text;
        normalizedText.replace(u"\r\n"_s, u"\n"_s).replace(u'\r', u'\n').replace(u'\t', u"    "_s);
        for (const QString& paragraph : normalizedText.split(u'\n')) {
            QTextLayout layout(paragraph, font);
            layout.setTextOption(option);
            layout.beginLayout();
            bool any = false;
            for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
                line.setLineWidth(std::max(width, 1.0));
                QString part = paragraph.mid(line.textStart(), line.textLength());
                while (part.endsWith(u' '))
                    part.chop(1);
                lines << part;
                any = true;
            }
            layout.endLayout();
            if (!any)
                lines << QString();
        }
        return lines;
    }

    /// {page} and {pages} stay when the number of pages is not known yet.
    QString expanded(QString text, qsizetype pageIndex = -1) const
    {
        // In one pass, so that a title containing "{date}" stays as it is.
        const auto value = [&](QStringView name) -> std::optional<QString> {
            if (name == "title"_L1) return m_c.title();
            if (name == "author"_L1) return m_c.author();
            if (name == "date"_L1) return m_c.date();
            if (name == "file"_L1) return m_c.info.fileName;
            if (name == "page"_L1 && pageIndex >= 0) return QString::number(pageIndex + 1);
            if (name == "pages"_L1 && pageIndex >= 0) return QString::number(m_document.pages.size());
            return std::nullopt;
        };
        QString result;
        qsizetype from = 0;
        for (qsizetype open = text.indexOf(u'{'); open >= 0; open = text.indexOf(u'{', open + 1)) {
            const qsizetype close = text.indexOf(u'}', open);
            if (close < 0)
                break;
            if (const std::optional<QString> replacement = value(QStringView(text).mid(open + 1, close - open - 1))) {
                result += QStringView(text).mid(from, open - from);
                result += *replacement;
                from = close + 1;
                open = close;
            }
        }
        result += QStringView(text).mid(from); // "+" needs Qt 6.9
        return result;
    }

    void headerLine(ReportPage& target, const QString (&parts)[3], double baseline, const QRectF& inside, qsizetype index)
    {
        QString texts[3];
        double used = 0.0;
        for (int i = 0; i < 3; ++i) {
            texts[i] = expanded(parts[i], index).simplified();
            used += texts[i].isEmpty() ? 0.0 : 1.0;
        }
        const double room = inside.width() / std::max(1.0, used) - (used > 1.0 ? mm(2.0) : 0.0);
        for (int i = 0; i < 3; ++i) {
            if (texts[i].isEmpty())
                continue;
            const QString text = metrics(kSmall).elidedText(texts[i], Qt::ElideRight, room);
            const double width = metrics(kSmall).horizontalAdvance(text);
            const double x = i == 0 ? inside.left() : i == 1 ? inside.center().x() - width / 2.0 : inside.right() - width;
            target.lines << TextLine{{x, baseline}, text, kSmall, false, kGrey};
        }
    }

    // ----------------------------------------------------------------- pages

    ReportPage& page() { return m_document.pages.last(); }
    double left() const { return m_area.left(); }
    double width() const { return m_area.width(); }
    double remaining() const { return m_area.bottom() - m_y; }

    void newPage()
    {
        if (m_context.isCancelled())
            m_error = cancelledError();
        else if (m_document.pages.size() >= kMaxPages)
            tooLong();
        // After an error the last page is written over until everything ends.
        if (m_error && !m_document.pages.isEmpty())
            m_document.pages.last() = ReportPage();
        else
            m_document.pages.append(ReportPage());
        m_y = m_area.top();
    }
    void tooLong()
    {
        if (!m_error)
            m_error = Error{ErrorCode::LimitExceeded, "The report would have more than 1000 pages. Choose a smaller scale, "
                                                      "larger paper or fewer contents."};
    }
    [[nodiscard]] bool atTop() const { return m_y <= m_area.top(); }
    /// Starts a new page unless this much fits, or a new page would not help.
    void ensure(double height)
    {
        if (height > remaining() && !atTop())
            newPage();
    }
    void gap(double height)
    {
        if (!atTop())
            m_y += height;
    }

    void line(const QString& text, double x, double points, bool bold = false, const QColor& color = Qt::black)
    {
        page().lines << TextLine{{x, m_y + ascent(points, bold)}, text, points, bold, color};
    }

    void paragraph(const QString& text, double points = kBody, const QColor& color = Qt::black, bool bold = false, double indent = 0.0)
    {
        const double height = lineHeight(points, bold);
        for (const QString& part : wrapped(text, points, bold, width() - indent)) {
            ensure(height);
            if (!part.isEmpty())
                line(part, left() + indent, points, bold, color);
            m_y += height;
        }
    }

    /// Keeps `following` dots of the content on the page of the heading.
    void heading(const ReportBlock& block, double following)
    {
        if (!block.showHeading)
            return;
        const QString text = block.heading.isEmpty() ? blockTypeName(block.type) : expanded(block.heading);
        const QStringList lines = wrapped(text, kHeading, true, width());
        const double height = lineHeight(kHeading, true) * double(lines.size()) + mm(3.0);
        ensure(height + std::min(following, m_area.height() - height));
        for (const QString& part : lines) {
            line(part, left(), kHeading, true);
            m_y += lineHeight(kHeading, true);
        }
        page().strokes << Stroke{{left(), m_y + mm(0.5), left() + width(), m_y + mm(0.5)}, kRule};
        m_y += mm(3.0);
    }
    void subheading(const QString& text)
    {
        gap(mm(3.0));
        ensure(lineHeight(kBody, true) + mm(1.0) + 3.0 * (lineHeight(kBody) + mm(1.6)));
        line(text, left(), kBody, true);
        m_y += lineHeight(kBody, true) + mm(1.0);
    }

    // ---------------------------------------------------------------- tables

    void table(const QList<Column>& columns, const QList<Row>& rows)
    {
        const double padding = mm(1.0);
        const double beforeNext = mm(3.0); // numbers end this far from the next column
        const double height = lineHeight(kBody);
        double weights = 0.0;
        for (const Column& column : columns)
            weights += column.weight;
        QList<double> edges{left()};
        for (const Column& column : columns)
            edges << edges.last() + width() * column.weight / weights;
        const double swatch = height * 0.8;
        const auto rightOf = [&](qsizetype i) { return columns[i].right && i + 1 < columns.size() ? beforeNext : padding; };
        const auto split = [&](const Row& cells, bool bold) {
            QList<QStringList> lines;
            for (qsizetype i = 0; i < columns.size(); ++i) {
                const double taken = padding + rightOf(i) + (cells[i].swatch ? swatch + padding : 0.0);
                lines << wrapped(cells[i].text, kBody, bold || cells[i].bold, edges[i + 1] - edges[i] - taken);
            }
            return lines;
        };
        const auto countLines = [](const QList<QStringList>& lines) {
            qsizetype most = 1;
            for (const QStringList& cell : lines)
                most = std::max(most, cell.size());
            return most;
        };
        /// Lines [from, from + count) of a row at the current position.
        const auto place = [&](const Row& cells, const QList<QStringList>& lines, qsizetype from, qsizetype count, bool bold) {
            for (qsizetype i = 0; i < columns.size(); ++i) {
                double x = edges[i] + padding;
                if (cells[i].swatch && from == 0) {
                    const QRectF box(x, m_y + padding + (height - swatch) / 2.0, swatch, swatch);
                    page().boxes << Box{box, toQColor(*cells[i].swatch), kGrey};
                }
                x += cells[i].swatch ? swatch + padding : 0.0;
                const bool strong = bold || cells[i].bold;
                for (qsizetype n = 0; n < count && from + n < lines[i].size(); ++n) {
                    const QString& text = lines[i][from + n];
                    if (text.isEmpty())
                        continue;
                    const double start = columns[i].right
                        ? edges[i + 1] - rightOf(i) - metrics(kBody, strong).horizontalAdvance(text)
                        : x;
                    page().lines << TextLine{{start, m_y + padding + double(n) * height + ascent(kBody)}, text, kBody, strong};
                }
            }
            m_y += 2.0 * padding + double(count) * height;
            page().strokes << Stroke{{left(), m_y, left() + width(), m_y}, kRule};
        };

        Row titles;
        for (const Column& column : columns)
            titles << Cell{column.title};
        const QList<QStringList> titleLines = split(titles, true);
        const qsizetype titleCount = countLines(titleLines);
        const double titleHeight = 2.0 * padding + double(titleCount) * height;
        const auto header = [&] {
            page().boxes << Box{{left(), m_y, width(), titleHeight}, QColor(0xEC, 0xEC, 0xEC), QColor()};
            place(titles, titleLines, 0, titleCount, true);
        };
        ensure(titleHeight + 2.0 * padding + height);
        header();
        for (const Row& cells : rows) {
            const QList<QStringList> lines = split(cells, false);
            const qsizetype count = countLines(lines);
            const double fullPage = m_area.height() - titleHeight;
            const double needed = 2.0 * padding + double(count) * height;
            if (needed > remaining() && (needed <= fullPage || remaining() < 2.0 * padding + 3.0 * height) && !atTop()) {
                newPage();
                header();
            }
            // Only a row taller than a whole page is divided.
            for (qsizetype from = 0; from < count;) {
                const auto fits = std::max<qsizetype>(1, static_cast<qsizetype>(std::floor((remaining() - 2.0 * padding) / height)));
                const qsizetype now = std::min(fits, count - from);
                place(cells, lines, from, now, false);
                from += now;
                if (from < count) {
                    newPage();
                    header();
                }
            }
        }
    }

    // --------------------------------------------------------------- pictures

    [[nodiscard]] double dotsPerPixelX() const { return kDotsPerInch / m_c.state.properties.pixelsPerInchX; }
    [[nodiscard]] double dotsPerPixelY() const { return kDotsPerInch / m_c.state.properties.pixelsPerInchY; }

    void picture(const PictureSource& source, const QRectF& target)
    {
        page().pictures << Picture{source, target, target};
        page().boxes << Box{target, QColor(), kRule};
    }

    [[nodiscard]] QString lengthText(double pixels, double density) const
    {
        const LengthUnit unit = m_c.state.properties.unit;
        const std::string_view symbol = unitSymbol(unit);
        return m_c.number(pixelsToLength(pixels, density, unit), unit == LengthUnit::Meter ? 3 : 1) + u' '
            + QString::fromUtf8(symbol.data(), static_cast<qsizetype>(symbol.size()));
    }
    [[nodiscard]] QString sizeText(Size pixels) const
    {
        const DesignProperties& p = m_c.state.properties;
        return reportText("%1 × %2").arg(lengthText(pixels.width, p.pixelsPerInchX), lengthText(pixels.height, p.pixelsPerInchY));
    }
    /// `reduction` is how many times smaller than in reality the picture is.
    [[nodiscard]] QString scaleText(double reduction) const
    {
        const auto shown = [this](double value) {
            return std::fabs(value - std::round(value)) < 0.005 ? m_c.number(value, 0) : m_c.number(value, 2);
        };
        return reportText("Scale %1").arg(reduction >= 1.0 ? u"1:"_s + shown(reduction) : shown(1.0 / reduction) + u":1"_s);
    }

    void fittedPicture(const ReportBlock& block, const PictureSource& source, const QString& caption)
    {
        const double realWidth = source.area.width * dotsPerPixelX();
        const double realHeight = source.area.height * dotsPerPixelY();
        const double captionHeight = mm(1.0) + lineHeight(kSmall);
        const double headingHeight = block.showHeading ? lineHeight(kHeading, true) + mm(3.0) : 0.0;
        const double wanted = block.height > 0.0 ? mm(block.height) : m_area.height();
        const auto sizeFor = [&](double room) {
            const double scale = std::min({width() / realWidth, wanted / realHeight, room / realHeight});
            return QSizeF(realWidth * scale, realHeight * scale);
        };
        const double fullRoom = m_area.height() - headingHeight - captionHeight;
        const QSizeF best = sizeFor(fullRoom);
        // Without a fixed height a picture may shrink to the rest of the page,
        // but not to a stamp.
        const double least = block.height > 0.0 ? best.height() : std::min(best.height(), m_area.height() * 0.35);
        heading(block, least + captionHeight);
        ensure(least + captionHeight);
        const QSizeF size = sizeFor(std::max(remaining() - captionHeight, 1.0));
        picture(source, QRectF(QPointF(left(), m_y), size));
        m_y += size.height() + mm(1.0);
        line(caption + u"   "_s + scaleText(realWidth / size.width()), left(), kSmall, false, kGrey);
        m_y += lineHeight(kSmall);
    }

    void designAtScale(const ReportBlock& block)
    {
        const Size design = m_c.state.size;
        const QSizeF size(design.width * dotsPerPixelX() / block.reduction, design.height * dotsPerPixelY() / block.reduction);
        const PictureSource source{Rect::fromSize(design)};
        const QString caption = sizeText(design) + u"   "_s + scaleText(block.reduction);
        const double captionHeight = mm(1.0) + lineHeight(kSmall);
        const double headingHeight = block.showHeading ? lineHeight(kHeading, true) + mm(3.0) : 0.0;
        if (size.width() <= width() && size.height() + captionHeight + headingHeight <= m_area.height()) {
            heading(block, size.height() + captionHeight);
            ensure(size.height() + captionHeight);
            picture(source, QRectF(QPointF(left(), m_y), size));
            m_y += size.height() + mm(1.0);
            line(caption, left(), kSmall, false, kGrey);
            m_y += lineHeight(kSmall);
            return;
        }

        // Sheets to be cut and joined. Cut marks need a free edge around them.
        const double edge = mm(6.0);
        const QRectF sheet = m_area.adjusted(edge, lineHeight(kSmall) + edge, -edge, -edge);
        const double overlap = std::min(mm(block.overlap), std::min(sheet.width(), sheet.height()) / 2.0);
        const QSizeF step(sheet.width() - overlap, sheet.height() - overlap);
        const auto count = [overlap](double whole, double room, double advance) {
            // The tolerance keeps rounding errors from adding an empty sheet.
            return whole <= room ? 1.0 : std::ceil((whole - overlap) / advance - 1e-6);
        };
        const double columns = count(size.width(), sheet.width(), step.width());
        const double rows = count(size.height(), sheet.height(), step.height());
        if (columns * rows > double(kMaxPages))
            return tooLong();
        if (!page().isEmpty())
            newPage();
        const QString name = block.showHeading && !block.heading.isEmpty() ? expanded(block.heading) : m_c.title();
        for (int row = 0; row < static_cast<int>(rows); ++row) {
            for (int column = 0; column < static_cast<int>(columns); ++column) {
                if (row + column > 0)
                    newPage();
                line(metrics(kSmall).elidedText(
                         reportText("Sheet %1 of %2 (column %3, row %4)   %5   %6")
                             .arg(QString::number(row * static_cast<int>(columns) + column + 1),
                                  QString::number(static_cast<int>(columns * rows)), QString::number(column + 1),
                                  QString::number(row + 1), scaleText(block.reduction), name),
                         Qt::ElideRight, width()),
                     left(), kSmall, false, kGrey);
                const QPointF shift(column * step.width(), row * step.height());
                const QRectF whole(sheet.topLeft() - shift, size);
                page().pictures << Picture{source, whole, whole.intersected(sheet)};
                cutMarks(QRectF(sheet.topLeft(), QSizeF(std::min(size.width() - shift.x(), column + 1 < columns ? step.width() : sheet.width()),
                                                        std::min(size.height() - shift.y(), row + 1 < rows ? step.height() : sheet.height()))),
                         whole.intersected(sheet));
            }
        }
        m_y = m_area.bottom(); // what follows starts on a new page
    }

    /// Marks along the lines of `cut`, all outside the printed area.
    void cutMarks(const QRectF& cut, const QRectF& printed)
    {
        const double inner = mm(1.0);
        const double outer = mm(5.0);
        for (const double x : {cut.left(), cut.right()}) {
            page().strokes << Stroke{{x, printed.top() - outer, x, printed.top() - inner}}
                           << Stroke{{x, printed.bottom() + inner, x, printed.bottom() + outer}};
        }
        for (const double y : {cut.top(), cut.bottom()}) {
            page().strokes << Stroke{{printed.left() - outer, y, printed.left() - inner, y}}
                           << Stroke{{printed.right() + inner, y, printed.right() + outer, y}};
        }
    }

    // ---------------------------------------------------------------- blocks

    void add(const ReportBlock& block)
    {
        if (block.type == BlockType::PageBreak) {
            if (!page().isEmpty())
                newPage();
            return;
        }
        gap(mm(6.0));
        const double someLines = 3.0 * (lineHeight(kBody) + mm(2.0));
        switch (block.type) {
        case BlockType::Title: title(block); break;
        case BlockType::DesignPreview:
            if (block.trueToScale)
                designAtScale(block);
            else
                fittedPicture(block, {Rect::fromSize(m_c.state.size)}, sizeText(m_c.state.size));
            break;
        case BlockType::RepeatPreview: {
            const Rect area = repeatArea(m_c, block.repeatsX, block.repeatsY);
            fittedPicture(block, {area, 0, true},
                          reportText("%1 × %2 repeats").arg(block.repeatsX).arg(block.repeatsY) + u"   "_s + sizeText(area.size()));
            break;
        }
        case BlockType::Palette: paletteSheet(block); break;
        case BlockType::ColorStatistics:
            heading(block, someLines);
            statistics(block);
            break;
        case BlockType::Colorways: colorways(block); break;
        case BlockType::Dimensions:
            heading(block, someLines);
            dimensions();
            break;
        case BlockType::TechnicalSpecification:
            heading(block, someLines);
            specification();
            break;
        case BlockType::YarnConsumption:
            heading(block, someLines);
            yarnConsumption(block);
            break;
        case BlockType::ProductionNotes: {
            heading(block, someLines);
            const QString notes = QString::fromStdString(m_c.data.notes).trimmed();
            notes.isEmpty() ? paragraph(reportText("No production notes were entered."), kBody, kGrey) : paragraph(notes);
            break;
        }
        case BlockType::Metadata:
            heading(block, someLines);
            metadata();
            break;
        case BlockType::FreeText:
            if (!block.heading.isEmpty())
                heading(block, someLines);
            paragraph(expanded(block.text));
            break;
        case BlockType::PageBreak: break;
        }
    }

    void title(const ReportBlock& block)
    {
        const QString text = block.heading.isEmpty() ? m_c.title() : expanded(block.heading);
        if (block.showHeading)
            paragraph(text, kTitle, Qt::black, true);
        const QString below = block.text.isEmpty() ? m_c.author() : expanded(block.text);
        if (!below.isEmpty())
            paragraph(below, 11.0, kGrey);
    }

    /// Lays out `count` equal cells of a grid, row by row.
    void grid(const ReportBlock& block, qsizetype count, double cellHeight, const std::function<void(qsizetype, QRectF)>& draw)
    {
        const double space = mm(3.0);
        const double cellWidth = (width() - space * (block.columns - 1)) / block.columns;
        for (qsizetype i = 0; i < count; ++i) {
            const auto column = static_cast<int>(i % block.columns);
            if (column == 0)
                ensure(cellHeight);
            draw(i, QRectF(left() + column * (cellWidth + space), m_y, cellWidth, cellHeight));
            if (column == block.columns - 1 || i == count - 1)
                m_y += cellHeight + space;
        }
        m_y -= count > 0 ? space : 0.0;
    }
    void cellText(const QString& text, const QRectF& cell, double below, const QColor& color = Qt::black)
    {
        const QString shown = metrics(kSmall).elidedText(text.simplified(), Qt::ElideRight, cell.width());
        if (!shown.isEmpty())
            page().lines << TextLine{{cell.left(), cell.top() + below + ascent(kSmall)}, shown, kSmall, false, color};
    }

    void paletteSheet(const ReportBlock& block)
    {
        std::vector<PaletteEntry> entries = m_c.state.palette.entries;
        if (entries.empty()) {
            for (const production::MeasuredColor& color : m_c.design.colors)
                entries.push_back({color.color, color.name});
        }
        const double swatch = mm(12.0);
        const double height = swatch + mm(1.0) + 3.0 * lineHeight(kSmall);
        heading(block, height);
        if (entries.empty())
            paragraph(reportText("The design has no colours."), kBody, kGrey);
        grid(block, static_cast<qsizetype>(entries.size()), height, [&](qsizetype i, QRectF cell) {
            const PaletteEntry& entry = entries[static_cast<std::size_t>(i)];
            page().boxes << Box{{cell.topLeft(), QSizeF(cell.width(), swatch)}, toQColor(entry.color), kGrey};
            double y = swatch + mm(1.0);
            cellText(QString::fromStdString(toHex(entry.color)), cell, y);
            cellText(QString::fromStdString(entry.name), cell, y += lineHeight(kSmall));
            if (const std::optional<production::YarnId> yarn = m_c.data.yarnFor(entry.color))
                cellText(m_c.yarnName(*yarn), cell, y + lineHeight(kSmall), kGrey);
        });
    }

    void colorways(const ReportBlock& block)
    {
        const std::vector<Colorway>& all = m_c.state.colorways;
        const double space = mm(3.0);
        const double cellWidth = (width() - space * (block.columns - 1)) / block.columns;
        const double aspect = m_c.state.size.height * dotsPerPixelY() / (m_c.state.size.width * dotsPerPixelX());
        const double caption = mm(1.0) + lineHeight(kSmall);
        const double headingHeight = block.showHeading ? lineHeight(kHeading, true) + mm(3.0) : 0.0;
        const double pictureHeight = std::min(cellWidth * aspect, m_area.height() - headingHeight - caption);
        const double pictureWidth = pictureHeight / aspect;
        heading(block, all.empty() ? lineHeight(kBody) : pictureHeight + caption);
        if (all.empty()) {
            paragraph(reportText("The design has no colourways."), kBody, kGrey);
            return;
        }
        grid(block, static_cast<qsizetype>(all.size()) + 1, pictureHeight + caption, [&](qsizetype i, QRectF cell) {
            const Colorway* colorway = i == 0 ? nullptr : &all[static_cast<std::size_t>(i - 1)];
            picture({Rect::fromSize(m_c.state.size), colorway ? colorway->id : 0},
                    QRectF(cell.topLeft(), QSizeF(pictureWidth, pictureHeight)));
            cellText(colorway ? QString::fromStdString(colorway->name) : reportText("Original"), cell, pictureHeight + mm(1.0));
        });
    }

    void statistics(const ReportBlock& block)
    {
        const LengthUnit unit = m_c.state.properties.unit;
        const double perSquareMetre = std::pow(1000.0 / millimetersPerUnit(unit), 2.0);
        const std::string_view symbol = unitSymbol(unit);
        const QString area = QString::fromUtf8(symbol.data(), static_cast<qsizetype>(symbol.size())) + QChar(0x00B2);
        const int decimals = unit == LengthUnit::Meter ? 4 : 1;
        const double total = double(m_c.design.totalPixels());
        QList<Row> rows;
        const auto add = [&](Cell color, const QString& name, std::uint64_t pixels) {
            const double share = total > 0.0 ? double(pixels) / total : 0.0;
            rows << Row{std::move(color), Cell{name}, Cell{m_c.info.locale.toString(static_cast<qulonglong>(pixels))},
                        Cell{m_c.number(share * 100.0, 2) + u" %"_s},
                        Cell{m_c.number(m_c.production.area.value * share * perSquareMetre, decimals)}};
        };
        std::uint64_t listed = 0;
        const std::size_t count = std::min(m_c.design.colors.size(), static_cast<std::size_t>(block.rows));
        for (std::size_t i = 0; i < count; ++i) {
            const production::MeasuredColor& color = m_c.design.colors[i];
            listed += color.pixels;
            add({QString::fromStdString(toHex(color.color)), color.color}, QString::fromStdString(color.name), color.pixels);
        }
        if (m_c.design.distinctColors > count)
            add({reportText("%1 more colours").arg(m_c.design.distinctColors - count)}, {},
                m_c.design.totalPixels() - m_c.design.transparent - listed);
        if (m_c.design.transparent > 0)
            add({reportText("Empty")}, {}, m_c.design.transparent);
        add({reportText("Total"), std::nullopt, true}, {}, m_c.design.totalPixels());
        table({{reportText("Colour"), 2.2}, {reportText("Name"), 2.4}, {reportText("Pixels"), 1.6, true},
               {reportText("Share"), 1.3, true}, {reportText("Area") + u" ("_s + area + u")"_s, 1.6, true}},
              rows);
    }

    void pairs(const QList<std::pair<QString, QString>>& values)
    {
        QList<Row> rows;
        for (const auto& [name, value] : values)
            rows << Row{Cell{name}, Cell{value}};
        table({{reportText("Property"), 1.0}, {reportText("Value"), 2.0}}, rows);
    }

    void dimensions()
    {
        const DesignProperties& p = m_c.state.properties;
        const Size size = m_c.state.size;
        const bool inches = p.unit == LengthUnit::Inch;
        const auto density = [&](double perInch) {
            return m_c.number(inches ? perInch : perInch / 2.54, 2) + (inches ? u" px/in"_s : u" px/cm"_s);
        };
        const auto shift = [&](double pixels, double perInch) {
            return reportText("%1 px (%2)").arg(QString::number(pixels), lengthText(pixels, perInch));
        };
        const RapportSettings& r = m_c.state.rapport;
        QString repeat;
        switch (r.shiftMode) {
        case RapportShift::None: repeat = reportText("Straight"); break;
        case RapportShift::HalfDrop: repeat = reportText("Half-drop"); break;
        case RapportShift::Brick: repeat = reportText("Brick"); break;
        case RapportShift::Columns: repeat = reportText("Columns shifted by %1").arg(shift(r.shift, p.pixelsPerInchY)); break;
        case RapportShift::Rows: repeat = reportText("Rows shifted by %1").arg(shift(r.shift, p.pixelsPerInchX)); break;
        }
        if (r.mirrorX)
            repeat += u", "_s + reportText("mirrored left to right");
        if (r.mirrorY)
            repeat += u", "_s + reportText("mirrored top to bottom");
        pairs({{reportText("Width"), lengthText(size.width, p.pixelsPerInchX)},
               {reportText("Height"), lengthText(size.height, p.pixelsPerInchY)},
               {reportText("Area"), m_c.number(m_c.production.area.value, 4) + u" m²"_s},
               {reportText("Pixels"), reportText("%1 × %2").arg(size.width).arg(size.height)},
               {reportText("Density"), reportText("%1 across, %2 down").arg(density(p.pixelsPerInchX), density(p.pixelsPerInchY))},
               {reportText("Repeat"), repeat}});
    }

    [[nodiscard]] QString countText(const production::Yarn& yarn) const
    {
        if (!yarn.density)
            return reportText("Not entered");
        const QString value = m_c.info.locale.toString(*yarn.density, 'g', 7);
        switch (yarn.unit) {
        case DensityUnit::Tex: return value + u" tex"_s;
        case DensityUnit::Dtex: return value + u" dtex"_s;
        case DensityUnit::Denier: return value + u" den"_s;
        case DensityUnit::Nm: return u"Nm "_s + value;
        case DensityUnit::Ne: return u"Ne "_s + value;
        }
        return value;
    }

    bool dataProblem()
    {
        if (m_c.dataProblem.isEmpty())
            return false;
        paragraph(m_c.dataProblem, kBody, QColor(0xA0, 0x20, 0x20));
        return true;
    }

    void specification()
    {
        if (dataProblem())
            return;
        const ProductionData& d = m_c.data;
        const auto entered = [&](const char* key, const char* unit = nullptr) {
            const production::NumberField& field = production::numberField(key);
            const std::optional<double> value = d.*field.member;
            const QString suffix = engineText(unit ? unit : field.unit);
            return value ? m_c.info.locale.toString(*value, 'g', 10) + (suffix.isEmpty() ? QString() : u' ' + suffix)
                         : reportText("Not entered");
        };
        const auto label = [](const char* key) { return engineText(production::numberField(key).label); };
        QString construction;
        switch (d.construction) {
        case production::Construction::Unspecified: construction = reportText("Not entered"); break;
        case production::Construction::PileCarpet: construction = reportText("Pile carpet"); break;
        case production::Construction::Tufted: construction = reportText("Tufted"); break;
        case production::Construction::FlatWoven: construction = reportText("Flat woven"); break;
        case production::Construction::Other: construction = reportText("Other"); break;
        }
        const auto ground = [&](production::YarnId yarn) {
            return yarn == production::kNoChoice ? reportText("Not entered") : m_c.yarnName(yarn);
        };
        QList<std::pair<QString, QString>> rows{{reportText("Construction"), construction}};
        if (d.construction != production::Construction::FlatWoven) {
            const char* const units[] = {"per m²", "per dm²", "per cm²", "per in²"};
            if (const std::optional<production::PileMeasurement>& pile = m_c.design.pile) {
                rows << std::pair{reportText("Frames"), QString::number(pile->frames)}
                     << std::pair{reportText("Tufts for one pixel, across × along"), u"%1 × %2"_s.arg(pile->tuftsPerPixelX).arg(pile->tuftsPerPixelY)}
                     << std::pair{reportText("Woven"), pile->faceToFace ? reportText("Two carpets face to face") : reportText("Single carpet")}
                     << std::pair{reportText("Crimp of the dead yarn"),
                                  pile->deadCrimp ? m_c.info.locale.toString(*pile->deadCrimp, 'g', 10) + u" %"_s : reportText("Not entered")};
            } else {
                rows << std::pair{label("tuftDensity"),
                              d.tuftSource == production::TuftSource::Pixels
                                  ? reportText("One per pixel")
                                  : entered("tuftDensity", units[static_cast<int>(d.tuftUnit)])};
            }
            if (d.lengthMethod == production::LengthMethod::PileGeometry || d.pileHeight)
                rows << std::pair{label("pileHeight"), entered("pileHeight")};
            if (d.lengthMethod == production::LengthMethod::PileGeometry)
                rows << std::pair{label("backLength"), entered("backLength")};
            if (d.lengthMethod == production::LengthMethod::PerTuft)
                rows << std::pair{label("lengthPerTuft"), entered("lengthPerTuft")};
        }
        if (d.lengthMethod == production::LengthMethod::PerArea)
            rows << std::pair{label("lengthPerArea"), entered("lengthPerArea")};
        rows << std::pair{label("warpDensity"), entered("warpDensity")} << std::pair{label("warpCrimp"), entered("warpCrimp")}
             << std::pair{reportText("Warp yarn"), ground(d.warpYarn)}
             << std::pair{label("weftDensity"), entered("weftDensity")} << std::pair{label("weftCrimp"), entered("weftCrimp")}
             << std::pair{reportText("Weft yarn"), ground(d.weftYarn)} << std::pair{label("waste"), entered("waste")}
             << std::pair{label("pieces"), entered("pieces")};
        for (const production::Yarn& yarn : d.yarns)
            rows << std::pair{m_c.yarnName(yarn.id), countText(yarn)};
        pairs(rows);
    }

    void quantities(const QList<std::pair<QString, const Quantity*>>& values, bool formulas)
    {
        QList<Row> rows;
        for (const auto& [name, quantity] : values) {
            Row row{Cell{name}, Cell{m_c.valueText(*quantity)}, Cell{m_c.kindText(quantity->kind)}};
            QStringList note{formulaText(quantity->formula)};
            for (const std::string& missing : quantity->missing)
                note << engineText(missing);
            note.removeAll(QString());
            if (formulas || !quantity->available())
                row << Cell{note.join(u"; "_s)};
            else
                row << Cell{};
            rows << row;
        }
        table({{reportText("Quantity"), 1.6}, {reportText("Value"), 1.2, true}, {reportText("Source"), 1.3},
               {formulas ? reportText("Formula") : reportText("Remarks"), 3.2}},
              rows);
    }

    void yarnConsumption(const ReportBlock& block)
    {
        if (dataProblem())
            return;
        const ProductionResult& r = m_c.production;
        QList<std::pair<QString, const Quantity*>> construction;
        if (m_c.data.construction != production::Construction::FlatWoven)
            construction << std::pair{reportText("Tufts per area"), &r.tuftsPerArea} << std::pair{reportText("Tufts per piece"), &r.tufts}
                         << std::pair{reportText("Yarn per tuft"), &r.lengthPerTuft};
        construction << std::pair{reportText("Yarn per area"), &r.lengthPerArea} << std::pair{reportText("Warp per piece"), &r.warpLength}
                     << std::pair{reportText("Weft per piece"), &r.weftLength};
        quantities(construction, block.formulas);

        subheading(reportText("Consumption by colour, one piece without waste"));
        QList<Row> rows;
        for (const production::ColorResult& color : r.colors) {
            Row row{color.others ? Cell{reportText("Other colours")} : Cell{QString::fromStdString(toHex(color.color)), color.color},
                    Cell{m_c.yarnName(color.yarn)},
                    Cell{color.dead ? reportText("Dead yarn") : m_c.number(color.share * 100.0, 2) + u" %"_s},
                    Cell{m_c.valueText(color.length)}, Cell{m_c.valueText(color.mass)}};
            if (block.formulas)
                row << Cell{formulaText(color.length.formula)
                            + (color.mass.formula.empty() || color.mass.formula == color.length.formula
                                   ? QString()
                                   : u'\n' + formulaText(color.mass.formula))};
            rows << row;
        }
        QList<Column> columns{{reportText("Colour"), 1.5}, {reportText("Yarn"), 1.6}, {reportText("Share"), 1.0, true},
                              {reportText("Length"), 1.1, true}, {reportText("Mass"), 1.1, true}};
        if (block.formulas)
            columns << Column{reportText("Formula"), 3.0};
        table(columns, rows);
        paragraph(reportText("Shares are measured from the design; lengths and masses are calculated estimates."), kSmall, kGrey);

        subheading(reportText("Consumption by yarn"));
        rows.clear();
        for (const production::YarnResult& yarn : r.yarns) {
            const production::Yarn* entry = m_c.data.findYarn(yarn.yarn);
            Row row{Cell{m_c.yarnName(yarn.yarn)}, Cell{entry ? countText(*entry) : QString()}, Cell{m_c.valueText(yarn.length)},
                    Cell{m_c.valueText(yarn.mass)}, Cell{m_c.valueText(yarn.orderLength)}, Cell{m_c.valueText(yarn.orderMass)}};
            rows << row;
        }
        if (rows.isEmpty())
            paragraph(reportText("No yarns were entered."), kBody, kGrey);
        else
            table({{reportText("Yarn"), 1.8}, {reportText("Count"), 1.1}, {reportText("Length per piece"), 1.2, true},
                   {reportText("Mass per piece"), 1.2, true}, {reportText("Length to order"), 1.2, true},
                   {reportText("Mass to order"), 1.2, true}},
                  rows);

        subheading(reportText("Totals"));
        quantities({{reportText("Face yarn per piece"), &r.faceMass}, {reportText("All yarn per piece"), &r.mass},
                    {reportText("All yarn per area"), &r.massPerArea}, {reportText("Mass to order"), &r.orderMass},
                    {reportText("Cost"), &r.cost}},
                   block.formulas);

        if (!r.warnings.empty()) {
            subheading(reportText("Please check"));
            for (const production::Message& warning : r.warnings) {
                const QString text = engineText(warning.text);
                bullet(warning.argument.empty() ? text : text.arg(QString::fromStdString(warning.argument)));
            }
        }
        if (block.formulas) {
            subheading(reportText("Assumptions"));
            for (const std::string& assumption : r.assumptions)
                bullet(engineText(assumption));
        }
    }

    void bullet(const QString& text)
    {
        ensure(lineHeight(kBody));
        line(u"•"_s, left(), kBody);
        paragraph(text, kBody, Qt::black, false, mm(4.0));
    }

    void metadata()
    {
        const DocumentMetadata& m = m_c.state.metadata;
        const auto text = [](const std::string& value) {
            const QString result = QString::fromStdString(value).trimmed();
            return result.isEmpty() ? u"–"_s : result;
        };
        const QDateTime created = QDateTime::fromString(QString::fromStdString(m.createdUtc), Qt::ISODate);
        pairs({{reportText("Title"), m_c.title()},
               {reportText("Author"), text(m.author)},
               {reportText("File"), m_c.info.fileName},
               {reportText("Created"), created.isValid() ? m_c.info.locale.toString(created.toLocalTime(), QLocale::ShortFormat) : u"–"_s},
               {reportText("Layers"), QString::number(m_c.state.layers.size())},
               {reportText("Notes"), text(m.notes)},
               {reportText("Report made"), m_c.info.locale.toString(m_c.info.time, QLocale::ShortFormat)},
               {reportText("Program"), m_c.info.application}});
    }

    const ReportTemplate m_report;
    ReportContentPtr m_content;
    const ReportContent& m_c;
    const OperationContext& m_context;
    QHash<int, QFontMetricsF> m_metrics;
    ReportDocument m_document;
    QRectF m_area; ///< of the blocks, between header and footer
    double m_y = 0.0;
    std::optional<Error> m_error;
};

} // namespace

Result<ReportDocument> layoutReport(const ReportTemplate& report, ReportContentPtr content, const OperationContext& context)
{
    return Layouter(normalized(report), std::move(content), context).run();
}

bool paintPage(QPainter& painter, const ReportDocument& document, qsizetype index, double scale, double pictureDpi,
               const OperationContext& context)
{
    const ReportPage& page = document.pages[index];
    painter.save();
    painter.scale(scale, scale);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::LosslessImageRendering);
    const auto pen = [scale](const QColor& color) {
        // 0.15 mm, but not thinner than a pixel of a screen or printer.
        return color.isValid() ? QPen(color, std::max(dotsFromMm(0.15), 1.0 / scale), Qt::SolidLine, Qt::FlatCap) : QPen(Qt::NoPen);
    };
    bool complete = true;
    for (const Picture& picture : page.pictures) {
        // Whole design pixels around the visible part; the clip cuts the rest.
        const Rect all = picture.source.area;
        const double perPixelX = picture.target.width() / all.width;
        const double perPixelY = picture.target.height() / all.height;
        const auto edge = [](double position, bool up) { return static_cast<int>(up ? std::ceil(position - 1e-6) : std::floor(position + 1e-6)); };
        const Rect part = Rect::fromEdges(edge((picture.clip.left() - picture.target.left()) / perPixelX, false),
                                          edge((picture.clip.top() - picture.target.top()) / perPixelY, false),
                                          edge((picture.clip.right() - picture.target.left()) / perPixelX, true),
                                          edge((picture.clip.bottom() - picture.target.top()) / perPixelY, true))
                              .intersected({0, 0, all.width, all.height});
        if (part.isEmpty())
            continue;
        const QRectF target(picture.target.left() + part.x * perPixelX, picture.target.top() + part.y * perPixelY,
                            part.width * perPixelX, part.height * perPixelY);
        double dpi = pictureDpi;
        // 64 million pixels are enough for any sheet and still fit in memory.
        constexpr double kMostPixels = 64.0 * 1024.0 * 1024.0;
        const double wantedPixels = target.width() * target.height() * dpi * dpi / (kDotsPerInch * kDotsPerInch);
        if (wantedPixels > kMostPixels)
            dpi *= std::sqrt(kMostPixels / wantedPixels);
        const QSize wanted(std::max(1, static_cast<int>(std::lround(std::min(target.width() * dpi / kDotsPerInch, double(part.width))))),
                           std::max(1, static_cast<int>(std::lround(std::min(target.height() * dpi / kDotsPerInch, double(part.height))))));
        const QImage image = renderPicture(*document.content, {part.translated(all.x, all.y), picture.source.colorway, picture.source.repeat},
                                           wanted, context);
        if (image.isNull()) {
            complete = false;
            continue;
        }
        painter.save();
        if (picture.clip != picture.target)
            painter.setClipRect(picture.clip);
        painter.drawImage(target, image);
        painter.restore();
    }
    for (const Box& box : page.boxes) {
        painter.setPen(pen(box.border));
        painter.setBrush(box.fill.isValid() ? QBrush(box.fill) : QBrush(Qt::NoBrush));
        painter.drawRect(box.rect);
    }
    for (const Stroke& stroke : page.strokes) {
        painter.setPen(pen(stroke.color));
        painter.drawLine(stroke.line);
    }
    for (const TextLine& line : page.lines) {
        painter.setFont(fontFor(line.points, line.bold));
        painter.setPen(line.color);
        painter.drawText(line.baseline, line.text);
    }
    painter.restore();
    return complete;
}

QImage pageImage(const ReportDocument& document, qsizetype page, double dpi, const OperationContext& context)
{
    const auto pixels = [dpi](double mm) { return std::max(1, static_cast<int>(std::lround(mm * dpi / 25.4))); };
    QImage image(pixels(document.paper.width()), pixels(document.paper.height()), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    image.fill(Qt::white);
    QPainter painter(&image);
    if (!paintPage(painter, document, page, dpi / kDotsPerInch, dpi, context))
        return {};
    painter.end();
    return image;
}

} // namespace loom::reports
