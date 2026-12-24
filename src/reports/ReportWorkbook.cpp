#include "reports/ReportWorkbook.h"

#include "core/Units.h"
#include "files/SaveFile.h"
#include "reports/ReportText.h"
#include "reports/XlsxWriter.h"

#include <QStringList>

#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <tuple>

namespace loom::reports {
namespace {

using namespace Qt::StringLiterals;
using production::DensityUnit;
using production::ProductionData;
using production::ProductionResult;
using production::Quantity;
using production::ValueKind;

const QString kWhole = u"#,##0"_s;
const QString kOne = u"#,##0.0"_s;
const QString kThree = u"#,##0.000"_s;
const QString kFour = u"#,##0.0000"_s;
const QString kPercent = u"0.00%"_s;

QString constant(double value) { return QString::number(value, 'g', 15); }

XlsxStyle headerStyle()
{
    XlsxStyle style;
    style.bold = true;
    style.wrap = true;
    style.fill = QColor(0xE0, 0xE0, 0xE0);
    return style;
}
XlsxStyle wrapping()
{
    XlsxStyle style;
    style.wrap = true;
    return style;
}
XlsxStyle bold(double size = 11.0)
{
    XlsxStyle style;
    style.bold = true;
    style.size = size;
    return style;
}

QString remark(const Quantity& quantity)
{
    QStringList parts;
    for (const std::string& missing : quantity.missing)
        parts << engineText(missing);
    return parts.join(u"; "_s);
}

class Builder {
public:
    explicit Builder(const ReportContent& content) : m_c(content), m_d(content.data), m_r(content.production) {}

    QList<XlsxSheet> build()
    {
        // The sheets refer to each other, so rows are fixed before writing.
        const int yarnCount = static_cast<int>(m_d.yarns.size());
        m_colorTotal = kFirstRow + static_cast<int>(m_r.colors.size()) + (m_c.design.transparent > 0 ? 1 : 0);
        m_yarnTotal = kFirstRow + yarnCount;
        summary();
        colors();
        yarns();
        notes();
        return {m_summary, m_colors, m_yarns, m_notes};
    }

private:
    static constexpr int kFirstRow = 2; ///< of the tables on "Colours" and "Yarns"
    enum ColorColumn { Swatch = 1, Code, ColorName, Pixels, Share, Area, ColorYarn, Length, Mass, ColorSource, ColorRemark };
    enum YarnColumn { YarnName = 1, Use, Count, Unit, Tex, NetLength, NetMass, OrderLength, OrderMass, Price, Cost, YarnSource, YarnRemark };

    static void header(XlsxSheet& sheet, int row, const QStringList& titles)
    {
        for (qsizetype i = 0; i < titles.size(); ++i)
            sheet.setText(row, static_cast<int>(i) + 1, titles[i], headerStyle());
    }

    /// The value of a quantity as a formula, a number, or a remark.
    void put(XlsxSheet& sheet, int row, int column, const Quantity& quantity, const QString& formula, const QString& format,
             bool strong = false) const
    {
        if (!quantity.available())
            sheet.setText(row, column, m_c.kindText(ValueKind::Unavailable), strong ? bold() : XlsxStyle{});
        else if (formula.isEmpty())
            sheet.setNumber(row, column, quantity.value, format, strong);
        else
            sheet.setFormula(row, column, formula, quantity.value, format, strong);
    }

    // --------------------------------------------------------------- summary

    /// Adds a line and returns the address of its value on this sheet.
    QString line(const QString& name, const Quantity& quantity, const QString& unit, const QString& formula, const QString& format)
    {
        const int row = m_row++;
        m_summary.setText(row, 1, name);
        put(m_summary, row, 2, quantity, formula, format);
        m_summary.setText(row, 3, unit);
        m_summary.setText(row, 4, m_c.kindText(quantity.kind));
        const QString note = quantity.available() ? formulaText(quantity.formula) : remark(quantity);
        m_summary.setText(row, 5, note, wrapping());
        return XlsxSheet::address(row, 2);
    }
    QString plain(const QString& name, double value, const QString& unit, const QString& format, ValueKind kind)
    {
        Quantity quantity;
        quantity.kind = kind;
        quantity.value = value;
        return line(name, quantity, unit, {}, format);
    }
    /// A number from the input form. Its line is left out while it is empty; the
    /// results that need it then say so.
    QString input(const char* key)
    {
        const production::NumberField& field = production::numberField(key);
        const std::optional<double> value = m_d.*field.member;
        return value ? plain(engineText(field.label), *value, engineText(field.unit), {}, ValueKind::Entered) : QString();
    }
    QString onSummary(const QString& address) const { return m_summary.prefix() + address; }

    void summary()
    {
        XlsxSheet& s = m_summary;
        s.columnWidths = {34.0, 16.0, 12.0, 24.0, 60.0};
        s.setText(1, 1, m_c.title(), bold(16.0));
        s.setText(2, 1, reportText("Author"));
        s.setText(2, 2, m_c.author());
        s.setText(3, 1, reportText("File"));
        s.setText(3, 2, m_c.info.fileName);
        s.setText(4, 1, reportText("Report made"));
        s.setText(4, 2, m_c.info.locale.toString(m_c.info.time, QLocale::ShortFormat));
        header(s, 6, {reportText("Quantity"), reportText("Value"), reportText("Unit"), reportText("Source"),
                      reportText("Formula or missing input")});
        s.frozenRows = 6;
        m_row = 7;

        const DesignProperties& p = m_c.state.properties;
        const Size size = m_c.state.size;
        const std::string_view symbol = unitSymbol(p.unit);
        const QString unit = QString::fromUtf8(symbol.data(), static_cast<qsizetype>(symbol.size()));
        const QString perInch = constant(25.4 / millimetersPerUnit(p.unit));
        const QString format = p.unit == LengthUnit::Meter ? kFour : u"#,##0.00"_s;
        const QString pixelsX = plain(reportText("Width in pixels"), size.width, u"px"_s, kWhole, ValueKind::Measured);
        const QString pixelsY = plain(reportText("Height in pixels"), size.height, u"px"_s, kWhole, ValueKind::Measured);
        const QString densityX = plain(reportText("Density across"), p.pixelsPerInchX, u"px/in"_s, kThree, ValueKind::Measured);
        const QString densityY = plain(reportText("Density down"), p.pixelsPerInchY, u"px/in"_s, kThree, ValueKind::Measured);
        m_pixels = u'(' + onSummary(pixelsX) + u'*' + onSummary(pixelsY) + u')';
        line(reportText("Width"), m_r.width, unit, u"%1/%2*%3"_s.arg(pixelsX, densityX, perInch), format);
        line(reportText("Height"), m_r.height, unit, u"%1/%2*%3"_s.arg(pixelsY, densityY, perInch), format);
        m_area = line(reportText("Area"), m_r.area, u"m²"_s,
                      u"%1/%2*0.0254*%3/%4*0.0254"_s.arg(pixelsX, densityX, pixelsY, densityY), kFour);
        plain(reportText("Colours"), double(m_c.design.distinctColors), {}, kWhole, ValueKind::Measured);

        const bool pile = m_d.construction != production::Construction::FlatWoven;
        QString perTuft;
        QString tufts;
        if (pile) {
            QString perArea;
            if (m_c.design.pile) {
                const QString across = plain(reportText("Tufts across for one pixel"), m_c.design.pile->tuftsPerPixelX, {}, kWhole, ValueKind::Entered);
                const QString along = plain(reportText("Tufts along for one pixel"), m_c.design.pile->tuftsPerPixelY, {}, kWhole, ValueKind::Entered);
                perArea = u"%1/0.0254*%2*%3/0.0254*%4"_s.arg(densityX, across, densityY, along);
            } else if (m_d.tuftSource == production::TuftSource::Pixels) {
                perArea = u"%1/0.0254*%2/0.0254"_s.arg(densityX, densityY);
            }
            tufts = line(reportText("Tufts per area"), m_r.tuftsPerArea, u"per m²"_s, perArea, kWhole);
            line(reportText("Tufts per piece"), m_r.tufts, {}, tufts + u'*' + m_area, kWhole);
            QString formula;
            if (m_d.lengthMethod == production::LengthMethod::PileGeometry) {
                const QString height = input("pileHeight");
                const QString back = input("backLength");
                formula = u"2*%1+%2"_s.arg(height, back);
            }
            perTuft = line(reportText("Yarn per tuft"), m_r.lengthPerTuft, u"mm"_s, formula, kThree);
        }
        m_perArea = line(reportText("Yarn per area"), m_r.lengthPerArea, u"m/m²"_s,
                         m_d.lengthMethod == production::LengthMethod::PerArea ? QString() : u"%1*%2/1000"_s.arg(tufts, perTuft), kThree);
        const auto ground = [&](const char* threads, const char* crimp, const QString& name, const Quantity& length) {
            // Arguments are evaluated in any order; the lines have a fixed one.
            const QString density = input(threads);
            const QString extra = input(crimp);
            return line(name, length, u"m"_s, u"%1*100*%2*(1+%3/100)"_s.arg(density, m_area, extra), kOne);
        };
        m_warp = ground("warpDensity", "warpCrimp", reportText("Warp per piece"), m_r.warpLength);
        m_weft = ground("weftDensity", "weftCrimp", reportText("Weft per piece"), m_r.weftLength);
        m_pieces = input("pieces");
        m_waste = input("waste");

        const auto sum = [](const XlsxSheet& sheet, int total, int column) {
            return total > kFirstRow ? sheet.reference(total, column) : QString();
        };
        line(reportText("Face yarn per piece"), m_r.faceMass, u"g"_s, sum(m_colors, m_colorTotal, Mass), kOne);
        const QString mass = line(reportText("All yarn per piece"), m_r.mass, u"g"_s, sum(m_yarns, m_yarnTotal, NetMass), kOne);
        line(reportText("All yarn per area"), m_r.massPerArea, u"g/m²"_s, mass + u'/' + m_area, kOne);
        line(reportText("Mass to order"), m_r.orderMass, u"kg"_s, sum(m_yarns, m_yarnTotal, OrderMass), kThree);
        line(reportText("Cost"), m_r.cost, QString::fromStdString(m_d.currency), sum(m_yarns, m_yarnTotal, Cost), u"#,##0.00"_s);
    }

    // --------------------------------------------------------------- colours

    void colors()
    {
        XlsxSheet& s = m_colors;
        s.columnWidths = {8.0, 12.0, 24.0, 14.0, 10.0, 12.0, 24.0, 14.0, 14.0, 24.0, 50.0};
        s.frozenRows = 1;
        header(s, 1, {reportText("Colour"), reportText("Code"), reportText("Name"), reportText("Pixels"), reportText("Share"),
                      reportText("Area (m²)"), reportText("Yarn"), reportText("Length (m)"), reportText("Mass (g)"),
                      reportText("Source of length and mass"), reportText("Missing input")});
        const auto at = [](int row, int column) { return XlsxSheet::address(row, column); };
        const double all = double(m_c.design.totalPixels());
        const auto measured = [&](int row, std::uint64_t pixels) {
            s.setNumber(row, Pixels, double(pixels), kWhole);
            s.setFormula(row, Share, at(row, Pixels) + u'/' + m_pixels, all > 0.0 ? double(pixels) / all : 0.0, kPercent);
            s.setFormula(row, Area, at(row, Share) + u'*' + onSummary(m_area), all > 0.0 ? double(pixels) / all * m_r.area.value : 0.0, kFour);
        };
        int row = kFirstRow;
        for (const production::ColorResult& color : m_r.colors) {
            if (color.others) {
                s.setText(row, Code, reportText("Other colours"));
            } else {
                XlsxStyle swatch;
                swatch.fill = QColor(color.color.r, color.color.g, color.color.b);
                s.set(row, Swatch, {{}, {}, swatch});
                s.setText(row, Code, QString::fromStdString(toHex(color.color)));
                s.setText(row, ColorName, QString::fromStdString(color.name));
            }
            if (color.dead)
                s.setText(row, ColorName, reportText("Dead yarn"));
            measured(row, color.pixels);
            s.setText(row, ColorYarn, m_c.yarnName(color.yarn));
            const bool none = color.yarn == production::kNoYarn;
            put(s, row, Length, color.length, none || color.dead || color.ownHeight ? QString() : at(row, Area) + u'*' + onSummary(m_perArea), kOne);
            put(s, row, Mass, color.mass, none ? QString() : at(row, Length) + u'*' + m_yarns.reference(yarnRow(color.yarn), Tex) + u"/1000"_s, kOne);
            s.setText(row, ColorSource, sources(color.length, color.mass, reportText("Length: %1; mass: %2")));
            s.setText(row, ColorRemark, remark(color.mass), wrapping());
            ++row;
        }
        if (m_c.design.transparent > 0) {
            s.setText(row, Code, reportText("Empty"));
            measured(row++, m_c.design.transparent);
        }
        s.setText(row, Code, reportText("Total"), bold());
        const auto total = [&](int column, double value, const QString& format) {
            s.setFormula(row, column, u"SUM(%1:%2)"_s.arg(at(kFirstRow, column), at(row - 1, column)), value, format, true);
        };
        total(Pixels, all, kWhole);
        total(Share, all > 0.0 ? 1.0 : 0.0, kPercent);
        total(Area, m_r.area.value, kFour);
        double length = 0.0;
        bool complete = true;
        for (const production::ColorResult& color : m_r.colors) {
            length += color.length.value;
            complete = complete && color.length.available();
        }
        if (complete)
            total(Length, length, kOne);
        if (m_r.faceMass.available())
            total(Mass, m_r.faceMass.value, kOne);
    }

    [[nodiscard]] int yarnRow(production::YarnId id) const
    {
        for (std::size_t i = 0; i < m_d.yarns.size(); ++i) {
            if (m_d.yarns[i].id == id)
                return kFirstRow + static_cast<int>(i);
        }
        return m_yarnTotal; // only for colours without a yarn, whose mass is not available
    }

    // ----------------------------------------------------------------- yarns

    void yarns()
    {
        XlsxSheet& s = m_yarns;
        s.columnWidths = {24.0, 24.0, 10.0, 8.0, 12.0, 16.0, 16.0, 16.0, 16.0, 14.0, 14.0, 24.0, 50.0};
        s.frozenRows = 1;
        const QString currency = QString::fromStdString(m_d.currency);
        const auto money = [&currency](const QString& text) { return currency.isEmpty() ? text : text + u" ("_s + currency + u')'; };
        header(s, 1, {reportText("Yarn"), reportText("Used for"), reportText("Count"), reportText("Unit"), reportText("Tex (g/km)"),
                      reportText("Length per piece (m)"), reportText("Mass per piece (g)"), reportText("Length to order (m)"),
                      reportText("Mass to order (kg)"), money(reportText("Price per kg")), money(reportText("Cost")),
                      reportText("Source of the results"), reportText("Missing input")});
        const auto at = [](int row, int column) { return XlsxSheet::address(row, column); };
        int row = kFirstRow;
        for (const production::YarnResult& result : m_r.yarns) {
            const production::Yarn& yarn = *m_d.findYarn(result.yarn);
            QStringList uses;
            QStringList lengths;
            for (const std::size_t color : result.colors)
                lengths << m_colors.reference(kFirstRow + static_cast<int>(color), Length);
            const auto dead = std::count_if(result.colors.begin(), result.colors.end(), [&](std::size_t color) { return m_r.colors[color].dead; });
            if (const auto shown = static_cast<std::ptrdiff_t>(result.colors.size()) - dead; shown > 0)
                uses << reportText("%1 colours").arg(shown);
            if (dead > 0)
                uses << reportText("Dead yarn");
            if (result.warp) {
                uses << reportText("Warp");
                lengths << onSummary(m_warp);
            }
            if (result.weft) {
                uses << reportText("Weft");
                lengths << onSummary(m_weft);
            }
            s.setText(row, YarnName, m_c.yarnName(yarn.id));
            s.setText(row, Use, uses.join(u", "_s));
            if (yarn.density)
                s.setNumber(row, Count, *yarn.density);
            const QString count = at(row, Count);
            const char* const units[] = {"tex", "dtex", "den", "Nm", "Ne"};
            s.setText(row, Unit, QString::fromLatin1(units[static_cast<int>(yarn.unit)]));
            QString tex = count;
            switch (yarn.unit) {
            case DensityUnit::Tex: break;
            case DensityUnit::Dtex: tex = count + u"/10"_s; break;
            case DensityUnit::Denier: tex = count + u"/9"_s; break;
            case DensityUnit::Nm: tex = u"1000/"_s + count; break;
            case DensityUnit::Ne: tex = u"1000*453.59237/(840*0.9144)/"_s + count; break;
            }
            put(s, row, Tex, result.tex, tex, kThree);
            put(s, row, NetLength, result.length, lengths.join(u'+'), kOne);
            put(s, row, NetMass, result.mass, lengths.isEmpty() ? QString() : u"%1*%2/1000"_s.arg(at(row, NetLength), at(row, Tex)), kOne);
            const auto order = [&](int column) {
                return u"%1*%2*(1+%3/100)"_s.arg(at(row, column), onSummary(m_pieces), onSummary(m_waste));
            };
            put(s, row, OrderLength, result.orderLength, order(NetLength), kOne);
            put(s, row, OrderMass, result.orderMass, order(NetMass) + u"/1000"_s, kThree);
            if (yarn.pricePerKg)
                s.setNumber(row, Price, *yarn.pricePerKg, u"#,##0.00"_s);
            put(s, row, Cost, result.cost, u"%1*%2"_s.arg(at(row, OrderMass), at(row, Price)), u"#,##0.00"_s);
            s.setText(row, YarnSource, sources(result.mass.available() ? result.mass : result.length, result.orderMass,
                                               reportText("Per piece: %1; order: %2")));
            s.setText(row, YarnRemark, remark(result.cost), wrapping());
            ++row;
        }
        if (m_r.yarns.empty()) {
            s.setText(row, YarnName, reportText("No yarns were entered."));
            return;
        }
        s.setText(row, YarnName, reportText("Total"), bold());
        for (const auto& [column, quantity, format] : {std::tuple{NetMass, &m_r.mass, kOne}, std::tuple{OrderMass, &m_r.orderMass, kThree},
                                                       std::tuple{Cost, &m_r.cost, u"#,##0.00"_s}})
            put(s, row, column, *quantity, u"SUM(%1:%2)"_s.arg(at(kFirstRow, column), at(row - 1, column)), format, true);
    }

    // ----------------------------------------------------------------- notes

    void notes()
    {
        XlsxSheet& s = m_notes;
        s.columnWidths = {110.0};
        int row = 1;
        const auto section = [&](const QString& title, const QStringList& texts) {
            if (texts.isEmpty())
                return;
            s.setText(row++, 1, title, headerStyle());
            for (const QString& text : texts)
                s.setText(row++, 1, text, wrapping());
            ++row;
        };
        if (!m_c.dataProblem.isEmpty())
            section(reportText("Production data"), {m_c.dataProblem});
        section(reportText("Sources"),
                {reportText("Measured from the design: follows from the pixels and their density."),
                 reportText("Entered by the user: typed into the Production panel."),
                 reportText("Calculated estimate: result of a formula. The cells contain the formulas."),
                 reportText("Not available: an input is missing. Nothing is guessed.")});
        QStringList texts;
        for (const std::string& assumption : m_r.assumptions)
            texts << engineText(assumption);
        section(reportText("Assumptions"), texts);
        texts.clear();
        for (const production::Message& warning : m_r.warnings) {
            const QString text = engineText(warning.text);
            texts << (warning.argument.empty() ? text : text.arg(QString::fromStdString(warning.argument)));
        }
        section(reportText("Please check"), texts);
        if (const QString text = QString::fromStdString(m_d.notes).trimmed(); !text.isEmpty())
            section(reportText("Production notes"), {text});
    }

    /// Says where each of two values comes from, in one cell.
    [[nodiscard]] QString sources(const Quantity& first, const Quantity& second, const QString& both) const
    {
        return first.kind == second.kind ? m_c.kindText(first.kind)
                                         : both.arg(m_c.kindText(first.kind), m_c.kindText(second.kind));
    }

    const ReportContent& m_c;
    const ProductionData& m_d;
    const ProductionResult& m_r;
    XlsxSheet m_summary{validSheetName(reportText("Summary"))};
    XlsxSheet m_colors{validSheetName(reportText("Colours"))};
    XlsxSheet m_yarns{validSheetName(reportText("Yarns"))};
    XlsxSheet m_notes{validSheetName(reportText("Notes"))};
    int m_row = 1;
    int m_colorTotal = 0;
    int m_yarnTotal = 0;
    // Addresses on the summary sheet.
    QString m_pixels;
    QString m_area;
    QString m_perArea;
    QString m_warp;
    QString m_weft;
    QString m_pieces;
    QString m_waste;
};

} // namespace

QByteArray workbook(const ReportContent& content)
{
    return writeXlsx(Builder(content).build(),
                     {content.title(), content.author(), content.info.application, content.info.time});
}

Status exportWorkbook(const ReportContent& content, const QString& path)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(workbook(content)) < 0 || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom::reports
