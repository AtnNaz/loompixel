#include "reports/XlsxWriter.h"

#include "reports/ZipWriter.h"

#include <QBuffer>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QXmlStreamWriter>

#include <algorithm>
#include <functional>
#include <utility>
#include <variant>

namespace loom::reports {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype kMaxCellText = 32767; // limit of Excel
constexpr int kFirstOwnFormat = 164;      // smaller numbers are built in

const QString kMain = u"http://schemas.openxmlformats.org/spreadsheetml/2006/main"_s;
const QString kRelations = u"http://schemas.openxmlformats.org/officeDocument/2006/relationships"_s;
const QString kPackageRelations = u"http://schemas.openxmlformats.org/package/2006/relationships"_s;

/// Text without characters that XML cannot hold, and with Excel's own escape
/// sequence (_x0041_) taken literally.
QString cleaned(const QString& text)
{
    QString result;
    result.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c.isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            result += c;
            result += text[++i];
        } else if (c.isSurrogate() || c == QChar(0xFFFE) || c == QChar(0xFFFF)
                   || (c < u' ' && c != u'\n' && c != u'\t')) {
            if (c != u'\r')
                result += QChar(QChar::ReplacementCharacter);
        } else {
            result += c;
        }
    }
    static const QRegularExpression escape(u"_(?=x[0-9A-Fa-f]{4}_)"_s);
    result.replace(escape, u"_x005F_"_s);
    if (result.size() > kMaxCellText) {
        result.truncate(kMaxCellText);
        if (result.back().isHighSurrogate())
            result.chop(1);
    }
    return result;
}

QByteArray document(const std::function<void(QXmlStreamWriter&)>& write)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    QXmlStreamWriter xml(&buffer);
    xml.writeStartDocument(u"1.0"_s, true);
    write(xml);
    xml.writeEndDocument();
    return data;
}

/// Shared by all sheets, as the file format wants it.
struct Pools {
    QList<XlsxStyle> styles{XlsxStyle{}};
    QStringList strings;
    QHash<QString, qsizetype> stringIndex;
    qsizetype stringUses = 0;

    qsizetype style(const XlsxStyle& style)
    {
        const qsizetype index = styles.indexOf(style);
        if (index >= 0)
            return index;
        styles << style;
        return styles.size() - 1;
    }
    qsizetype string(const QString& text)
    {
        ++stringUses;
        const QString clean = cleaned(text);
        const auto it = stringIndex.constFind(clean);
        if (it != stringIndex.constEnd())
            return it.value();
        strings << clean;
        stringIndex.insert(clean, strings.size() - 1);
        return strings.size() - 1;
    }
};

QString number(double value) { return QString::number(value, 'g', 17); }

void relation(QXmlStreamWriter& xml, const QString& id, const QString& type, const QString& target)
{
    xml.writeEmptyElement(u"Relationship"_s);
    xml.writeAttribute(u"Id"_s, id);
    xml.writeAttribute(u"Type"_s, type);
    xml.writeAttribute(u"Target"_s, target);
}

QByteArray sheetXml(const XlsxSheet& sheet, Pools& pools, bool first)
{
    return document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"worksheet"_s);
        xml.writeDefaultNamespace(kMain);
        xml.writeStartElement(u"sheetPr"_s);
        xml.writeEmptyElement(u"pageSetUpPr"_s);
        xml.writeAttribute(u"fitToPage"_s, u"1"_s);
        xml.writeEndElement();

        xml.writeStartElement(u"sheetViews"_s);
        xml.writeStartElement(u"sheetView"_s);
        if (first)
            xml.writeAttribute(u"tabSelected"_s, u"1"_s);
        xml.writeAttribute(u"workbookViewId"_s, u"0"_s);
        if (sheet.frozenRows > 0) {
            xml.writeEmptyElement(u"pane"_s);
            xml.writeAttribute(u"ySplit"_s, QString::number(sheet.frozenRows));
            xml.writeAttribute(u"topLeftCell"_s, XlsxSheet::address(sheet.frozenRows + 1, 1));
            xml.writeAttribute(u"activePane"_s, u"bottomLeft"_s);
            xml.writeAttribute(u"state"_s, u"frozen"_s);
        }
        xml.writeEndElement();
        xml.writeEndElement();

        if (!sheet.columnWidths.isEmpty()) {
            xml.writeStartElement(u"cols"_s);
            for (qsizetype i = 0; i < sheet.columnWidths.size(); ++i) {
                xml.writeEmptyElement(u"col"_s);
                xml.writeAttribute(u"min"_s, QString::number(i + 1));
                xml.writeAttribute(u"max"_s, QString::number(i + 1));
                xml.writeAttribute(u"width"_s, number(sheet.columnWidths[i]));
                xml.writeAttribute(u"customWidth"_s, u"1"_s);
            }
            xml.writeEndElement();
        }

        xml.writeStartElement(u"sheetData"_s);
        for (auto row = sheet.rows().begin(); row != sheet.rows().end(); ++row) {
            xml.writeStartElement(u"row"_s);
            xml.writeAttribute(u"r"_s, QString::number(row.key()));
            for (auto it = row.value().begin(); it != row.value().end(); ++it) {
                const XlsxCell& cell = it.value();
                xml.writeStartElement(u"c"_s);
                xml.writeAttribute(u"r"_s, XlsxSheet::address(row.key(), it.key()));
                if (const qsizetype style = pools.style(cell.style); style > 0)
                    xml.writeAttribute(u"s"_s, QString::number(style));
                if (const auto* text = std::get_if<QString>(&cell.value)) {
                    xml.writeAttribute(u"t"_s, u"s"_s);
                    xml.writeTextElement(u"v"_s, QString::number(pools.string(*text)));
                } else {
                    if (!cell.formula.isEmpty())
                        xml.writeTextElement(u"f"_s, cell.formula);
                    if (const auto* value = std::get_if<double>(&cell.value))
                        xml.writeTextElement(u"v"_s, number(*value));
                }
                xml.writeEndElement();
            }
            xml.writeEndElement();
        }
        xml.writeEndElement();

        xml.writeEmptyElement(u"pageMargins"_s);
        for (const auto& [side, inches] : {std::pair{u"left"_s, u"0.5"_s}, std::pair{u"right"_s, u"0.5"_s},
                                           std::pair{u"top"_s, u"0.6"_s}, std::pair{u"bottom"_s, u"0.6"_s},
                                           std::pair{u"header"_s, u"0.3"_s}, std::pair{u"footer"_s, u"0.3"_s}})
            xml.writeAttribute(side, inches);
        xml.writeEmptyElement(u"pageSetup"_s);
        xml.writeAttribute(u"orientation"_s, u"landscape"_s);
        xml.writeAttribute(u"fitToHeight"_s, u"0"_s);
        xml.writeEndElement();
    });
}

QByteArray stylesXml(const QList<XlsxStyle>& styles)
{
    // Fonts, fills and formats are lists of their own that a style refers to.
    QStringList formats;
    QList<std::pair<bool, double>> fonts{{false, 11.0}};
    QList<QColor> fills;
    for (const XlsxStyle& style : styles) {
        if (!style.format.isEmpty() && !formats.contains(style.format))
            formats << style.format;
        if (!fonts.contains(std::pair{style.bold, style.size}))
            fonts << std::pair{style.bold, style.size};
        if (style.fill.isValid() && !fills.contains(style.fill))
            fills << style.fill;
    }
    return document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"styleSheet"_s);
        xml.writeDefaultNamespace(kMain);
        const auto list = [&xml](const QString& name, qsizetype count) {
            xml.writeStartElement(name);
            xml.writeAttribute(u"count"_s, QString::number(count));
        };
        if (!formats.isEmpty()) {
            list(u"numFmts"_s, formats.size());
            for (qsizetype i = 0; i < formats.size(); ++i) {
                xml.writeEmptyElement(u"numFmt"_s);
                xml.writeAttribute(u"numFmtId"_s, QString::number(kFirstOwnFormat + i));
                xml.writeAttribute(u"formatCode"_s, formats[i]);
            }
            xml.writeEndElement();
        }
        list(u"fonts"_s, fonts.size());
        for (const auto& [bold, size] : std::as_const(fonts)) {
            xml.writeStartElement(u"font"_s);
            if (bold)
                xml.writeEmptyElement(u"b"_s);
            xml.writeEmptyElement(u"sz"_s);
            xml.writeAttribute(u"val"_s, number(size));
            xml.writeEmptyElement(u"name"_s);
            xml.writeAttribute(u"val"_s, u"Calibri"_s);
            xml.writeEndElement();
        }
        xml.writeEndElement();
        list(u"fills"_s, fills.size() + 2);
        for (const QString& pattern : {u"none"_s, u"gray125"_s}) { // Excel expects these two first
            xml.writeStartElement(u"fill"_s);
            xml.writeEmptyElement(u"patternFill"_s);
            xml.writeAttribute(u"patternType"_s, pattern);
            xml.writeEndElement();
        }
        for (const QColor& color : std::as_const(fills)) {
            xml.writeStartElement(u"fill"_s);
            xml.writeStartElement(u"patternFill"_s);
            xml.writeAttribute(u"patternType"_s, u"solid"_s);
            xml.writeEmptyElement(u"fgColor"_s);
            xml.writeAttribute(u"rgb"_s, color.name(QColor::HexArgb).mid(1).toUpper());
            xml.writeEndElement();
            xml.writeEndElement();
        }
        xml.writeEndElement();
        list(u"borders"_s, 1);
        xml.writeStartElement(u"border"_s);
        for (const QString& side : {u"left"_s, u"right"_s, u"top"_s, u"bottom"_s, u"diagonal"_s})
            xml.writeEmptyElement(side);
        xml.writeEndElement();
        xml.writeEndElement();
        list(u"cellStyleXfs"_s, 1);
        xml.writeEmptyElement(u"xf"_s);
        for (const QString& id : {u"numFmtId"_s, u"fontId"_s, u"fillId"_s, u"borderId"_s})
            xml.writeAttribute(id, u"0"_s);
        xml.writeEndElement();
        list(u"cellXfs"_s, styles.size());
        for (const XlsxStyle& style : styles) {
            xml.writeStartElement(u"xf"_s);
            const auto apply = [&xml](const QString& id, qsizetype value, const QString& flag) {
                xml.writeAttribute(id, QString::number(value));
                if (value > 0)
                    xml.writeAttribute(flag, u"1"_s);
            };
            apply(u"numFmtId"_s, style.format.isEmpty() ? 0 : kFirstOwnFormat + formats.indexOf(style.format), u"applyNumberFormat"_s);
            apply(u"fontId"_s, fonts.indexOf(std::pair{style.bold, style.size}), u"applyFont"_s);
            apply(u"fillId"_s, style.fill.isValid() ? 2 + fills.indexOf(style.fill) : 0, u"applyFill"_s);
            xml.writeAttribute(u"borderId"_s, u"0"_s);
            xml.writeAttribute(u"xfId"_s, u"0"_s);
            xml.writeAttribute(u"applyAlignment"_s, u"1"_s);
            xml.writeEmptyElement(u"alignment"_s);
            xml.writeAttribute(u"vertical"_s, u"top"_s);
            if (style.wrap)
                xml.writeAttribute(u"wrapText"_s, u"1"_s);
            xml.writeEndElement();
        }
        xml.writeEndElement();
        list(u"cellStyles"_s, 1);
        xml.writeEmptyElement(u"cellStyle"_s);
        xml.writeAttribute(u"name"_s, u"Normal"_s);
        xml.writeAttribute(u"xfId"_s, u"0"_s);
        xml.writeAttribute(u"builtinId"_s, u"0"_s);
        xml.writeEndElement();
        xml.writeEndElement();
    });
}

} // namespace

void XlsxSheet::set(int row, int column, XlsxCell cell) { m_rows[row][column] = std::move(cell); }

void XlsxSheet::setText(int row, int column, const QString& text, const XlsxStyle& style)
{
    if (!text.isEmpty() || style != XlsxStyle{})
        set(row, column, {text.isEmpty() ? decltype(XlsxCell::value){} : decltype(XlsxCell::value){text}, {}, style});
}

void XlsxSheet::setNumber(int row, int column, double value, const QString& format, bool bold)
{
    XlsxCell cell;
    cell.value = value;
    cell.style.format = format;
    cell.style.bold = bold;
    set(row, column, std::move(cell));
}

void XlsxSheet::setFormula(int row, int column, const QString& formula, double result, const QString& format, bool bold)
{
    setNumber(row, column, result, format, bold);
    m_rows[row][column].formula = formula;
}

QString XlsxSheet::address(int row, int column)
{
    QString letters;
    for (int rest = column; rest > 0; rest = (rest - 1) / 26)
        letters.prepend(QChar(u'A' + (rest - 1) % 26));
    return letters + QString::number(row);
}

QString XlsxSheet::prefix() const
{
    QString quoted = m_name;
    quoted.replace(u'\'', u"''"_s);
    return u'\'' + quoted + u"'!"_s;
}

QString validSheetName(const QString& wanted)
{
    QString name;
    for (const QChar c : wanted.simplified())
        name += u"[]:*?/\\"_s.contains(c) || c < u' ' ? QChar(u'_') : c;
    name = cleaned(name.left(31)).left(31);
    while (name.startsWith(u'\''))
        name.remove(0, 1);
    while (name.endsWith(u'\''))
        name.chop(1);
    return name.isEmpty() ? u"Sheet"_s : name;
}

QByteArray writeXlsx(const QList<XlsxSheet>& sheets, const XlsxProperties& properties)
{
    const QString spreadsheet = u"application/vnd.openxmlformats-officedocument.spreadsheetml."_s;
    Pools pools;
    QList<QByteArray> sheetData;
    for (const XlsxSheet& sheet : sheets)
        sheetData << sheetXml(sheet, pools, sheetData.isEmpty());

    ZipWriter zip;
    zip.add(u"[Content_Types].xml"_s, document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"Types"_s);
        xml.writeDefaultNamespace(u"http://schemas.openxmlformats.org/package/2006/content-types"_s);
        const auto byExtension = [&xml](const QString& extension, const QString& type) {
            xml.writeEmptyElement(u"Default"_s);
            xml.writeAttribute(u"Extension"_s, extension);
            xml.writeAttribute(u"ContentType"_s, type);
        };
        const auto byName = [&xml](const QString& part, const QString& type) {
            xml.writeEmptyElement(u"Override"_s);
            xml.writeAttribute(u"PartName"_s, part);
            xml.writeAttribute(u"ContentType"_s, type);
        };
        byExtension(u"rels"_s, u"application/vnd.openxmlformats-package.relationships+xml"_s);
        byExtension(u"xml"_s, u"application/xml"_s);
        byName(u"/xl/workbook.xml"_s, spreadsheet + u"sheet.main+xml"_s);
        for (qsizetype i = 0; i < sheets.size(); ++i)
            byName(u"/xl/worksheets/sheet%1.xml"_s.arg(i + 1), spreadsheet + u"worksheet+xml"_s);
        byName(u"/xl/styles.xml"_s, spreadsheet + u"styles+xml"_s);
        byName(u"/xl/sharedStrings.xml"_s, spreadsheet + u"sharedStrings+xml"_s);
        byName(u"/docProps/core.xml"_s, u"application/vnd.openxmlformats-package.core-properties+xml"_s);
        byName(u"/docProps/app.xml"_s, u"application/vnd.openxmlformats-officedocument.extended-properties+xml"_s);
        xml.writeEndElement();
    }));
    zip.add(u"_rels/.rels"_s, document([](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"Relationships"_s);
        xml.writeDefaultNamespace(kPackageRelations);
        relation(xml, u"rId1"_s, kRelations + u"/officeDocument"_s, u"xl/workbook.xml"_s);
        relation(xml, u"rId2"_s, u"http://schemas.openxmlformats.org/package/2006/relationships/metadata/core-properties"_s,
                 u"docProps/core.xml"_s);
        relation(xml, u"rId3"_s, kRelations + u"/extended-properties"_s, u"docProps/app.xml"_s);
        xml.writeEndElement();
    }));
    zip.add(u"docProps/core.xml"_s, document([&](QXmlStreamWriter& xml) {
        const QString package = u"http://schemas.openxmlformats.org/package/2006/metadata/core-properties"_s;
        const QString core = u"http://purl.org/dc/elements/1.1/"_s;
        const QString terms = u"http://purl.org/dc/terms/"_s;
        const QString instance = u"http://www.w3.org/2001/XMLSchema-instance"_s;
        xml.writeNamespace(package, u"cp"_s);
        xml.writeNamespace(core, u"dc"_s);
        xml.writeNamespace(terms, u"dcterms"_s);
        xml.writeNamespace(instance, u"xsi"_s);
        xml.writeStartElement(package, u"coreProperties"_s);
        xml.writeTextElement(core, u"title"_s, cleaned(properties.title));
        xml.writeTextElement(core, u"creator"_s, cleaned(properties.author));
        if (properties.created.isValid()) {
            xml.writeStartElement(terms, u"created"_s);
            xml.writeAttribute(instance, u"type"_s, u"dcterms:W3CDTF"_s);
            xml.writeCharacters(properties.created.toUTC().toString(Qt::ISODate));
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }));
    zip.add(u"docProps/app.xml"_s, document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"Properties"_s);
        xml.writeDefaultNamespace(u"http://schemas.openxmlformats.org/officeDocument/2006/extended-properties"_s);
        xml.writeTextElement(u"Application"_s, cleaned(properties.application));
        xml.writeEndElement();
    }));
    zip.add(u"xl/workbook.xml"_s, document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"workbook"_s);
        xml.writeDefaultNamespace(kMain);
        xml.writeNamespace(kRelations, u"r"_s);
        xml.writeStartElement(u"bookViews"_s);
        xml.writeEmptyElement(u"workbookView"_s);
        xml.writeEndElement();
        xml.writeStartElement(u"sheets"_s);
        for (qsizetype i = 0; i < sheets.size(); ++i) {
            xml.writeEmptyElement(u"sheet"_s);
            xml.writeAttribute(u"name"_s, sheets[i].name());
            xml.writeAttribute(u"sheetId"_s, QString::number(i + 1));
            xml.writeAttribute(kRelations, u"id"_s, u"rId%1"_s.arg(i + 1));
        }
        xml.writeEndElement();
        xml.writeEmptyElement(u"calcPr"_s);
        xml.writeAttribute(u"calcId"_s, u"191029"_s);
        xml.writeAttribute(u"fullCalcOnLoad"_s, u"1"_s);
        xml.writeEndElement();
    }));
    zip.add(u"xl/_rels/workbook.xml.rels"_s, document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"Relationships"_s);
        xml.writeDefaultNamespace(kPackageRelations);
        for (qsizetype i = 0; i < sheets.size(); ++i)
            relation(xml, u"rId%1"_s.arg(i + 1), kRelations + u"/worksheet"_s, u"worksheets/sheet%1.xml"_s.arg(i + 1));
        relation(xml, u"rId%1"_s.arg(sheets.size() + 1), kRelations + u"/styles"_s, u"styles.xml"_s);
        relation(xml, u"rId%1"_s.arg(sheets.size() + 2), kRelations + u"/sharedStrings"_s, u"sharedStrings.xml"_s);
        xml.writeEndElement();
    }));
    for (qsizetype i = 0; i < sheetData.size(); ++i)
        zip.add(u"xl/worksheets/sheet%1.xml"_s.arg(i + 1), sheetData[i]);
    zip.add(u"xl/styles.xml"_s, stylesXml(pools.styles));
    zip.add(u"xl/sharedStrings.xml"_s, document([&](QXmlStreamWriter& xml) {
        xml.writeStartElement(u"sst"_s);
        xml.writeDefaultNamespace(kMain);
        xml.writeAttribute(u"count"_s, QString::number(pools.stringUses));
        xml.writeAttribute(u"uniqueCount"_s, QString::number(pools.strings.size()));
        for (const QString& text : std::as_const(pools.strings)) {
            xml.writeStartElement(u"si"_s);
            xml.writeStartElement(u"t"_s);
            if (text != text.trimmed() || text.contains(u'\n'))
                xml.writeAttribute(u"xml:space"_s, u"preserve"_s);
            xml.writeCharacters(text);
            xml.writeEndElement();
            xml.writeEndElement();
        }
        xml.writeEndElement();
    }));
    return zip.finish();
}

} // namespace loom::reports
