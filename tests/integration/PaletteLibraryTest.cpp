#include "colorways/ColorDifferenceLocal.h"
#include "colorways/PaletteFile.h"
#include "colorways/PaletteLibrary.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <gtest/gtest.h>

#include <bit>
#include <cmath>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

LibraryPalette plainPalette()
{
    LibraryPalette palette;
    palette.name = "Yün renkleri";
    palette.colors = {{{0, 128, 255, 255}, "Gök mavisi", {}, {}, {}},
                      {{1, 2, 3, 255}, "a, \"b\"; c", {}, {}, {}},
                      {{255, 254, 253, 255}, {}, {}, {}, {}}};
    return palette;
}

LibraryPalette yarnBook()
{
    LibraryPalette book;
    book.name = "Yarn 2026";
    book.isBook = true;
    book.notes = "Two-ply wool\nsecond line";
    book.colors = {{{120, 30, 40, 255}, "Madder", "W-101", "Example Mill", "fast to light"},
                   {{30, 40, 120, 255}, "Indigo", "W-102", "Example Mill", "line one\r\nline \"two\""},
                   {{30, 40, 120, 128}, {}, "W-103", {}, {}}};
    return book;
}

QByteArray aseFile(quint32 count, const QByteArray& blocks)
{
    QByteArray data("ASEF\0\1\0\0", 8);
    char raw[4];
    qToBigEndian(count, raw);
    return data + QByteArray(raw, 4) + blocks;
}

QByteArray aseColor(const char* model, const QList<float>& values)
{
    QByteArray content("\0\2\0x\0\0", 6); // "x"
    content.append(model, 4);
    for (const float value : values) {
        char raw[4];
        qToBigEndian(std::bit_cast<quint32>(value), raw);
        content.append(raw, 4);
    }
    content.append("\0\0", 2);
    char length[4];
    qToBigEndian(static_cast<quint32>(content.size()), length);
    return QByteArray("\0\1", 2) + QByteArray(length, 4) + content;
}

std::string problem(const QByteArray& data, PaletteFormat format)
{
    const auto result = parsePalette(data, format, u"File"_s);
    return result ? std::string() : result.error().message;
}

} // namespace

// --------------------------------------------------------------------- files

TEST(PaletteFile, RoundTripsAreExact)
{
    for (const PaletteFormat format : {PaletteFormat::Gpl, PaletteFormat::Ase, PaletteFormat::Csv, PaletteFormat::Json}) {
        LibraryPalette palette = plainPalette();
        for (int i = 0; i < 256; ++i)
            palette.colors.push_back({{static_cast<std::uint8_t>(i), static_cast<std::uint8_t>(255 - i), 77, 255},
                                      "Colour " + std::to_string(i), {}, {}, {}});
        const auto data = formatPalette(palette, format);
        ASSERT_TRUE(data.ok()) << data.error().message;
        const auto read = parsePalette(data.value(), format, u"Yün renkleri"_s);
        ASSERT_TRUE(read.ok()) << read.error().message;
        EXPECT_EQ(read.value(), palette) << static_cast<int>(format);
        EXPECT_EQ(formatPalette(read.value(), format).value(), data.value());
        EXPECT_EQ(lossOnExport(palette, format), "");
    }
    for (const PaletteFormat format : {PaletteFormat::Csv, PaletteFormat::Json}) {
        LibraryPalette book = yarnBook();
        if (format == PaletteFormat::Csv) {
            EXPECT_NE(lossOnExport(book, format), "");
            book.notes.clear();
        }
        const auto read = parsePalette(formatPalette(book, format).value(), format, u"Yarn 2026"_s);
        ASSERT_TRUE(read.ok()) << read.error().message;
        EXPECT_EQ(read.value(), book);
        EXPECT_EQ(lossOnExport(book, format), "");
    }
}

TEST(PaletteFile, ActKeepsColorsOnly)
{
    LibraryPalette palette = plainPalette();
    const QByteArray data = formatPalette(palette, PaletteFormat::Act).value();
    EXPECT_EQ(data.size(), 772);
    const auto read = parsePalette(data, PaletteFormat::Act, u"Yün renkleri"_s);
    ASSERT_TRUE(read.ok());
    EXPECT_NE(lossOnExport(palette, PaletteFormat::Act), "");
    for (LibraryColor& color : palette.colors)
        color.name.clear();
    EXPECT_EQ(read.value(), palette);
    EXPECT_EQ(parsePalette(data.first(768), PaletteFormat::Act, u"x"_s).value().colors.size(), 256U);

    EXPECT_NE(problem(data.first(771), PaletteFormat::Act), "");
    QByteArray badCount = data;
    badCount[768] = 1;
    badCount[769] = 1;
    EXPECT_NE(problem(badCount, PaletteFormat::Act), "");
    palette.colors.assign(257, {kWhite, {}, {}, {}, {}});
    EXPECT_FALSE(formatPalette(palette, PaletteFormat::Act).ok());
}

TEST(PaletteFile, FormatsWithoutOpacityRefuseSemiTransparentColors)
{
    for (const PaletteFormat format : {PaletteFormat::Gpl, PaletteFormat::Ase, PaletteFormat::Act})
        EXPECT_FALSE(formatPalette(yarnBook(), format).ok());
    LibraryPalette opaque = yarnBook();
    opaque.colors.pop_back();
    EXPECT_NE(lossOnExport(opaque, PaletteFormat::Gpl), "");
    EXPECT_FALSE(formatPalette({}, PaletteFormat::Json).ok());
}

TEST(PaletteFile, ReadsGplOfOtherPrograms)
{
    const auto read = parsePalette("GIMP Palette\r\nName: Test\r\nColumns: 4\r\n#\r\n255   0 10 Bright red\r\n"
                                   "\t0\t0\t0\tUntitled\r\n1 2 3\r\n",
                                   PaletteFormat::Gpl, u"File"_s);
    ASSERT_TRUE(read.ok()) << read.error().message;
    EXPECT_EQ(read.value().name, "Test");
    ASSERT_EQ(read.value().colors.size(), 3U);
    EXPECT_EQ(read.value().colors[0].name, "Bright red");
    EXPECT_EQ(read.value().colors[0].color, (Rgba8{255, 0, 10, 255}));
    EXPECT_EQ(read.value().colors[2].name, "");

    EXPECT_NE(problem("", PaletteFormat::Gpl), "");
    EXPECT_NE(problem("GIMP Palette\n", PaletteFormat::Gpl), "");
    EXPECT_NE(problem("JASC-PAL\n1 2 3\n", PaletteFormat::Gpl), "");
    EXPECT_EQ(problem("GIMP Palette\n1 2 3\n1 2 256 x\n", PaletteFormat::Gpl),
              "Line 3: the numbers of a colour must not be above 255.");
    EXPECT_NE(problem("GIMP Palette\n1 2 x\n", PaletteFormat::Gpl), "");
    EXPECT_NE(problem("GIMP Palette\n1 2 3 \xFF\n", PaletteFormat::Gpl), "");
    EXPECT_NE(problem("GIMP Palette\n1 2 3 \xC3", PaletteFormat::Gpl), ""); // ends within a letter
}

TEST(PaletteFile, ReadsAseColorModelsAndRefusesCmyk)
{
    const auto read = parsePalette(aseFile(3, aseColor("RGB ", {1.0F, 0.5F, 0.0F}) + aseColor("Gray", {0.2F})
                                               + aseColor("LAB ", {0.5F, 0.0F, 0.0F})),
                                   PaletteFormat::Ase, u"File"_s);
    ASSERT_TRUE(read.ok()) << read.error().message;
    EXPECT_EQ(read.value().name, "File");
    EXPECT_EQ(read.value().colors[0], (LibraryColor{{255, 128, 0, 255}, "x", {}, {}, {}}));
    EXPECT_EQ(read.value().colors[1].color, (Rgba8{51, 51, 51, 255}));
    EXPECT_EQ(read.value().colors[2].color, (Rgba8{119, 119, 119, 255})); // L* 50 is a neutral grey

    const auto cmyk = parsePalette(aseFile(1, aseColor("CMYK", {0, 0, 0, 1})), PaletteFormat::Ase, u"File"_s);
    ASSERT_FALSE(cmyk.ok());
    EXPECT_EQ(cmyk.error().code, ErrorCode::UnsupportedFormat);
    EXPECT_NE(cmyk.error().message.find("CMYK"), std::string::npos);
}

TEST(PaletteFile, DamagedAseFilesAreRefused)
{
    const QByteArray good = formatPalette(plainPalette(), PaletteFormat::Ase).value();
    for (qsizetype size = 0; size < good.size(); ++size)
        EXPECT_NE(problem(good.first(size), PaletteFormat::Ase), "") << size;
    EXPECT_NE(problem(good + 'x', PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(0xFFFFFFFF, aseColor("RGB ", {0, 0, 0})), PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(1, aseColor("RGB ", {0, 0, 1.5F})), PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(1, aseColor("RGB ", {0, 0, std::nanf("")})), PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(1, aseColor("LAB ", {0.5F, std::nanf(""), 0})), PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(1, aseColor("RGB ", {0, 0})), PaletteFormat::Ase), "");
    EXPECT_NE(problem(aseFile(1, aseColor("HSV ", {0, 0, 0})), PaletteFormat::Ase), "");
}

TEST(PaletteFile, CsvAcceptsSpreadsheetVariantsAndNamesTheBadLine)
{
    const auto semicolons = parsePalette("Name;Code;Hex\nMadder;7;781E28\n\n\"Dark; blue\";8;#000040\n", PaletteFormat::Csv, u"F"_s);
    ASSERT_TRUE(semicolons.ok()) << semicolons.error().message;
    EXPECT_TRUE(semicolons.value().isBook);
    EXPECT_EQ(semicolons.value().colors[0], (LibraryColor{{0x78, 0x1E, 0x28, 255}, "Madder", "7", {}, {}}));
    EXPECT_EQ(semicolons.value().colors[1].name, "Dark; blue");
    const auto bare = parsePalette("A1,Red,#FF0000", PaletteFormat::Csv, u"F"_s);
    ASSERT_TRUE(bare.ok());
    EXPECT_EQ(bare.value().colors[0], (LibraryColor{{255, 0, 0, 255}, "Red", "A1", {}, {}}));

    EXPECT_EQ(problem("code,name,hex\na,b,#FF0000\na,b,red\n", PaletteFormat::Csv),
              "Line 3: “red” is not a colour like #RRGGBB.");
    EXPECT_EQ(problem("code,name,hex\na,b\n", PaletteFormat::Csv), "Line 2: there are 2 fields instead of 3.");
    EXPECT_NE(problem("code,name,hex,price\na,b,#FF0000,3\n", PaletteFormat::Csv), "");
    EXPECT_NE(problem("hex,hex\n#FF0000,#FF0000\n", PaletteFormat::Csv), "");
    EXPECT_NE(problem("code,name,hex\na,\"b,#FF0000\n", PaletteFormat::Csv), "");
    EXPECT_NE(problem("code,name,hex\na,\"b\"c,#FF0000\n", PaletteFormat::Csv), "");
    EXPECT_NE(problem("code,name,hex\n", PaletteFormat::Csv), "");
}

TEST(PaletteFile, JsonIsChecked)
{
    const auto json = [](const char* rest) { return QByteArray(R"({"format":"loompixel-palette","version":)") + rest; };
    EXPECT_EQ(problem(json(R"(1,"colors":[{"hex":"#010203"}]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(2,"colors":[{"hex":"#010203"}]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"("1","colors":[{"hex":"#010203"}]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(1,"colors":[{"hex":"red"}]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(1,"colors":[{"hex":"#010203","name":5}]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(1,"colors":[3]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(1,"colors":{}})"), PaletteFormat::Json), "");
    EXPECT_NE(problem(json(R"(1,"colors":[]})"), PaletteFormat::Json), "");
    EXPECT_NE(problem("{", PaletteFormat::Json), "");
    EXPECT_NE(problem(R"({"colors":[{"hex":"#010203"}]})", PaletteFormat::Json), "");
}

TEST(PaletteFile, FilesOnDisk)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"Winter.JSON"_s);
    ASSERT_TRUE(writePaletteFile(yarnBook(), path, PaletteFormat::Json).ok());
    EXPECT_EQ(readPaletteFile(path).value(), yarnBook());
    EXPECT_EQ(readPaletteFile(directory.filePath(u"none.gpl"_s)).error().code, ErrorCode::FileNotFound);
    EXPECT_EQ(readPaletteFile(directory.filePath(u"none.txt"_s)).error().code, ErrorCode::UnsupportedFormat);
    // A failed export leaves the old file alone.
    EXPECT_FALSE(writePaletteFile(yarnBook(), path, PaletteFormat::Act).ok());
    EXPECT_TRUE(readPaletteFile(path).ok());
}

// ------------------------------------------------------------------- library

class PaletteLibraryTest : public ::testing::Test {
protected:
    QTemporaryDir m_directory;
    [[nodiscard]] PaletteLibrary open() const
    {
        auto library = PaletteLibrary::open(m_directory.filePath(u"colors.db"_s));
        EXPECT_TRUE(library.ok());
        return std::move(library).value();
    }
    static QStringList names(const PaletteLibrary& library, const QString& search = {})
    {
        QStringList result;
        const auto list = library.list(search).value();
        for (const auto& summary : list)
            result << summary.name;
        return result;
    }
};

TEST_F(PaletteLibraryTest, KeepsEverythingAcrossRestarts)
{
    LibraryPalette book = yarnBook();
    {
        PaletteLibrary library = open();
        const auto id = library.add(book);
        ASSERT_TRUE(id.ok()) << id.error().message;
        book.id = id.value();
    }
    const PaletteLibrary library = open();
    EXPECT_EQ(library.load(book.id).value(), book);
    const auto list = library.list().value();
    ASSERT_EQ(list.size(), 1U);
    EXPECT_TRUE(list[0].isBook);
    EXPECT_EQ(list[0].colorCount, 3);
    EXPECT_EQ(list[0].firstColors, (std::vector<Rgba8>{{120, 30, 40, 255}, {30, 40, 120, 255}, {30, 40, 120, 128}}));
}

TEST_F(PaletteLibraryTest, NamesStayUnique)
{
    PaletteLibrary library = open();
    const auto first = library.add(plainPalette()).value();
    const auto copy = library.duplicate(first).value();
    EXPECT_EQ(library.load(copy).value().name, "Yün renkleri 2");
    EXPECT_EQ(library.load(copy).value().colors, plainPalette().colors);
    EXPECT_FALSE(library.rename(copy, u"Yün renkleri"_s).ok());
    EXPECT_FALSE(library.rename(copy, u"  "_s).ok());
    EXPECT_TRUE(library.rename(copy, u" Ören "_s).ok());
    EXPECT_TRUE(library.rename(copy, u"Ören"_s).ok()); // its own name is not taken
    EXPECT_EQ(library.load(copy).value().name, "Ören");
    LibraryPalette changed = library.load(copy).value();
    changed.name = "Yün renkleri";
    EXPECT_FALSE(library.update(changed).ok());
    EXPECT_EQ(library.load(copy).value().name, "Ören");
    LibraryPalette unnamed;
    EXPECT_EQ(library.load(library.add(unnamed).value()).value().name, "Palette");
}

TEST_F(PaletteLibraryTest, UpdateReplacesAndReorders)
{
    PaletteLibrary library = open();
    LibraryPalette palette = plainPalette();
    palette.id = library.add(palette).value();
    std::swap(palette.colors[0], palette.colors[2]);
    palette.colors.pop_back();
    palette.isBook = true;
    palette.notes = "n";
    ASSERT_TRUE(library.update(palette).ok());
    EXPECT_EQ(library.load(palette.id).value(), palette);
    palette.id = 999;
    palette.name = "Other";
    EXPECT_FALSE(library.update(palette).ok());
    palette.colors.assign(kMaxLibraryColors + 1, {});
    EXPECT_FALSE(library.add(palette).ok());
}

TEST_F(PaletteLibraryTest, RemoveTakesTheColorsAlong)
{
    PaletteLibrary library = open();
    const auto id = library.add(yarnBook()).value();
    ASSERT_TRUE(library.remove(id).ok());
    EXPECT_FALSE(library.remove(id).ok());
    EXPECT_FALSE(library.load(id).ok());
    EXPECT_TRUE(library.list().value().empty());
    EXPECT_EQ(library.load(library.add(plainPalette()).value()).value().colors.size(), 3U);
}

TEST_F(PaletteLibraryTest, SearchCoversNamesCodesAndValues)
{
    PaletteLibrary library = open();
    ASSERT_TRUE(library.add(yarnBook()).ok());
    ASSERT_TRUE(library.add(plainPalette()).ok());
    LibraryPalette tenth;
    tenth.name = "Yarn 11";
    ASSERT_TRUE(library.add(tenth).ok());
    tenth.name = "yarn 2";
    ASSERT_TRUE(library.add(tenth).ok());
    EXPECT_EQ(names(library), (QStringList{u"yarn 2"_s, u"Yarn 11"_s, u"Yarn 2026"_s, u"Yün renkleri"_s}));
    EXPECT_EQ(names(library, u"GÖK"_s), QStringList{u"Yün renkleri"_s});
    EXPECT_EQ(names(library, u" w-102 "_s), QStringList{u"Yarn 2026"_s});
    EXPECT_EQ(names(library, u"#781e28"_s), QStringList{u"Yarn 2026"_s});
    EXPECT_EQ(names(library, u"%"_s), QStringList{}); // no wildcard
}

// ------------------------------------------------------------- palette values

TEST(LibraryPalette, ConvertsToAndFromTheDesign)
{
    const Palette design{"Mine", {{{1, 2, 3, 255}, "One"}, {{4, 5, 6, 90}, "#0405065A"}}};
    EXPECT_EQ(toDesignPalette(toLibraryPalette(design)), design);
    const Palette fromBook = toDesignPalette(yarnBook());
    EXPECT_EQ(fromBook.entries[0].name, "W-101 Madder");
    EXPECT_EQ(fromBook.entries[2].name, "W-103");
    EXPECT_EQ(toDesignPalette(plainPalette()).entries[2].name, "#FFFEFD");

    const Palette more = appended(design, {"Other", {{{1, 2, 3, 255}, "Same"}, {{9, 9, 9, 255}, "New"}}});
    EXPECT_EQ(more.name, "Mine");
    ASSERT_EQ(more.entries.size(), 3U);
    EXPECT_EQ(more.entries[2].name, "New");
}

TEST(LibraryPalette, FindsTheClosestColors)
{
    const std::vector<LibraryColor> colors = yarnBook().colors;
    const auto exact = closestColors(colors, {30, 40, 120, 255}, 5);
    ASSERT_EQ(exact.size(), 3U);
    EXPECT_EQ(exact[0].index, 1U); // the first of two equal ones
    EXPECT_EQ(exact[0].difference, 0.0);
    EXPECT_EQ(exact[1].index, 2U);
    EXPECT_EQ(exact[2].index, 0U);
    const auto similar = closestColors(colors, {130, 35, 40, 255}, 1);
    ASSERT_EQ(similar.size(), 1U);
    EXPECT_EQ(similar[0].index, 0U);
    EXPECT_NEAR(similar[0].difference, localcolor::ciede2000(localcolor::toLab({130, 35, 40, 255}), localcolor::toLab(colors[0].color)), 1e-12);
    EXPECT_TRUE(closestColors({}, kWhite, 3).empty());
}
