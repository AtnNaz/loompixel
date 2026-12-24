#include "Archive.h"

#include "rapport/Rapport.h"
#include "reports/ReportContent.h"
#include "reports/ReportLayout.h"
#include "reports/ReportLibrary.h"
#include "reports/ReportOutput.h"
#include "reports/ReportTemplate.h"
#include "reports/ReportWorkbook.h"
#include "reports/XlsxWriter.h"
#include "reports/ZipWriter.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QPrinter>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTransform>
#include <QXmlStreamReader>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace loom;
using namespace loom::reports;
using namespace Qt::StringLiterals;

namespace {

constexpr Rgba8 kRed{200, 30, 40, 255};
constexpr Rgba8 kBlue{20, 60, 180, 255};
constexpr Rgba8 kGold{220, 180, 40, 255};

/// 1000 x 500 pixels of 1 x 0.5 mm: half red, 30 % blue, 20 % gold.
DocumentState design()
{
    DocumentState state = DocumentState::create({1000, 500}, kRed);
    for (int y = 0; y < 500; ++y) {
        state.layers[0].pixels.fillSpan(y, 500, 800, kBlue);
        state.layers[0].pixels.fillSpan(y, 800, 1000, kGold);
    }
    state.properties = {25.4, 50.8, LengthUnit::Millimeter};
    state.metadata = {"Uşak Halısı", "Ayşe Yılmaz", "", "2026-12-01T10:00:00Z"};
    state.palette.entries = {{kRed, "Kırmızı"}, {kBlue, "Indigo"}};
    return state;
}

production::ProductionData carpet()
{
    using namespace production;
    ProductionData data;
    data.construction = Construction::PileCarpet;
    data.yarns = {{1, "Wool", 2.0, DensityUnit::Nm, 10.0}, {2, "Cotton", 20.0, DensityUnit::Ne, 4.0}};
    data.assign(kRed, 1);
    data.assign(kBlue, 2);
    data.assign(kGold, 1);
    data.tuftDensity = 25.0;
    data.tuftUnit = AreaDensityUnit::PerSquareCentimetre;
    data.pileHeight = 10.0;
    data.backLength = 3.0;
    data.warpDensity = 5.0;
    data.warpCrimp = 4.0;
    data.warpYarn = 2;
    data.weftDensity = 4.0;
    data.weftCrimp = 2.0;
    data.weftYarn = 2;
    data.waste = 5.0;
    data.pieces = 4.0;
    data.currency = "EUR";
    return data;
}

ReportContentPtr contentOf(DocumentState state, const production::ProductionData& data = {})
{
    production::setProductionData(state, data);
    const ReportInfo info{u"usak.loompixel"_s, u"LoomPixel Test"_s, QDateTime(QDate(2026, 12, 24), QTime(10, 0)), QLocale::c()};
    Result<ReportContentPtr> content = collectContent(std::move(state), info);
    EXPECT_TRUE(content.ok());
    return content.value();
}

ReportTemplate templateWith(const QList<ReportBlock>& blocks)
{
    ReportTemplate report;
    report.name = u"Test"_s;
    report.margins = {10.0, 10.0, 10.0, 10.0};
    report.blocks = blocks;
    return report;
}
ReportBlock blockOf(BlockType type)
{
    ReportBlock block;
    block.type = type;
    return block;
}

ReportDocument laidOut(const ReportTemplate& report, const ReportContentPtr& content)
{
    Result<ReportDocument> document = layoutReport(report, content);
    EXPECT_TRUE(document.ok());
    return document.value();
}

QString textOf(const ReportPage& page)
{
    QStringList lines;
    for (const TextLine& line : page.lines)
        lines << line.text;
    return lines.join(u'\n');
}
QString textOf(const ReportDocument& document)
{
    QStringList pages;
    for (const ReportPage& page : document.pages)
        pages << textOf(page);
    return pages.join(u'\n');
}

/// Smallest rectangle around all pixels close to `color`.
QRect extentOf(const QImage& image, QColor color)
{
    QRect extent;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (std::abs(c.red() - color.red()) + std::abs(c.green() - color.green()) + std::abs(c.blue() - color.blue()) < 30)
                extent |= QRect(x, y, 1, 1);
        }
    }
    return extent;
}

// --------------------------------------------------------------- templates

TEST(ReportTemplate, SurvivesStorage)
{
    ReportTemplate report = templateWith({blockOf(BlockType::Title), blockOf(BlockType::DesignPreview)});
    report.name = u"Müşteri föyü"_s;
    report.pageSize = u"Custom"_s;
    report.customSize = {500.0, 700.5};
    report.landscape = true;
    report.header[1] = u"{title}"_s;
    report.footer[2] = u"{page}/{pages}"_s;
    report.blocks[1].trueToScale = true;
    report.blocks[1].reduction = 2.5;
    report.blocks[1].overlap = 10.0;
    report.blocks[0].text = u"Line\nİkinci satır"_s;
    const Result<ReportTemplate> read = templateFromJson(templateToJson(report));
    ASSERT_TRUE(read.ok());
    EXPECT_EQ(read.value(), report);
    EXPECT_EQ(report.paperSize(), QSizeF(700.5, 500.0));
}

TEST(ReportTemplate, EveryBuiltInOneIsValidAndDifferent)
{
    QSet<QString> names;
    for (const ReportTemplate& report : builtInTemplates()) {
        EXPECT_EQ(normalized(report), report);
        EXPECT_EQ(templateFromJson(templateToJson(report)).value(), report);
        names << report.name;
    }
    EXPECT_EQ(names.size(), builtInTemplates().size());
}

TEST(ReportTemplate, DistrustsFiles)
{
    EXPECT_EQ(templateFromJson("").error().code, ErrorCode::CorruptData);
    EXPECT_EQ(templateFromJson("{\"format\":\"loompixel-pattern\",\"version\":1}").error().code, ErrorCode::CorruptData);
    EXPECT_EQ(templateFromJson("{\"format\":\"loompixel-report\",\"version\":2,\"name\":\"x\"}").error().code,
              ErrorCode::UnsupportedVersion);
    EXPECT_EQ(templateFromJson("{\"format\":\"loompixel-report\",\"version\":1,\"name\":\" \"}").error().code, ErrorCode::CorruptData);
    const Result<ReportTemplate> read = templateFromJson(R"({"format":"loompixel-report","version":1,"name":"x","pageSize":"Z9",
        "margins":[90,-5,300,"a"],"header":"no","blocks":[{"type":"virus"},7,{"type":"palette","columns":-3},
        {"type":"design","reduction":0,"overlap":1e9},{"type":"repeat","repeatsX":2000000000}]})");
    ASSERT_TRUE(read.ok());
    const ReportTemplate& report = read.value();
    EXPECT_EQ(report.pageSize, u"A4"_s);
    EXPECT_NEAR(report.margins.left() + report.margins.right(), 210.0 - kMinContentSide, 1e-9);
    EXPECT_EQ(report.margins.top(), 0.0);
    ASSERT_EQ(report.blocks.size(), 3);
    EXPECT_EQ(report.blocks[0].columns, 1);
    EXPECT_EQ(report.blocks[1].reduction, 0.1);
    EXPECT_EQ(report.blocks[1].overlap, 30.0);
    EXPECT_EQ(report.blocks[2].repeatsX, 20);
}

TEST(ReportLibrary, SavesRenamesAndRemoves)
{
    const QTemporaryDir folder;
    StoredTemplate stored{{}, templateWith({blockOf(BlockType::Palette)})};
    ASSERT_TRUE(saveTemplate(stored, folder.path()).ok());
    stored.report.name = u"Renamed"_s;
    ASSERT_TRUE(saveTemplate(stored, folder.path()).ok());
    QFile broken(folder.filePath(u"broken.json"_s));
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly));
    broken.write("{");
    broken.close();

    const qsizetype builtIn = builtInTemplates().size();
    QList<StoredTemplate> all = loadTemplates(folder.path());
    ASSERT_EQ(all.size(), builtIn + 1);
    EXPECT_TRUE(all.first().builtIn());
    EXPECT_EQ(all.last().report, stored.report);
    EXPECT_EQ(freeTemplateName(all, u"renamed"_s), u"renamed (2)"_s);
    EXPECT_FALSE(removeTemplate(all.first()).ok());
    EXPECT_TRUE(removeTemplate(all.last()).ok());
    EXPECT_EQ(loadTemplates(folder.path()).size(), builtIn);
}

// ---------------------------------------------------------------- pictures

TEST(ReportPicture, FullSizeKeepsEveryColour)
{
    DocumentState state = DocumentState::create({40, 30}, kTransparent);
    state.layers[0].pixels.fillSpan(3, 5, 9, kBlue);
    state.layers[0].pixels.fillSpan(4, 5, 9, {0, 0, 0, 51});
    state.colorways = {{7, "Night", "", {{kBlue, kGold}}}};
    const ReportContentPtr content = contentOf(state);
    const QImage image = renderPicture(*content, {{5, 3, 10, 4}}, {5000, 5000});
    ASSERT_EQ(image.size(), QSize(10, 4)); // never more than the source has
    EXPECT_EQ(image.pixelColor(3, 0), QColor(20, 60, 180));
    EXPECT_EQ(image.pixelColor(4, 0), QColor(Qt::white));
    EXPECT_EQ(image.pixelColor(0, 1), QColor(204, 204, 204)); // 20 % black on paper
    EXPECT_EQ(renderPicture(*content, {{5, 3, 10, 4}, 7}, {10, 4}).pixelColor(0, 0), QColor(220, 180, 40));
}

TEST(ReportPicture, ReducingAverages)
{
    DocumentState state = DocumentState::create({64, 64}, kWhite);
    for (int y = 0; y < 64; ++y) {
        for (int x = y % 2; x < 64; x += 2)
            state.layers[0].pixels.fillSpan(y, x, x + 1, kBlack);
    }
    const QImage image = renderPicture(*contentOf(state), {{0, 0, 64, 64}}, {32, 32});
    ASSERT_EQ(image.size(), QSize(32, 32));
    EXPECT_NEAR(image.pixelColor(10, 10).red(), 127, 2);
}

TEST(ReportPicture, RepeatFollowsTheArrangement)
{
    DocumentState state = DocumentState::create({20, 10}, kRed);
    state.layers[0].pixels.fillSpan(2, 3, 5, kBlue);
    state.rapport.shiftMode = RapportShift::HalfDrop;
    state.rapport.mirrorX = true;
    const ReportContentPtr content = contentOf(state);
    const Rect area = repeatArea(*content, 3, 2);
    EXPECT_EQ(area.size(), (Size{60, 20}));
    const QImage image = renderPicture(*content, {area, 0, true}, {60, 20});
    ASSERT_EQ(image.size(), QSize(60, 20));
    const RapportLayout layout(state.rapport, state.size);
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < 60; ++x) {
            const Rgba8 c = state.layers[0].pixels.pixel(layout.locate({area.x + x, area.y + y}).pixel.x,
                                                         layout.locate({area.x + x, area.y + y}).pixel.y);
            ASSERT_EQ(image.pixelColor(x, y), QColor(c.r, c.g, c.b)) << x << ", " << y;
        }
    }
}

// ------------------------------------------------------------------ layout

TEST(ReportLayout, TrueToScaleHasThePhysicalSize)
{
    DocumentState state = DocumentState::create({100, 100}, kRed);
    state.properties = {25.4, 50.8, LengthUnit::Millimeter}; // 100 mm x 50 mm
    ReportBlock block = blockOf(BlockType::DesignPreview);
    block.trueToScale = true;
    const ReportContentPtr content = contentOf(state);
    ReportDocument document = laidOut(templateWith({block}), content);
    ASSERT_EQ(document.pages.size(), 1);
    ASSERT_EQ(document.pages[0].pictures.size(), 1);
    EXPECT_NEAR(document.pages[0].pictures[0].target.width(), dotsFromMm(100.0), 1e-6);
    EXPECT_NEAR(document.pages[0].pictures[0].target.height(), dotsFromMm(50.0), 1e-6);
    // At 254 dpi a millimetre is 10 pixels.
    const QImage image = pageImage(document, 0, 254.0);
    ASSERT_EQ(image.size(), QSize(2100, 2970));
    const QRect extent = extentOf(image, QColor(200, 30, 40));
    EXPECT_NEAR(extent.left(), 100, 3);
    EXPECT_NEAR(extent.width(), 1000, 4);
    EXPECT_NEAR(extent.height(), 500, 4);

    block.reduction = 4.0;
    document = laidOut(templateWith({block}), content);
    EXPECT_NEAR(document.pages[0].pictures[0].target.width(), dotsFromMm(25.0), 1e-6);
    EXPECT_TRUE(textOf(document).contains(u"Scale 1:4"_s));
}

TEST(ReportLayout, LargeDesignsAreTiledWithoutGaps)
{
    // 1000 mm x 250 mm on A4 with 10 mm margins.
    ReportBlock block = blockOf(BlockType::DesignPreview);
    block.trueToScale = true;
    for (const double overlap : {0.0, 12.0}) {
        block.overlap = overlap;
        const ReportDocument document = laidOut(templateWith({blockOf(BlockType::Title), block, blockOf(BlockType::Metadata)}),
                                                contentOf(design()));
        // Sheets are 190 mm wide less 6 mm for marks on both sides. The height
        // of 250 mm fits beside the marks and the line above.
        const double sheet = 178.0;
        const int count = static_cast<int>(std::ceil((1000.0 - overlap) / (sheet - overlap)));
        ASSERT_EQ(document.pages.size(), 1 + count + 1);
        double covered = 0.0;
        for (int i = 0; i < count; ++i) {
            const ReportPage& page = document.pages[1 + i];
            ASSERT_EQ(page.pictures.size(), 1);
            const Picture& picture = page.pictures[0];
            EXPECT_NEAR(picture.target.width(), dotsFromMm(1000.0), 1e-6);
            EXPECT_NEAR(picture.target.height(), dotsFromMm(250.0), 1e-6);
            const double begin = picture.clip.left() - picture.target.left();
            EXPECT_NEAR(begin, i == 0 ? 0.0 : covered - dotsFromMm(overlap), 1e-6);
            covered = picture.clip.right() - picture.target.left();
            EXPECT_EQ(page.strokes.size(), 8); // two marks at each corner
            // The mark on the right is where the next sheet begins.
            const double cut = page.strokes[2].line.x1() - picture.target.left();
            EXPECT_NEAR(cut, i + 1 < count ? dotsFromMm((i + 1) * (sheet - overlap)) : dotsFromMm(1000.0), 1e-6);
            for (const Stroke& stroke : page.strokes) {
                const QRectF mark = QRectF(stroke.line.p1(), stroke.line.p2()).normalized().adjusted(-1, -1, 1, 1);
                EXPECT_FALSE(mark.intersects(picture.clip));
                EXPECT_TRUE(QRectF(dotsFromMm(10.0), dotsFromMm(10.0), dotsFromMm(190.0), dotsFromMm(277.0)).contains(mark));
            }
            EXPECT_TRUE(textOf(page).contains(u"Sheet %1 of %2"_s.arg(i + 1).arg(count)));
        }
        EXPECT_NEAR(covered, dotsFromMm(1000.0), 1e-6);
    }
}

TEST(ReportLayout, TablesRepeatTheirTitlesAndLoseNoRow)
{
    DocumentState state = DocumentState::create({200, 1}, kWhite);
    for (int x = 0; x < 200; ++x)
        state.layers[0].pixels.fillSpan(0, x, x + 1, {static_cast<std::uint8_t>(x), 7, 7, 255});
    ReportBlock block = blockOf(BlockType::ColorStatistics);
    block.rows = 200;
    const ReportDocument document = laidOut(templateWith({block}), contentOf(state));
    ASSERT_GT(document.pages.size(), 2);
    for (const ReportPage& page : document.pages)
        EXPECT_EQ(textOf(page).count(u"Pixels"_s), 1);
    const QString text = textOf(document);
    for (int x = 0; x < 200; ++x)
        EXPECT_EQ(text.count(QString::fromStdString(toHex({static_cast<std::uint8_t>(x), 7, 7, 255}))), 1);
    EXPECT_EQ(text.count(u"0.50 %"_s), 200);

    block.rows = 50;
    const QString shorter = textOf(laidOut(templateWith({block}), contentOf(state)));
    EXPECT_TRUE(shorter.contains(u"150 more colours"_s));
    EXPECT_TRUE(shorter.contains(u"75.00 %"_s));
}

TEST(ReportLayout, LongTextsFlowOverPagesInsideTheMargins)
{
    QStringList words;
    for (int i = 0; i < 6000; ++i)
        words << u"şerit%1"_s.arg(i);
    ReportBlock block = blockOf(BlockType::FreeText);
    block.text = words.join(u' ') + u"\n\n"_s + QString(3000, u'W'); // one word wider than the page
    ReportTemplate report = templateWith({block});
    report.header[0] = u"Top"_s;
    report.footer[0] = u"Bottom"_s;
    const ReportDocument document = laidOut(report, contentOf(design()));
    ASSERT_GT(document.pages.size(), 3);
    QString all;
    for (const ReportPage& page : document.pages) {
        for (const TextLine& line : page.lines) {
            EXPECT_GE(line.baseline.x(), dotsFromMm(10.0) - 1e-6);
            EXPECT_GE(line.baseline.y(), dotsFromMm(10.0));
            EXPECT_LE(line.baseline.y(), dotsFromMm(287.0));
            if (line.text != "Top"_L1 && line.text != "Bottom"_L1)
                all += line.text + u' ';
        }
    }
    const QStringList found = all.split(u' ', Qt::SkipEmptyParts);
    EXPECT_EQ(found.mid(0, words.size()), words);
    EXPECT_EQ(found.mid(words.size()).join(QString()), QString(3000, u'W'));
}

TEST(ReportLayout, ARowTallerThanAPageIsDivided)
{
    DocumentState state = design();
    QStringList lines;
    for (int i = 0; i < 300; ++i)
        lines << u"note %1."_s.arg(i);
    state.metadata.notes = lines.join(u'\n').toStdString();
    const ReportDocument document = laidOut(templateWith({blockOf(BlockType::Metadata)}), contentOf(state));
    EXPECT_GE(document.pages.size(), 4);
    const QString text = textOf(document);
    for (const QString& line : std::as_const(lines))
        EXPECT_EQ(text.count(line), 1);
}

TEST(ReportLayout, FillsPlaceholdersOnce)
{
    DocumentState state = design();
    state.metadata.title = "{date} {page}";
    ReportBlock text = blockOf(BlockType::FreeText);
    text.text = u"{title}|{author}|{file}|{unknown}|{"_s;
    ReportTemplate report = templateWith({text, blockOf(BlockType::PageBreak), blockOf(BlockType::PageBreak), text});
    report.header[1] = u"{title}"_s;
    report.footer[2] = u"Page {page} of {pages}"_s;
    const ReportDocument document = laidOut(report, contentOf(state));
    ASSERT_EQ(document.pages.size(), 2); // two breaks in a row leave no empty page
    EXPECT_TRUE(textOf(document.pages[0]).contains(u"{date} {page}|Ayşe Yılmaz|usak.loompixel|{unknown}|{"_s));
    EXPECT_TRUE(textOf(document.pages[1]).contains(u"Page 2 of 2"_s));
    EXPECT_TRUE(textOf(document.pages[1]).endsWith(u"{date} {page}\nPage 2 of 2"_s));
}

TEST(ReportLayout, StopsWhenTooLongOrCancelled)
{
    DocumentState state = design();
    state.properties = {0.1, 0.1, LengthUnit::Meter};
    ReportBlock block = blockOf(BlockType::DesignPreview);
    block.trueToScale = true;
    EXPECT_EQ(layoutReport(templateWith({block}), contentOf(state)).error().code, ErrorCode::LimitExceeded);

    ReportBlock text = blockOf(BlockType::FreeText);
    text.text = QString(90000, u'\n');
    const ReportContentPtr content = contentOf(design());
    EXPECT_EQ(layoutReport(templateWith({text}), content).error().code, ErrorCode::LimitExceeded);

    OperationContext cancelled;
    cancelled.cancelled = [] { return true; };
    EXPECT_EQ(layoutReport(templateWith({}), content, cancelled).error().code, ErrorCode::Cancelled);
}

TEST(ReportLayout, EveryBlockCopesWithAnEmptyDesign)
{
    ReportTemplate report = templateWith({});
    for (const BlockType type : allBlockTypes()) {
        report.blocks << blockOf(type);
        EXPECT_FALSE(blockTypeName(type).isEmpty());
    }
    DocumentState state = DocumentState::create({1, 1}, kTransparent);
    const ReportContentPtr content = contentOf(state);
    const ReportDocument document = laidOut(report, content);
    EXPECT_TRUE(textOf(document).contains(u"The design has no colourways."_s));
    for (qsizetype i = 0; i < document.pages.size(); ++i)
        EXPECT_FALSE(pageImage(document, i, 40.0).isNull());
    // The smallest paper with the widest margins.
    report.pageSize = u"Custom"_s;
    report.customSize = {50.0, 50.0};
    report.margins = {100.0, 100.0, 100.0, 100.0};
    EXPECT_FALSE(laidOut(report, contentOf(design(), carpet())).pages.isEmpty());
}

TEST(ReportLayout, YarnTableSaysWhereValuesComeFrom)
{
    ReportBlock block = blockOf(BlockType::YarnConsumption);
    const QString full = textOf(laidOut(templateWith({block}), contentOf(design(), carpet())));
    for (const QString& expected : {u"Entered by the user"_s, u"Calculated estimate"_s, u"2 × 10 mm + 3 mm = 23 mm"_s, u"Assumptions"_s,
                                    u"359.4 g"_s}) // red: 718.75 m of 500 tex
        EXPECT_TRUE(full.contains(expected)) << qPrintable(expected);
    const QString empty = textOf(laidOut(templateWith({block}), contentOf(design())));
    EXPECT_TRUE(empty.contains(u"Not available"_s));
    EXPECT_TRUE(empty.contains(u"enter the pile height"_s));
    EXPECT_FALSE(empty.contains(u" kg"_s));

    DocumentState newer = design();
    newer.extensions["production"] = "{\"version\":9}";
    ReportInfo info;
    info.locale = QLocale::c();
    const ReportContentPtr content = collectContent(newer, info).value();
    EXPECT_TRUE(textOf(laidOut(templateWith({block}), content)).contains(u"newer version"_s));
}

// ------------------------------------------------------------ PDF, printing


/// Follows the transformations of a page's content stream to its pictures. In
/// points, from the bottom left corner.
QList<QRectF> imagesIn(const QByteArray& stream)
{
    QList<QRectF> images;
    QList<QTransform> stack;
    QTransform current;
    QList<double> numbers;
    for (const QByteArray& token : stream.simplified().split(' ')) {
        bool isNumber = false;
        const double value = token.toDouble(&isNumber);
        if (isNumber) {
            numbers << value;
            continue;
        }
        if (token == "q") {
            stack << current;
        } else if (token == "Q" && !stack.isEmpty()) {
            current = stack.takeLast();
        } else if (token == "cm" && numbers.size() >= 6) {
            const QList<double> m = numbers.last(6);
            current = QTransform(m[0], m[1], m[2], m[3], m[4], m[5]) * current;
        } else if (token.startsWith("/Im")) {
            images << current.mapRect(QRectF(0, 0, 1, 1));
        }
        numbers.clear();
    }
    return images;
}

TEST(ReportPdf, KeepsScaleTextAndColours)
{
    DocumentState state = DocumentState::create({100, 100}, kRed);
    state.properties = {25.4, 50.8, LengthUnit::Millimeter};
    ReportBlock picture = blockOf(BlockType::DesignPreview);
    picture.trueToScale = true;
    ReportBlock text = blockOf(BlockType::FreeText);
    text.text = u"İĞŞ ığş çöü"_s;
    const ReportDocument document = laidOut(templateWith({picture, blockOf(BlockType::PageBreak), text}), contentOf(state));
    QBuffer buffer;
    ASSERT_TRUE(buffer.open(QIODevice::WriteOnly));
    ASSERT_TRUE(writePdf(document, buffer).ok());
    const QByteArray pdf = buffer.data();
    EXPECT_TRUE(pdf.startsWith("%PDF-"));
    EXPECT_EQ(pdf.count("/MediaBox [0 0 595"), 2);
    EXPECT_FALSE(pdf.contains("DCTDecode")); // JPEG would change the colours

    QList<QRectF> images;
    bool hasRed = false;
    QByteArray unicode = pdf.toUpper(); // the tables may be stored either way
    for (const QByteArray& stream : loom::test::pdfStreams(pdf)) {
        images << imagesIn(stream);
        hasRed = hasRed || stream == QByteArray("\xC8\x1E\x28").repeated(100 * 100);
        if (stream.contains("begincmap"))
            unicode += stream.toUpper();
    }
    ASSERT_EQ(images.size(), 1);
    EXPECT_NEAR(images[0].width(), 100.0 / 25.4 * 72.0, 0.01);
    EXPECT_NEAR(images[0].height(), 50.0 / 25.4 * 72.0, 0.01);
    EXPECT_NEAR(images[0].left(), 10.0 / 25.4 * 72.0, 0.01);
    EXPECT_TRUE(hasRed);
    for (const char* code : {"<0130>", "<011E>", "<015E>", "<0131>", "<011F>", "<015F>"})
        EXPECT_TRUE(unicode.contains(code)) << code; // text can be searched and copied
}

TEST(ReportPdf, FailedExportKeepsTheOldFile)
{
    const QTemporaryDir folder;
    const QString path = folder.filePath(u"rapor ş.pdf"_s);
    const ReportDocument document = laidOut(templateWith({blockOf(BlockType::Title)}), contentOf(design()));
    ASSERT_TRUE(exportPdf(document, path).ok());
    const qint64 size = QFile(path).size();
    EXPECT_GT(size, 500);
    OperationContext cancelled;
    cancelled.cancelled = [] { return true; };
    EXPECT_EQ(exportPdf(document, path, cancelled).error().code, ErrorCode::Cancelled);
    EXPECT_EQ(QFile(path).size(), size);
    EXPECT_EQ(exportPdf(document, folder.filePath(u"none/x.pdf"_s)).error().code, ErrorCode::WriteFailed);
}

TEST(ReportPrint, PrintsTheChosenPagesAtPhysicalSize)
{
    DocumentState state = DocumentState::create({100, 100}, kRed);
    state.properties = {25.4, 50.8, LengthUnit::Millimeter};
    ReportBlock picture = blockOf(BlockType::DesignPreview);
    picture.trueToScale = true;
    ReportTemplate report = templateWith({});
    for (int i = 0; i < 3; ++i)
        report.blocks << picture << blockOf(BlockType::PageBreak);
    report.landscape = true;
    const ReportDocument document = laidOut(report, contentOf(state));
    ASSERT_EQ(document.pages.size(), 3);

    const QTemporaryDir folder;
    QPrinter printer(QPrinter::HighResolution);
    printer.setOutputFormat(QPrinter::PdfFormat);
    printer.setOutputFileName(folder.filePath(u"print.pdf"_s));
    printer.setResolution(600);
    preparePrinter(printer, document);
    printer.setFromTo(2, 3);
    printer.setPrintRange(QPrinter::PageRange);
    int calls = 0;
    ASSERT_TRUE(printReport(document, printer, 100.0, [&](qsizetype, qsizetype total) {
        ++calls;
        return total == 2;
    }).ok());
    EXPECT_EQ(calls, 2);
    QFile file(printer.outputFileName());
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray pdf = file.readAll();
    EXPECT_EQ(pdf.count("/MediaBox [0 0 842"), 2);
    QList<QRectF> images;
    for (const QByteArray& stream : loom::test::pdfStreams(pdf))
        images << imagesIn(stream);
    ASSERT_EQ(images.size(), 2);
    EXPECT_NEAR(images[0].width(), 100.0 / 25.4 * 72.0, 0.05);
    EXPECT_NEAR(images[0].left(), 10.0 / 25.4 * 72.0, 0.05); // the margin counts from the edge of the paper
}

TEST(ReportPrint, OrdersPagesAndCopies)
{
    QPrinter printer;
    printer.setOutputFormat(QPrinter::PdfFormat);
    EXPECT_EQ(pagesToPrint(printer, 3), (QList<qsizetype>{0, 1, 2}));
    printer.setPageOrder(QPrinter::LastPageFirst);
    printer.setFromTo(2, 9);
    printer.setPrintRange(QPrinter::PageRange);
    EXPECT_EQ(pagesToPrint(printer, 3), (QList<qsizetype>{2, 1}));
    printer.setFromTo(5, 9);
    EXPECT_TRUE(pagesToPrint(printer, 3).isEmpty());
}

// ------------------------------------------------------------------- Excel

TEST(ReportZip, StoresAndDeflates)
{
    QByteArray noise;
    for (std::uint32_t i = 0, value = 1; i < 5000; ++i, value = value * 1103515245u + 12345u)
        noise += static_cast<char>(value >> 16 & 0xFF);
    const QByteArray text = QByteArray("abcabcabd").repeated(5000);
    ZipWriter zip;
    zip.add(u"noise.bin"_s, noise);
    zip.add(u"folder/ş.txt"_s, text);
    zip.add(u"empty"_s, {});
    const QByteArray data = zip.finish();
    EXPECT_LT(data.size(), 7000);
    const QMap<QString, QByteArray> files = loom::test::unzip(data);
    ASSERT_EQ(files.size(), 3);
    EXPECT_EQ(files[u"noise.bin"_s], noise);
    EXPECT_EQ(files[u"folder/ş.txt"_s], text);
    EXPECT_TRUE(files[u"empty"_s].isEmpty());
}

struct ReadCell {
    QString text; ///< of a string cell
    double value = 0.0;
    QString formula;
    int style = 0;
    bool isText = false;
};
struct ReadSheet {
    QMap<QString, ReadCell> cells;
};

/// Reads a workbook by following its relationships, and checks each step.
class ReadWorkbook {
public:
    explicit ReadWorkbook(const QByteArray& xlsx) : m_files(loom::test::unzip(xlsx))
    {
        for (auto it = m_files.cbegin(); it != m_files.cend(); ++it)
            EXPECT_TRUE(elements(it.key(), {}).isEmpty()) << qPrintable(it.key());
        // Every part has a content type of its own.
        QSet<QString> typed;
        for (const QXmlStreamAttributes& a : elements(u"[Content_Types].xml"_s, u"Override"_s))
            typed << a.value("PartName"_L1).toString().mid(1);
        for (auto it = m_files.cbegin(); it != m_files.cend(); ++it)
            EXPECT_TRUE(typed.contains(it.key()) || it.key().endsWith(u".rels"_s) || it.key() == "[Content_Types].xml"_L1);
        EXPECT_EQ(typed.size(), m_files.size() - 3);

        const QMap<QString, QString> package = relations(u"_rels/.rels"_s, u""_s);
        EXPECT_TRUE(package.values().contains(u"xl/workbook.xml"_s));
        const QMap<QString, QString> book = relations(u"xl/_rels/workbook.xml.rels"_s, u"xl/"_s);
        readStrings();
        for (const QXmlStreamAttributes& a : elements(u"xl/workbook.xml"_s, u"sheet"_s)) {
            const QString id = a.value(u"http://schemas.openxmlformats.org/officeDocument/2006/relationships"_s, u"id"_s).toString();
            EXPECT_TRUE(book.contains(id));
            names << a.value("name"_L1).toString();
            sheets[names.last()] = readSheet(book[id]);
        }
        for (const QXmlStreamAttributes& a : elements(u"xl/styles.xml"_s, u"fgColor"_s))
            fills << a.value("rgb"_L1).toString();
    }

    QByteArray part(const QString& name) const { return m_files.value(name); }

    /// Calculates a formula from the cells it refers to.
    double evaluate(const QString& sheet, const QString& formula)
    {
        Parser parser{this, sheet, formula, 0};
        const double value = parser.sum();
        EXPECT_EQ(parser.position, formula.size()) << qPrintable(formula);
        return value;
    }
    double valueOf(const QString& sheet, const QString& address)
    {
        const ReadCell cell = sheets.value(sheet).cells.value(address);
        EXPECT_FALSE(cell.isText) << qPrintable(sheet + address);
        return cell.formula.isEmpty() ? cell.value : evaluate(sheet, cell.formula);
    }

    QStringList names;
    QMap<QString, ReadSheet> sheets;
    QStringList fills;

private:
    struct Parser {
        ReadWorkbook* book;
        QString sheet;
        QString text;
        qsizetype position;

        QChar next() const { return position < text.size() ? text[position] : QChar(); }
        double sum()
        {
            double value = product();
            while (next() == u'+' || next() == u'-')
                value += text[position++] == u'+' ? product() : -product();
            return value;
        }
        double product()
        {
            double value = factor();
            while (next() == u'*' || next() == u'/') {
                if (text[position++] == u'*')
                    value *= factor();
                else
                    value /= factor();
            }
            return value;
        }
        double factor()
        {
            if (next() == u'(') {
                ++position;
                const double value = sum();
                EXPECT_EQ(next(), QChar(u')'));
                ++position;
                return value;
            }
            static const QRegularExpression range(u"\\GSUM\\(([A-Z]+)(\\d+):([A-Z]+)(\\d+)\\)"_s);
            static const QRegularExpression cell(u"\\G(?:'([^']+)'!)?([A-Z]+\\d+)"_s);
            static const QRegularExpression number(u"\\G\\d+(?:\\.\\d+)?"_s);
            if (const auto match = range.match(text, position); match.hasMatch()) {
                position = match.capturedEnd();
                double value = 0.0;
                EXPECT_EQ(match.captured(1), match.captured(3));
                for (int row = match.captured(2).toInt(); row <= match.captured(4).toInt(); ++row) {
                    const QString address = match.captured(1) + QString::number(row);
                    if (!book->sheets[sheet].cells.value(address).isText) // as Excel does
                        value += book->valueOf(sheet, address);
                }
                return value;
            }
            if (const auto match = cell.match(text, position); match.hasMatch()) {
                position = match.capturedEnd();
                const QString other = match.captured(1).isEmpty() ? sheet : match.captured(1);
                EXPECT_TRUE(book->sheets.value(other).cells.contains(match.captured(2))) << qPrintable(match.captured());
                return book->valueOf(other, match.captured(2));
            }
            const auto match = number.match(text, position);
            EXPECT_TRUE(match.hasMatch()) << qPrintable(text) << " at " << position;
            position = match.hasMatch() ? match.capturedEnd() : text.size();
            return match.captured().toDouble();
        }
    };

    /// The attributes of all elements of that name; checks the whole file.
    QList<QXmlStreamAttributes> elements(const QString& part, const QString& name)
    {
        QXmlStreamReader xml(m_files.value(part));
        QList<QXmlStreamAttributes> found;
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == name)
                found << xml.attributes();
        }
        EXPECT_FALSE(xml.hasError()) << qPrintable(part) << ": " << qPrintable(xml.errorString());
        return found;
    }
    QMap<QString, QString> relations(const QString& part, const QString& base)
    {
        QMap<QString, QString> result;
        for (const QXmlStreamAttributes& a : elements(part, u"Relationship"_s)) {
            const QString target = base + a.value("Target"_L1).toString();
            EXPECT_TRUE(m_files.contains(target)) << qPrintable(target);
            result[a.value("Id"_L1).toString()] = target;
        }
        return result;
    }
    void readStrings()
    {
        QXmlStreamReader xml(m_files.value(u"xl/sharedStrings.xml"_s));
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == "t"_L1)
                m_strings << xml.readElementText();
        }
    }
    ReadSheet readSheet(const QString& part)
    {
        ReadSheet sheet;
        QXmlStreamReader xml(m_files.value(part));
        while (!xml.atEnd()) {
            if (xml.readNext() != QXmlStreamReader::StartElement || xml.name() != "c"_L1)
                continue;
            ReadCell cell;
            const QString address = xml.attributes().value("r"_L1).toString();
            cell.isText = xml.attributes().value("t"_L1) == "s"_L1;
            cell.style = xml.attributes().value("s"_L1).toInt();
            while (xml.readNextStartElement()) {
                const bool formula = xml.name() == "f"_L1;
                const QString text = xml.readElementText();
                if (formula)
                    cell.formula = text;
                else if (cell.isText)
                    cell.text = m_strings.value(text.toInt());
                else
                    cell.value = text.toDouble();
            }
            EXPECT_FALSE(sheet.cells.contains(address));
            sheet.cells[address] = cell;
        }
        return sheet;
    }

    QMap<QString, QByteArray> m_files;
    QStringList m_strings;
};

TEST(ReportWorkbook, FormulasGiveTheSameResultsAsTheProgram)
{
    production::ProductionData pixels = carpet();
    pixels.tuftSource = production::TuftSource::Pixels;
    production::ProductionData area = carpet();
    area.construction = production::Construction::FlatWoven;
    area.lengthMethod = production::LengthMethod::PerArea;
    area.lengthPerArea = 1234.5;
    area.assign(kGold, production::kNoYarn);
    production::ProductionData tuft = carpet();
    tuft.lengthMethod = production::LengthMethod::PerTuft;
    tuft.lengthPerTuft = 21.5;
    tuft.yarns[0].unit = production::DensityUnit::Denier;
    tuft.yarns[1].unit = production::DensityUnit::Dtex;
    for (const production::ProductionData& data : {carpet(), pixels, area, tuft}) {
        DocumentState state = design();
        state.layers[0].pixels.fillSpan(0, 0, 100, kTransparent);
        ReadWorkbook book(workbook(*contentOf(state, data)));
        EXPECT_EQ(book.names, (QStringList{u"Summary"_s, u"Colours"_s, u"Yarns"_s, u"Notes"_s}));
        int formulas = 0;
        for (const QString& name : std::as_const(book.names)) {
            const QMap<QString, ReadCell> cells = book.sheets[name].cells;
            for (auto it = cells.cbegin(); it != cells.cend(); ++it) {
                if (it->formula.isEmpty())
                    continue;
                ++formulas;
                const double value = book.evaluate(name, it->formula);
                EXPECT_NEAR(value, it->value, std::fabs(it->value) * 1e-9 + 1e-12)
                    << qPrintable(name + u'!' + it.key() + u" = "_s + it->formula);
            }
        }
        EXPECT_GT(formulas, 35);
    }
}

TEST(ReportWorkbook, HasTheValuesInTheirPlaces)
{
    ReadWorkbook book(workbook(*contentOf(design(), carpet())));
    const QMap<QString, ReadCell>& colors = book.sheets[u"Colours"_s].cells;
    EXPECT_EQ(colors[u"B2"_s].text, u"#C81E28"_s);
    EXPECT_EQ(colors[u"C2"_s].text, u"Kırmızı"_s);
    EXPECT_EQ(colors[u"D2"_s].value, 250000.0);
    EXPECT_NEAR(colors[u"E2"_s].value, 0.5, 1e-12);
    EXPECT_NEAR(colors[u"H2"_s].value, 718.75, 1e-9);
    EXPECT_NEAR(colors[u"I2"_s].value, 359.375, 1e-9);
    EXPECT_EQ(colors[u"I2"_s].formula, u"H2*'Yarns'!E2/1000"_s);
    EXPECT_EQ(colors[u"D5"_s].formula, u"SUM(D2:D4)"_s);
    EXPECT_GT(colors[u"A2"_s].style, 0);
    EXPECT_TRUE(book.fills.contains(u"FFC81E28"_s));
    const QMap<QString, ReadCell>& yarns = book.sheets[u"Yarns"_s].cells;
    EXPECT_EQ(yarns[u"A2"_s].text, u"Wool"_s);
    EXPECT_NEAR(yarns[u"E2"_s].value, 500.0, 1e-9);
    // Red and gold: 0.7 x 1437.5 m of 500 tex; four pieces and 5 % waste.
    EXPECT_NEAR(yarns[u"I2"_s].value, 0.7 * 1437.5 * 0.5 * 4 * 1.05 / 1000.0, 1e-12);
    EXPECT_TRUE(book.part(u"xl/worksheets/sheet2.xml"_s).contains("<col "));
    EXPECT_TRUE(book.part(u"xl/styles.xml"_s).contains("formatCode=\"0.00%\""));
    EXPECT_TRUE(book.part(u"docProps/core.xml"_s).contains("Uşak Halısı"));
}

TEST(ReportWorkbook, MissingInputsGiveTextAndNoFormula)
{
    production::ProductionData data = carpet();
    data.waste.reset();
    data.pileHeight.reset();
    ReadWorkbook book(workbook(*contentOf(design(), data)));
    const QMap<QString, ReadCell>& colors = book.sheets[u"Colours"_s].cells;
    EXPECT_EQ(colors[u"I2"_s].text, u"Not available"_s);
    EXPECT_TRUE(colors[u"I2"_s].formula.isEmpty());
    EXPECT_TRUE(colors[u"K2"_s].text.contains(u"enter the pile height"_s));
    EXPECT_FALSE(colors.contains(u"I5"_s));

    ReadWorkbook empty(workbook(*contentOf(design())));
    EXPECT_EQ(empty.sheets[u"Yarns"_s].cells[u"A2"_s].text, u"No yarns were entered."_s);
}

TEST(ReportWorkbook, NamesCannotBecomeFormulasOrBreakTheFile)
{
    DocumentState state = design();
    state.metadata.title = "=1+1 <&\"' \x01 _x0041_";
    production::ProductionData data = carpet();
    data.yarns[0].name = "=HYPERLINK(\"http://example.com\")";
    data.yarns[1].name = "@SUM(A1)";
    data.notes = "\t+1\n  two  ";
    ReadWorkbook book(workbook(*contentOf(state, data)));
    const ReadCell yarn = book.sheets[u"Yarns"_s].cells[u"A2"_s];
    EXPECT_TRUE(yarn.isText);
    EXPECT_TRUE(yarn.formula.isEmpty());
    EXPECT_EQ(yarn.text, u"=HYPERLINK(\"http://example.com\")"_s);
    // The control character is replaced, and Excel's escape sequence escaped.
    EXPECT_EQ(book.sheets[u"Summary"_s].cells[u"A1"_s].text, u"=1+1 <&\"' \uFFFD _x005F_x0041_"_s);
}

TEST(ReportWorkbook, SheetNamesFollowTheRulesOfExcel)
{
    EXPECT_EQ(validSheetName(u"a/b[c]:d*?\\"_s), u"a_b_c__d___"_s);
    EXPECT_EQ(validSheetName(u"'quoted'"_s), u"quoted"_s);
    EXPECT_EQ(validSheetName(QString(50, u'x')).size(), 31);
    EXPECT_EQ(validSheetName({}), u"Sheet"_s);
    EXPECT_EQ(XlsxSheet::address(7, 1), u"A7"_s);
    EXPECT_EQ(XlsxSheet::address(1, 27), u"AA1"_s);
    EXPECT_EQ(XlsxSheet::address(1, 702), u"ZZ1"_s);
    EXPECT_EQ(XlsxSheet(u"it's"_s).reference(1, 2), u"'it''s'!B1"_s);
}

} // namespace
