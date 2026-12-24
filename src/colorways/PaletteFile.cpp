#include "colorways/PaletteFile.h"

#include "colorways/ColorDifferenceLocal.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringDecoder>
#include <QStringList>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr qsizetype kMaxFileSize = 16 * 1024 * 1024;
constexpr qsizetype kMaxTextLength = 4000;
constexpr int kJsonVersion = 1;

Error corrupt(const QString& message) { return {ErrorCode::CorruptData, message.toStdString()}; }
Error inLine(qsizetype line, const QString& message) { return corrupt(u"Line %1: %2"_s.arg(line).arg(message)); }
Error tooManyColors()
{
    return {ErrorCode::LimitExceeded, "The file has more than " + std::to_string(kMaxLibraryColors) + " colours."};
}

Result<QString> decodeText(QByteArray data)
{
    if (data.startsWith("\xEF\xBB\xBF"))
        data.remove(0, 3);
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless); // reports a cut-off end
    const QString text = decoder(data);
    if (decoder.hasError() || text.contains(QChar(0)))
        return corrupt(u"The file is not a UTF-8 text file."_s);
    return text;
}

/// One line without control characters: what line-based formats can hold.
QString singleLine(const std::string& text)
{
    QString line = QString::fromStdString(text);
    for (QChar& c : line) {
        if (c.category() == QChar::Other_Control)
            c = u' ';
    }
    return line.trimmed();
}

QString exportName(const LibraryColor& color)
{
    return singleLine(color.name.empty() ? color.code : color.name);
}

// ---------------------------------------------------------------------- GPL

Result<LibraryPalette> parseGpl(const QByteArray& data, const QString& fallbackName)
{
    const Result<QString> text = decodeText(data);
    if (!text)
        return text.error();
    const QStringList lines = text.value().split(u'\n');
    if (lines.front().trimmed() != u"GIMP Palette")
        return corrupt(u"This is not a GIMP palette: the first line is not “GIMP Palette”."_s);

    LibraryPalette palette;
    palette.name = fallbackName.toStdString();
    static const QRegularExpression entry(u"^\\s*(\\d{1,3})\\s+(\\d{1,3})\\s+(\\d{1,3})(?:\\s+(.*))?$"_s);
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty() || line.startsWith(u'#'))
            continue;
        if (palette.colors.empty() && line.startsWith(u"Name:")) {
            if (const QString name = line.sliced(5).trimmed(); !name.isEmpty())
                palette.name = name.toStdString();
            continue;
        }
        if (palette.colors.empty() && line.startsWith(u"Columns:"))
            continue;
        const QRegularExpressionMatch match = entry.match(line);
        if (!match.hasMatch())
            return inLine(i + 1, u"a colour must be three numbers and a name."_s);
        LibraryColor color;
        std::uint8_t* channels[] = {&color.color.r, &color.color.g, &color.color.b};
        for (int c = 0; c < 3; ++c) {
            const int value = match.captured(c + 1).toInt();
            if (value > 255)
                return inLine(i + 1, u"the numbers of a colour must not be above 255."_s);
            *channels[c] = static_cast<std::uint8_t>(value);
        }
        color.color.a = 255;
        const QString name = match.captured(4).trimmed();
        if (name.size() > kMaxTextLength)
            return inLine(i + 1, u"the name is too long."_s);
        color.name = name.toStdString();
        if (palette.colors.size() == kMaxLibraryColors)
            return tooManyColors();
        palette.colors.push_back(std::move(color));
    }
    return palette;
}

QByteArray formatGpl(const LibraryPalette& palette)
{
    QString text = u"GIMP Palette\nName: %1\nColumns: 0\n#\n"_s.arg(singleLine(palette.name));
    for (const LibraryColor& entry : palette.colors) {
        text += u"%1 %2 %3"_s.arg(int{entry.color.r}, 3).arg(int{entry.color.g}, 3).arg(int{entry.color.b}, 3);
        if (const QString name = exportName(entry); !name.isEmpty())
            text += u'\t' + name;
        text += u'\n';
    }
    return text.toUtf8();
}

// ---------------------------------------------------------------------- ASE

constexpr quint16 kAseColor = 0x0001;
constexpr quint16 kAseGroupStart = 0xC001;
constexpr quint16 kAseGroupEnd = 0xC002;

/// Big-endian reading that never leaves the data. After the first failure every
/// further read fails, too.
class AseReader {
public:
    explicit AseReader(QByteArrayView data) : m_data(data) {}

    [[nodiscard]] bool ok() const { return m_ok; }
    [[nodiscard]] bool atEnd() const { return m_data.isEmpty(); }

    QByteArrayView bytes(quint32 count)
    {
        if (!m_ok || static_cast<quint64>(m_data.size()) < count) {
            m_ok = false;
            return {};
        }
        const QByteArrayView head = m_data.first(static_cast<qsizetype>(count));
        m_data = m_data.sliced(static_cast<qsizetype>(count));
        return head;
    }
    template <typename T>
    T number()
    {
        const QByteArrayView raw = bytes(sizeof(T));
        return raw.isEmpty() ? T{} : qFromBigEndian<T>(raw.data());
    }
    double real() { return std::bit_cast<float>(number<quint32>()); }
    /// Length in UTF-16 units including the terminating zero, then the units.
    QString text()
    {
        const quint16 length = number<quint16>();
        const QByteArrayView raw = bytes(quint32{length} * 2);
        if (!m_ok || length == 0)
            return {};
        QStringDecoder decoder(QStringDecoder::Utf16BE, QStringConverter::Flag::Stateless);
        QString result = decoder(raw);
        if (decoder.hasError() || !result.endsWith(QChar(0)) || result.indexOf(QChar(0)) != result.size() - 1) {
            m_ok = false;
            return {};
        }
        result.chop(1);
        return result;
    }

private:
    QByteArrayView m_data;
    bool m_ok = true;
};

Result<LibraryPalette> parseAse(const QByteArray& data, const QString& fallbackName)
{
    AseReader file{QByteArrayView(data)};
    if (file.bytes(4) != QByteArrayView("ASEF", 4))
        return corrupt(u"This is not an Adobe Swatch Exchange file."_s);
    const auto version = file.number<quint16>();
    file.number<quint16>(); // minor version
    const auto blocks = file.number<quint32>();
    if (file.ok() && version != 1)
        return Error{ErrorCode::UnsupportedVersion, "This version of the Adobe Swatch Exchange format is not known."};

    LibraryPalette palette;
    palette.name = fallbackName.toStdString();
    bool named = false;
    for (quint32 i = 0; i < blocks; ++i) {
        const Error damaged = corrupt(u"The file is damaged at swatch %1."_s.arg(i + 1));
        const auto type = file.number<quint16>();
        AseReader block(file.bytes(file.number<quint32>()));
        if (!file.ok())
            return damaged;
        if (type == kAseGroupStart) {
            const QString name = block.text().trimmed();
            if (!block.ok() || name.size() > kMaxTextLength)
                return damaged;
            if (!std::exchange(named, true) && !name.isEmpty())
                palette.name = name.toStdString();
            continue;
        }
        if (type == kAseGroupEnd)
            continue;
        if (type != kAseColor)
            return damaged;

        LibraryColor color;
        const QString name = block.text();
        const QByteArrayView model = block.bytes(4);
        if (!block.ok() || name.size() > kMaxTextLength)
            return damaged;
        color.name = name.toStdString();
        const auto channel = [](double v) { return static_cast<std::uint8_t>(std::lround(v * 255.0)); };
        const auto isFraction = [](double v) { return v >= 0.0 && v <= 1.0; }; // false for NaN
        if (model == QByteArrayView("RGB ", 4)) {
            const double r = block.real();
            const double g = block.real();
            const double b = block.real();
            if (!block.ok() || !isFraction(r) || !isFraction(g) || !isFraction(b))
                return damaged;
            color.color = {channel(r), channel(g), channel(b), 255};
        } else if (model == QByteArrayView("LAB ", 4)) {
            const double l = block.real();
            const double a = block.real();
            const double b = block.real();
            if (!block.ok() || !isFraction(l) || !(std::abs(a) <= 128.0) || !(std::abs(b) <= 128.0))
                return damaged;
            color.color = localcolor::clampedSrgb({l * 100.0, a, b}, localcolor::White::D50);
        } else if (model.compare(QByteArrayView("Gray", 4), Qt::CaseInsensitive) == 0) {
            const double gray = block.real();
            if (!block.ok() || !isFraction(gray))
                return damaged;
            color.color = {channel(gray), channel(gray), channel(gray), 255};
        } else if (model == QByteArrayView("CMYK", 4)) {
            return Error{ErrorCode::UnsupportedFormat,
                         "The swatch \"" + color.name
                             + "\" is a CMYK colour. What it looks like depends on the printing process, so it cannot be "
                               "converted exactly. Save the swatches as RGB or Lab first."};
        } else {
            return damaged;
        }
        block.number<quint16>(); // global, spot or process colour
        if (!block.ok() || !block.atEnd())
            return damaged;
        if (palette.colors.size() == kMaxLibraryColors)
            return tooManyColors();
        palette.colors.push_back(std::move(color));
    }
    if (!file.ok() || !file.atEnd())
        return corrupt(u"The file is damaged: its length does not match its contents."_s);
    return palette;
}

class AseWriter {
public:
    template <typename T>
    void number(T value)
    {
        char raw[sizeof(T)];
        qToBigEndian(value, raw);
        m_data.append(raw, sizeof(T));
    }
    void real(float value) { number(std::bit_cast<quint32>(value)); }
    void text(const QString& text)
    {
        number(static_cast<quint16>(text.size() + 1));
        for (const QChar c : text)
            number(static_cast<quint16>(c.unicode()));
        number(quint16{0});
    }
    void raw(const char* four) { m_data.append(four, 4); }
    void block(quint16 type, const AseWriter& content)
    {
        number(type);
        number(static_cast<quint32>(content.m_data.size()));
        m_data.append(content.m_data);
    }
    [[nodiscard]] const QByteArray& data() const { return m_data; }

private:
    QByteArray m_data;
};

QByteArray formatAse(const LibraryPalette& palette)
{
    AseWriter file;
    file.raw("ASEF");
    file.number(quint16{1});
    file.number(quint16{0});
    file.number(static_cast<quint32>(palette.colors.size() + 2));
    AseWriter start;
    start.text(singleLine(palette.name).left(kMaxTextLength));
    file.block(kAseGroupStart, start);
    for (const LibraryColor& entry : palette.colors) {
        AseWriter color;
        color.text(exportName(entry).left(kMaxTextLength));
        color.raw("RGB ");
        for (const std::uint8_t value : {entry.color.r, entry.color.g, entry.color.b})
            color.real(static_cast<float>(value) / 255.0F);
        color.number(quint16{2}); // an ordinary colour, not a spot colour
        file.block(kAseColor, color);
    }
    file.block(kAseGroupEnd, {});
    return file.data();
}

// ---------------------------------------------------------------------- ACT

constexpr qsizetype kActTable = 256 * 3;

Result<LibraryPalette> parseAct(const QByteArray& data, const QString& fallbackName)
{
    if (data.size() != kActTable && data.size() != kActTable + 4)
        return corrupt(u"This is not an Adobe colour table: it must be 768 or 772 bytes long."_s);
    int count = 256;
    if (data.size() > kActTable) {
        count = qFromBigEndian<quint16>(data.constData() + kActTable);
        if (count < 1 || count > 256)
            return corrupt(u"The number of colours in the colour table is not valid."_s);
    }
    LibraryPalette palette;
    palette.name = fallbackName.toStdString();
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(data.constData());
    for (int i = 0; i < count; ++i)
        palette.colors.push_back({{bytes[i * 3], bytes[i * 3 + 1], bytes[i * 3 + 2], 255}, {}, {}, {}, {}});
    return palette;
}

QByteArray formatAct(const LibraryPalette& palette)
{
    QByteArray data(kActTable + 4, '\0');
    auto* bytes = reinterpret_cast<std::uint8_t*>(data.data());
    for (std::size_t i = 0; i < palette.colors.size(); ++i) {
        bytes[i * 3] = palette.colors[i].color.r;
        bytes[i * 3 + 1] = palette.colors[i].color.g;
        bytes[i * 3 + 2] = palette.colors[i].color.b;
    }
    qToBigEndian(static_cast<quint16>(palette.colors.size()), bytes + kActTable);
    qToBigEndian(quint16{0xFFFF}, bytes + kActTable + 2); // no transparent colour
    return data;
}

// ---------------------------------------------------------------------- CSV

struct CsvRow {
    qsizetype line = 1;
    QStringList fields;
};

/// RFC 4180. Quoted fields may contain separators, quotes and line breaks.
Result<QList<CsvRow>> splitCsv(const QString& text, QChar separator)
{
    QList<CsvRow> rows;
    CsvRow row;
    QString field;
    qsizetype line = 1;
    bool started = false; // the row has at least a character
    const auto endField = [&] { row.fields << std::exchange(field, {}); };
    const auto endRow = [&] {
        endField();
        if (started)
            rows << row;
        row = {line, {}};
        started = false;
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == u'\r' && i + 1 < text.size() && text[i + 1] == u'\n')
            continue;
        if (c == u'\n') {
            ++line;
            endRow();
        } else if (c == separator) {
            started = true;
            endField();
        } else if (c == u'"') {
            started = true;
            if (!field.isEmpty())
                return inLine(line, u"there is a quotation mark inside a field that does not start with one."_s);
            const qsizetype opened = line;
            for (++i;; ++i) {
                if (i >= text.size())
                    return inLine(opened, u"a quotation mark is never closed."_s);
                if (text[i] == u'"') {
                    if (i + 1 >= text.size() || text[i + 1] != u'"')
                        break;
                    ++i;
                }
                if (text[i] == u'\n')
                    ++line;
                field += text[i];
            }
            if (i + 1 < text.size() && text[i + 1] != separator && text[i + 1] != u'\n' && text[i + 1] != u'\r')
                return inLine(line, u"there is text after a closing quotation mark."_s);
        } else {
            started = true;
            field += c;
        }
    }
    if (started)
        endRow();
    return rows;
}

Result<LibraryPalette> parseCsv(const QByteArray& data, const QString& fallbackName)
{
    const Result<QString> text = decodeText(data);
    if (!text)
        return text.error();
    // Spreadsheets write semicolons in countries with a decimal comma.
    const QStringView firstLine = QStringView(text.value()).left(std::max<qsizetype>(0, text.value().indexOf(u'\n')));
    const QStringView probe = firstLine.isEmpty() ? QStringView(text.value()) : firstLine;
    const QChar separator = probe.count(u';') > probe.count(u',') ? u';' : u',';
    Result<QList<CsvRow>> split = splitCsv(text.value(), separator);
    if (!split)
        return split.error();
    QList<CsvRow> rows = std::move(split).value();

    enum Column { Code, Name, Hex, Supplier, Notes, ColumnCount };
    const QStringList titles{u"code"_s, u"name"_s, u"hex"_s, u"supplier"_s, u"notes"_s};
    std::array<qsizetype, ColumnCount> position{0, 1, 2, -1, -1};
    qsizetype width = 3;
    if (!rows.isEmpty()) {
        QStringList header;
        for (const QString& field : std::as_const(rows.front().fields))
            header << field.trimmed().toLower();
        if (header.contains(u"hex"_s)) {
            for (std::size_t i = 0; i < position.size(); ++i) {
                const QString& title = titles[static_cast<qsizetype>(i)];
                position[i] = header.indexOf(title);
                if (header.count(title) > 1)
                    return inLine(1, u"the column “%1” appears twice."_s.arg(title));
            }
            for (const QString& title : std::as_const(header)) {
                if (!titles.contains(title))
                    return inLine(1, u"the column “%1” is not known. Use code, name, hex, supplier and notes."_s.arg(title));
            }
            width = header.size();
            rows.removeFirst();
        }
    }

    LibraryPalette palette;
    palette.name = fallbackName.toStdString();
    if (rows.size() > static_cast<qsizetype>(kMaxLibraryColors))
        return tooManyColors();
    for (const CsvRow& row : std::as_const(rows)) {
        if (row.fields.size() != width)
            return inLine(row.line, u"there are %1 fields instead of %2."_s.arg(row.fields.size()).arg(width));
        for (const QString& field : row.fields) {
            if (field.size() > kMaxTextLength)
                return inLine(row.line, u"a text is too long."_s);
        }
        const auto field = [&](Column column) {
            const qsizetype at = position[static_cast<std::size_t>(column)];
            return at < 0 ? std::string() : row.fields[at].toStdString();
        };
        const QString hex = row.fields[position[Hex]].trimmed();
        const auto color = colorFromHex(hex.toStdString());
        if (!color)
            return inLine(row.line, u"“%1” is not a colour like #RRGGBB."_s.arg(hex.left(40)));
        palette.colors.push_back({*color, field(Name), field(Code), field(Supplier), field(Notes)});
    }
    palette.isBook = std::any_of(palette.colors.begin(), palette.colors.end(), [](const LibraryColor& c) {
        return !c.code.empty() || !c.supplier.empty() || !c.notes.empty();
    });
    return palette;
}

bool hasDetails(const LibraryPalette& palette)
{
    return std::any_of(palette.colors.begin(), palette.colors.end(),
                       [](const LibraryColor& c) { return !c.supplier.empty() || !c.notes.empty(); });
}

QByteArray formatCsv(const LibraryPalette& palette)
{
    const auto quoted = [](const std::string& text) {
        QString field = QString::fromStdString(text);
        const bool special = std::any_of(field.begin(), field.end(), [](QChar c) {
            return c == u',' || c == u';' || c == u'"' || c == u'\n' || c == u'\r';
        });
        if (special)
            field = u'"' + field.replace(u'"', u"\"\""_s) + u'"';
        return field;
    };
    const bool details = hasDetails(palette);
    QString text = details ? u"code,name,hex,supplier,notes\r\n"_s : u"code,name,hex\r\n"_s;
    for (const LibraryColor& entry : palette.colors) {
        text += quoted(entry.code) + u',' + quoted(entry.name) + u',' + QString::fromStdString(toHex(entry.color));
        if (details)
            text += u',' + quoted(entry.supplier) + u',' + quoted(entry.notes);
        text += u"\r\n"_s;
    }
    return "\xEF\xBB\xBF" + text.toUtf8(); // without the mark Excel assumes another encoding
}

// --------------------------------------------------------------------- JSON

Result<LibraryPalette> parseJson(const QByteArray& data, const QString& fallbackName)
{
    QJsonParseError problem;
    const QJsonDocument document = QJsonDocument::fromJson(data, &problem);
    if (problem.error != QJsonParseError::NoError)
        return corrupt(u"The JSON text is not valid at byte %1: %2."_s.arg(problem.offset).arg(problem.errorString()));
    const QJsonObject root = document.object();
    if (root[u"format"_s].toString() != u"loompixel-palette")
        return corrupt(u"This JSON file is not a LoomPixel palette."_s);
    const QJsonValue version = root[u"version"_s];
    if (!version.isDouble() || version.toInt() < 1)
        return corrupt(u"The palette file does not state its version."_s);
    if (version.toInt() > kJsonVersion)
        return Error{ErrorCode::UnsupportedVersion, "The palette file was written by a newer version of LoomPixel."};

    // Missing texts are empty; anything other than text is an error.
    bool valid = true;
    const auto text = [&valid](const QJsonObject& object, const QString& key) {
        const QJsonValue value = object[key];
        const QString result = value.toString();
        valid = valid && (value.isUndefined() || value.isString()) && result.size() <= kMaxTextLength;
        return result.toStdString();
    };
    LibraryPalette palette;
    palette.name = text(root, u"name"_s);
    if (palette.name.empty())
        palette.name = fallbackName.toStdString();
    palette.notes = text(root, u"notes"_s);
    const QJsonValue book = root[u"colorBook"_s];
    palette.isBook = book.toBool();
    if (!valid || !root[u"colors"_s].isArray() || !(book.isUndefined() || book.isBool()))
        return corrupt(u"The palette file has values of the wrong kind."_s);
    const QJsonArray colors = root[u"colors"_s].toArray();
    if (colors.size() > static_cast<qsizetype>(kMaxLibraryColors))
        return tooManyColors();
    for (qsizetype i = 0; i < colors.size(); ++i) {
        const QJsonObject object = colors[i].toObject();
        const auto color = colorFromHex(object[u"hex"_s].toString().toStdString());
        palette.colors.push_back({color.value_or(kBlack), text(object, u"name"_s), text(object, u"code"_s),
                                  text(object, u"supplier"_s), text(object, u"notes"_s)});
        if (!color || !valid)
            return corrupt(u"Colour %1 is not valid."_s.arg(i + 1));
    }
    return palette;
}

QByteArray formatJson(const LibraryPalette& palette)
{
    QJsonArray colors;
    for (const LibraryColor& entry : palette.colors) {
        QJsonObject object{{u"hex"_s, QString::fromStdString(toHex(entry.color))}};
        const auto add = [&object](const QString& key, const std::string& value) {
            if (!value.empty())
                object[key] = QString::fromStdString(value);
        };
        add(u"name"_s, entry.name);
        add(u"code"_s, entry.code);
        add(u"supplier"_s, entry.supplier);
        add(u"notes"_s, entry.notes);
        colors.append(object);
    }
    const QJsonObject root{{u"format"_s, u"loompixel-palette"_s}, {u"version"_s, kJsonVersion},
                           {u"name"_s, QString::fromStdString(palette.name)}, {u"colorBook"_s, palette.isBook},
                           {u"notes"_s, QString::fromStdString(palette.notes)}, {u"colors"_s, colors}};
    return QJsonDocument(root).toJson();
}

} // namespace

std::optional<PaletteFormat> paletteFormatFromPath(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == u"gpl")
        return PaletteFormat::Gpl;
    if (suffix == u"ase")
        return PaletteFormat::Ase;
    if (suffix == u"act")
        return PaletteFormat::Act;
    if (suffix == u"csv")
        return PaletteFormat::Csv;
    if (suffix == u"json")
        return PaletteFormat::Json;
    return std::nullopt;
}

Result<LibraryPalette> parsePalette(const QByteArray& data, PaletteFormat format, const QString& fallbackName)
{
    if (data.size() > kMaxFileSize)
        return Error{ErrorCode::LimitExceeded, "The palette file is too large."};
    Result<LibraryPalette> palette = [&]() -> Result<LibraryPalette> {
        switch (format) {
        case PaletteFormat::Gpl: return parseGpl(data, fallbackName);
        case PaletteFormat::Ase: return parseAse(data, fallbackName);
        case PaletteFormat::Act: return parseAct(data, fallbackName);
        case PaletteFormat::Csv: return parseCsv(data, fallbackName);
        case PaletteFormat::Json: return parseJson(data, fallbackName);
        }
        return Error{ErrorCode::UnsupportedFormat, "This palette format is not known."};
    }();
    if (palette && palette.value().colors.empty())
        return corrupt(u"The file contains no colours."_s);
    return palette;
}

Result<QByteArray> formatPalette(const LibraryPalette& palette, PaletteFormat format)
{
    if (palette.colors.empty())
        return Error{ErrorCode::InvalidArgument, "The palette has no colours."};
    if (format == PaletteFormat::Act && palette.colors.size() > 256)
        return Error{ErrorCode::LimitExceeded, "An Adobe colour table holds up to 256 colours. Choose another format."};
    if (format != PaletteFormat::Csv && format != PaletteFormat::Json
        && std::any_of(palette.colors.begin(), palette.colors.end(), [](const LibraryColor& c) { return c.color.a != 255; }))
        return Error{ErrorCode::UnsupportedFormat,
                     "This format cannot store semi-transparent colours. Use CSV or JSON for this palette."};
    switch (format) {
    case PaletteFormat::Gpl: return formatGpl(palette);
    case PaletteFormat::Ase: return formatAse(palette);
    case PaletteFormat::Act: return formatAct(palette);
    case PaletteFormat::Csv: return formatCsv(palette);
    case PaletteFormat::Json: return formatJson(palette);
    }
    return Error{ErrorCode::UnsupportedFormat, "This palette format is not known."};
}

std::string lossOnExport(const LibraryPalette& palette, PaletteFormat format)
{
    const auto any = [&palette](auto condition) {
        return std::any_of(palette.colors.begin(), palette.colors.end(), condition);
    };
    const bool details = hasDetails(palette) || !palette.notes.empty();
    switch (format) {
    case PaletteFormat::Gpl:
    case PaletteFormat::Ase:
        if (details || any([](const LibraryColor& c) { return !c.code.empty() && !c.name.empty(); }))
            return "This format stores names and colours only. Codes, suppliers and notes were left out.";
        return {};
    case PaletteFormat::Act:
        if (details || any([](const LibraryColor& c) { return !c.code.empty() || !c.name.empty(); }))
            return "This format stores colours only. Names and all other texts were left out.";
        return {};
    case PaletteFormat::Csv:
        return palette.notes.empty() ? std::string() : "This format has no place for the notes about the whole palette.";
    case PaletteFormat::Json:
        return {};
    }
    return {};
}

Result<LibraryPalette> readPaletteFile(const QString& path)
{
    const auto format = paletteFormatFromPath(path);
    if (!format)
        return Error{ErrorCode::UnsupportedFormat, "Palettes can be read from .gpl, .ase, .act, .csv and .json files."};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return Error{file.exists() ? ErrorCode::ReadFailed : ErrorCode::FileNotFound, file.errorString().toStdString()};
    const QByteArray data = file.read(kMaxFileSize + 1);
    if (file.error() != QFileDevice::NoError)
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    return parsePalette(data, *format, QFileInfo(path).completeBaseName());
}

Status writePaletteFile(const LibraryPalette& palette, const QString& path, PaletteFormat format)
{
    const Result<QByteArray> data = formatPalette(palette, format);
    if (!data)
        return data.error();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data.value()) != data.value().size() || !file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom
