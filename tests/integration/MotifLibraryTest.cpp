// The motif library, its files, and placing motifs.

#include "application/EditorState.h"
#include "motifs/Motif.h"
#include "motifs/MotifArrange.h"
#include "motifs/MotifLibrary.h"
#include "motifs/MotifLibraryThread.h"
#include "motifs/MotifPackage.h"
#include "motifs/MotifTool.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};
constexpr Rgba8 kBlue{0, 0, 250, 255};

/// 3 x 2: A B C / D E -, all different, the last pixel transparent.
PixelImage sampleMotif()
{
    PixelImage image(Size{3, 2});
    for (int i = 0; i < 5; ++i)
        image.pixels[static_cast<std::size_t>(i)] = {static_cast<std::uint8_t>(10 + i), 100, 200, 255};
    return image;
}
PixelImagePtr shared(PixelImage image) { return std::make_shared<const PixelImage>(std::move(image)); }

std::string letters(const PixelImage& image)
{
    std::string text;
    for (int y = 0; y < image.size.height; ++y) {
        for (int x = 0; x < image.size.width; ++x)
            text += image.at(x, y).a == 0 ? '-' : static_cast<char>('A' + image.at(x, y).r - 10);
        text += '/';
    }
    return text;
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

Rgba8 pixel(const DocumentState& state, int x, int y) { return state.layers.front().pixels.pixel(x, y); }

/// Everything visible on a transparent or white background, as letters.
std::string region(const DocumentState& state, const Rect& rect)
{
    PixelImage image(rect.size());
    state.layers.front().pixels.readRect(rect, image.pixels.data(), rect.width);
    return letters(image);
}

class MotifLibraryTest : public ::testing::Test {
protected:
    MotifLibrary openLibrary()
    {
        Result<MotifLibrary> opened = MotifLibrary::open(path());
        EXPECT_TRUE(opened.ok()) << opened.error().message;
        return std::move(opened).value();
    }
    [[nodiscard]] QString path(const QString& name = {}) const { return m_directory.filePath(u"motifs/"_s + name); }
    static QString add(MotifLibrary& library, const QString& name, const QString& category = {},
                       const QStringList& tags = {})
    {
        const Result<QString> id = library.add(sampleMotif(), {name, category, tags, {}});
        EXPECT_TRUE(id.ok()) << id.error().message;
        return id.value();
    }
    static QStringList names(const MotifLibrary& library, const MotifFilter& filter = {})
    {
        QStringList result;
        const auto found = library.find(filter);
        EXPECT_TRUE(found.ok());
        for (const MotifInfo& info : found.value())
            result << info.details.name;
        return result;
    }
    QTemporaryDir m_directory;
};

ParamSet motifOptions()
{
    EditorState editor;
    registerMotifTools(editor.tools(), {});
    return editor.toolOptions("motif");
}

} // namespace

// ---------------------------------------------------------------- geometry

TEST(MotifTransform, RightAnglesAndFlipsMoveEveryPixelExactly)
{
    const auto result = [](const MotifTransform& t) { return letters(transformMotif(shared(sampleMotif()), t).value()); };
    EXPECT_EQ(result({}), "ABC/DE-/");
    EXPECT_EQ(result({1.0, 90.0}), "DA/EB/-C/");
    EXPECT_EQ(result({1.0, 180.0}), "-ED/CBA/");
    EXPECT_EQ(result({1.0, 270.0}), "C-/BE/AD/");
    EXPECT_EQ(result({1.0, -90.0}), result({1.0, 270.0}));
    EXPECT_EQ(result({1.0, 360.0}), result({}));
    EXPECT_EQ(result({1.0, 0.0, true, false}), "CBA/-ED/");
    EXPECT_EQ(result({1.0, 0.0, false, true}), "DE-/ABC/");
    EXPECT_EQ(result({1.0, 90.0, true, false}), "-C/EB/DA/"); // flipped first
}

TEST(MotifTransform, ScalingTakesTheNearestPixel)
{
    EXPECT_EQ(letters(transformMotif(shared(sampleMotif()), {2.0}).value()), "AABBCC/AABBCC/DDEE--/DDEE--/");
    EXPECT_EQ(transformMotif(shared(sampleMotif()), {0.01}).value().size, (Size{1, 1}));
    EXPECT_FALSE(transformMotif(shared(sampleMotif()), {5000.0}).ok());
}

TEST(MotifTransform, OtherAnglesMakeNoNewColors)
{
    PixelImage square(Size{20, 20}, kInk);
    const TransformedMotif turned(shared(square), {1.0, 45.0});
    EXPECT_EQ(turned.size(), (Size{29, 29}));
    int covered = 0;
    for (int y = 0; y < 29; ++y) {
        for (int x = 0; x < 29; ++x) {
            if (const auto color = turned.sample(x, y)) {
                EXPECT_EQ(*color, kInk);
                ++covered;
            }
        }
    }
    EXPECT_NEAR(covered, 400, 25);
    EXPECT_FALSE(turned.sample(0, 0));
    EXPECT_TRUE(turned.sample(14, 14));
}

// ---------------------------------------------------------------- creation

TEST(MotifFromDesign, TrimsTheLayerWithoutASelection)
{
    DocumentState state = DocumentState::create({300, 200}, kTransparent);
    EXPECT_FALSE(motifFromDesign(state).ok());
    state.layers[0].pixels.setPixel(120, 30, kInk);
    state.layers[0].pixels.setPixel(140, 35, kBlue);
    const PixelImage motif = motifFromDesign(state).value();
    EXPECT_EQ(motif.size, (Size{21, 6}));
    EXPECT_EQ(motif.at(0, 0), kInk);
    EXPECT_EQ(motif.at(20, 5), kBlue);
    EXPECT_EQ(motif.at(1, 0), kTransparent);
}

TEST(MotifFromDesign, IsTransparentOutsideTheSelection)
{
    DocumentState state = DocumentState::create({300, 200}, kInk);
    auto mask = std::make_shared<MaskGrid>(state.size);
    mask->fillSpan(10, 100, 140, 255);
    mask->fillSpan(11, 100, 110, 128);
    state.selection = mask;
    const PixelImage motif = motifFromDesign(state).value();
    EXPECT_EQ(motif.size, (Size{40, 2}));
    EXPECT_EQ(motif.at(39, 0), kInk);
    EXPECT_EQ(motif.at(5, 1), (Rgba8{200, 10, 20, 128}));
    EXPECT_EQ(motif.at(10, 1), kTransparent);
}

TEST(MotifFromDesign, RefusesWhatIsTooLarge)
{
    const DocumentState state = DocumentState::create({kMaxMotifSide + 1, 10}, kInk);
    const auto motif = motifFromDesign(state);
    ASSERT_FALSE(motif.ok());
    EXPECT_EQ(motif.error().code, ErrorCode::LimitExceeded);
}

TEST(MotifPng, KeepsEveryPixelExactly)
{
    PixelImage image(Size{256, 8});
    for (int i = 0; i < 2048; ++i) // every alpha with changing colours
        image.pixels[static_cast<std::size_t>(i)]
            = {static_cast<std::uint8_t>(i * 7), static_cast<std::uint8_t>(i * 13), static_cast<std::uint8_t>(i / 8),
               static_cast<std::uint8_t>(i)};
    EXPECT_EQ(decodeMotifPng(encodeMotifPng(image).value()).value(), image);
    EXPECT_FALSE(decodeMotifPng("nonsense").ok());
    const QByteArray png = encodeMotifPng(image).value();
    for (qsizetype length = 0; length < png.size() - 4; ++length) // without the last checksum all pixels are there
        EXPECT_FALSE(decodeMotifPng(png.left(length)).ok()) << length;

    QByteArray wide;
    QBuffer buffer(&wide);
    buffer.open(QIODevice::WriteOnly);
    ASSERT_TRUE(QImage(kMaxMotifSide + 1, 1, QImage::Format_Mono).save(&buffer, "PNG"));
    EXPECT_EQ(decodeMotifPng(wide).error().code, ErrorCode::LimitExceeded);
}

// ----------------------------------------------------------------- library

TEST_F(MotifLibraryTest, KeepsMotifsBetweenSessions)
{
    QString id;
    {
        MotifLibrary library = openLibrary();
        const Result<QString> added
            = library.add(sampleMotif(), {u"  Göl\nnotu "_s, u"Flowers"_s, {u"red"_s, u" Red "_s, u""_s, u"border"_s}, u"a\nb"_s});
        ASSERT_TRUE(added.ok());
        id = added.value();
        EXPECT_TRUE(isMotifId(id));
        EXPECT_TRUE(QFile::exists(path(id + u".png"_s)));
    }
    const MotifLibrary library = openLibrary();
    EXPECT_TRUE(library.repair().isEmpty());
    const MotifInfo info = library.info(id).value();
    EXPECT_EQ(info.details, (MotifDetails{u"Göl notu"_s, u"Flowers"_s, {u"border"_s, u"red"_s}, u"a\nb"_s}));
    EXPECT_EQ(info.size, (Size{3, 2}));
    EXPECT_EQ(library.image(id).value(), sampleMotif());
    EXPECT_EQ(library.thumbnails({id, u"unknown"_s}).value().size(), 1);
    EXPECT_EQ(library.thumbnails({id}).value()[id].size(), QSize(3, 2));
    EXPECT_FALSE(library.image(u"../motifs"_s).ok());
}

TEST_F(MotifLibraryTest, SearchIgnoresCaseAndAccentsAndCombinesFilters)
{
    MotifLibrary library = openLibrary();
    const QString rose = add(library, u"Çiçek IŞIK"_s, u"Flowers"_s, {u"red"_s, u"100%"_s});
    add(library, u"border"_s, u"Borders"_s, {u"red"_s});
    add(library, u"Anchor"_s, {}, {u"blue"_s});
    EXPECT_EQ(names(library), (QStringList{u"Anchor"_s, u"border"_s, u"Çiçek IŞIK"_s}));
    EXPECT_EQ(names(library, {u"cicek"_s, {}, {}, {}}), QStringList{u"Çiçek IŞIK"_s});
    EXPECT_EQ(names(library, {u"ışık ÇİÇEK"_s, {}, {}, {}}), QStringList{u"Çiçek IŞIK"_s});
    EXPECT_EQ(names(library, {u"0%"_s, {}, {}, {}}), QStringList{u"Çiçek IŞIK"_s}); // no wildcard
    EXPECT_EQ(names(library, {u"%"_s, {}, {}, {}}).size(), 1);
    EXPECT_EQ(names(library, {u"' OR 1=1 --"_s, {}, {}, {}}).size(), 0);
    EXPECT_EQ(names(library, {{}, {}, u"red"_s, {}}).size(), 2);
    EXPECT_EQ(names(library, {{}, u"Borders"_s, u"red"_s, {}}), QStringList{u"border"_s});
    EXPECT_EQ(library.categories().value(), (QStringList{u"Borders"_s, u"Flowers"_s}));
    EXPECT_EQ(library.tags().value(), (QStringList{u"100%"_s, u"blue"_s, u"red"_s}));

    ASSERT_TRUE(library.setDetails(rose, {u"Rose"_s, u"Garden"_s, {u"pink"_s}, {}}).ok());
    EXPECT_EQ(names(library, {u"cicek"_s, {}, {}, {}}).size(), 0);
    EXPECT_EQ(names(library, {u"rose pink"_s, u"Garden"_s, u"pink"_s, {}}).size(), 1);
    EXPECT_FALSE(library.setDetails(rose, {u" \n"_s, {}, {}, {}}).ok());
    EXPECT_FALSE(library.setDetails(u"unknown"_s, {u"x"_s, {}, {}, {}}).ok());
    EXPECT_EQ(library.info(rose).value().details.name, u"Rose"_s);
}

TEST_F(MotifLibraryTest, DuplicatesTransformsAndDeletes)
{
    MotifLibrary library = openLibrary();
    const QString id = add(library, u"One"_s, u"Cat"_s, {u"t"_s});
    const qint64 collection = library.createCollection(u"Set"_s).value();
    ASSERT_TRUE(library.addToCollection(collection, {id}).ok());

    const QString copy = library.duplicate(id, u"Two"_s).value();
    EXPECT_NE(copy, id);
    EXPECT_EQ(library.info(copy).value().details, (MotifDetails{u"Two"_s, u"Cat"_s, {u"t"_s}, {}}));
    EXPECT_EQ(library.collectionsOf(copy).value(), QStringList{u"Set"_s});

    EXPECT_EQ(library.transform(id, {1.0, 90.0}).value(), id);
    EXPECT_EQ(letters(library.image(id).value()), "DA/EB/-C/");
    EXPECT_EQ(library.info(id).value().size, (Size{2, 3}));
    EXPECT_EQ(library.image(copy).value(), sampleMotif());
    const QString larger = library.transform(copy, {2.0}, u"Three"_s).value();
    EXPECT_EQ(library.info(larger).value().size, (Size{6, 4}));
    EXPECT_EQ(library.info(copy).value().size, (Size{3, 2}));

    ASSERT_TRUE(library.remove({id, larger, u"../motifs"_s}).ok());
    EXPECT_EQ(names(library), QStringList{u"Two"_s});
    EXPECT_EQ(QDir(path()).entryList({u"*.png"_s, u"*.deleted"_s}, QDir::Files), QStringList{copy + u".png"_s});
    EXPECT_FALSE(library.transform(id, {1.0, 90.0}).ok());
}

TEST_F(MotifLibraryTest, ManagesCollections)
{
    MotifLibrary library = openLibrary();
    const QString a = add(library, u"A"_s);
    const QString b = add(library, u"B"_s);
    const qint64 set = library.createCollection(u" Spring  2027 "_s).value();
    EXPECT_FALSE(library.createCollection(u"SPRING 2027"_s).ok());
    EXPECT_FALSE(library.createCollection(u"  "_s).ok());
    const qint64 other = library.createCollection(u"Other"_s).value();
    ASSERT_TRUE(library.addToCollection(set, {a, b}).ok());
    ASSERT_TRUE(library.addToCollection(set, {a}).ok()); // twice is harmless
    EXPECT_FALSE(library.addToCollection(set, {u"unknown"_s}).ok());
    EXPECT_FALSE(library.addToCollection(999, {a}).ok());
    ASSERT_TRUE(library.removeFromCollection(set, {b}).ok());
    EXPECT_EQ(names(library, {{}, {}, {}, set}), QStringList{u"A"_s});

    EXPECT_FALSE(library.renameCollection(other, u"spring 2027"_s).ok());
    ASSERT_TRUE(library.renameCollection(set, u"Autumn"_s).ok());
    const QList<MotifCollection> all = library.collections().value();
    ASSERT_EQ(all.size(), 2);
    EXPECT_EQ(all[0].name, u"Autumn"_s);
    EXPECT_EQ(all[0].count, 1);
    ASSERT_TRUE(library.removeCollection(set).ok());
    EXPECT_EQ(library.collections().value().size(), 1);
    EXPECT_EQ(names(library).size(), 2);
}

TEST_F(MotifLibraryTest, RepairsWhatACrashLeavesBehind)
{
    QString lost;
    QString changed;
    QString deleted;
    {
        MotifLibrary library = openLibrary();
        lost = add(library, u"Lost"_s);
        changed = add(library, u"Changed"_s);
        deleted = add(library, u"Deletion taken back"_s);
    }
    const QString orphan = u"11111111-2222-4333-8444-555555555555"_s;
    const QString finished = u"21111111-2222-4333-8444-555555555555"_s;
    const QByteArray png = encodeMotifPng(PixelImage(Size{7, 5}, kInk)).value();
    const auto write = [&](const QString& name, const QByteArray& data) {
        QFile file(path(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(data);
    };
    const QByteArray original = [&] {
        QFile file(path(lost + u".png"_s));
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        return file.readAll();
    }();
    ASSERT_TRUE(QFile::remove(path(lost + u".png"_s)));
    write(changed + u".png"_s, png);                                          // index not yet updated
    ASSERT_TRUE(QFile::rename(path(deleted + u".png"_s), path(deleted + u".deleted"_s))); // index not yet changed
    write(finished + u".deleted"_s, png);                                     // index already changed
    write(orphan + u".png"_s, png);                                           // index not yet written
    write(orphan + u".png.AbCdEf"_s, "half"_ba);                              // interrupted write
    write(u"holiday.png"_s, png);                                             // not ours
    write(u"31111111-2222-4333-8444-555555555555.png"_s, "not an image"_ba);

    {
        const MotifLibrary library = openLibrary();
        EXPECT_EQ(library.repair().recovered, 1);
        EXPECT_EQ(library.repair().refreshed, 1);
        EXPECT_EQ(library.repair().missing, 1);
        EXPECT_EQ(names(library), (QStringList{u"Changed"_s, u"Deletion taken back"_s, u"Recovered motif"_s}));
        EXPECT_EQ(library.info(changed).value().size, (Size{7, 5}));
        EXPECT_EQ(library.image(deleted).value(), sampleMotif());
        EXPECT_EQ(library.image(orphan).value().size, (Size{7, 5}));
        EXPECT_FALSE(QFile::exists(path(finished + u".deleted"_s)));
        EXPECT_FALSE(QFile::exists(path(orphan + u".png.AbCdEf"_s)));
        EXPECT_TRUE(QFile::exists(path(u"holiday.png"_s)));
    }
    write(lost + u".png"_s, original); // restored from a backup
    const MotifLibrary library = openLibrary();
    EXPECT_EQ(library.repair().missing, 0);
    EXPECT_EQ(library.info(lost).value().details.name, u"Lost"_s);
}

TEST_F(MotifLibraryTest, SurvivesAFailedWrite)
{
    MotifLibrary library = openLibrary();
    const QString id = add(library, u"One"_s);
    NewMotif good;
    good.details.name = u"Good"_s;
    good.png = encodeMotifPng(sampleMotif()).value();
    NewMotif bad = good;
    bad.png = "broken";
    EXPECT_FALSE(library.add(QList<NewMotif>{good, bad}).ok()); // all or none
    EXPECT_EQ(names(library), QStringList{u"One"_s});
    EXPECT_EQ(QDir(path()).entryList({u"*.png"_s}, QDir::Files).size(), 1);

    // An id that is taken must not overwrite the motif.
    good.id = id;
    const QStringList added = library.add(QList<NewMotif>{good}).value();
    EXPECT_NE(added.constFirst(), id);
}

TEST_F(MotifLibraryTest, ImportsAndExportsImages)
{
    MotifLibrary library = openLibrary();
    const QString id = add(library, u"One"_s);
    const QString file = m_directory.filePath(u"Gül deseni.png"_s);
    ASSERT_TRUE(library.exportPng(id, file).ok());
    const QString imported = library.importImageFile(file).value();
    EXPECT_EQ(library.info(imported).value().details.name, u"Gül deseni"_s);
    EXPECT_EQ(library.image(imported).value(), sampleMotif());

    QImage bitmap(5, 4, QImage::Format_RGB32);
    bitmap.fill(QColor(200, 10, 20));
    ASSERT_TRUE(bitmap.save(m_directory.filePath(u"b.bmp"_s)));
    EXPECT_EQ(library.image(library.importImageFile(m_directory.filePath(u"b.bmp"_s)).value()).value(),
              PixelImage(Size{5, 4}, kInk));
    EXPECT_FALSE(library.importImageFile(m_directory.filePath(u"none.png"_s)).ok());
    EXPECT_FALSE(library.exportPng(id, m_directory.filePath(u"no/such/folder.png"_s)).ok());
}

TEST_F(MotifLibraryTest, PackagesCarryMotifsWithTheirDetails)
{
    const QString file = m_directory.filePath(u"set.loommotif"_s);
    MotifLibrary library = openLibrary();
    const QString a = library.add(sampleMotif(), {u"Gül"_s, u"Flowers"_s, {u"red"_s}, u"note"_s}).value();
    const QString b = add(library, u"B"_s);
    ASSERT_TRUE(library.addToCollection(library.createCollection(u"Set"_s).value(), {a}).ok());
    ASSERT_TRUE(motif_package::save(library, {a, b}, file).ok());

    // The same library: nothing is doubled, unless the pixels have changed.
    EXPECT_EQ(motif_package::load(library, file).value().alreadyThere, 2);
    ASSERT_TRUE(library.transform(b, {1.0, 90.0}).ok());
    const auto again = motif_package::load(library, file).value();
    EXPECT_EQ(again.alreadyThere, 1);
    ASSERT_EQ(again.added.size(), 1);
    EXPECT_NE(again.added.constFirst(), b);
    EXPECT_EQ(letters(library.image(b).value()), "DA/EB/-C/");

    // Another computer.
    MotifLibrary other = MotifLibrary::open(m_directory.filePath(u"other"_s)).value();
    EXPECT_EQ(motif_package::load(other, file).value().added, (QStringList{a, b}));
    EXPECT_EQ(other.info(a).value().details, library.info(a).value().details);
    EXPECT_EQ(other.info(a).value().createdUtc, library.info(a).value().createdUtc);
    EXPECT_EQ(other.collectionsOf(a).value(), QStringList{u"Set"_s});
    EXPECT_EQ(other.image(a).value(), sampleMotif());
}

TEST_F(MotifLibraryTest, DamagedPackagesAreRefused)
{
    const QString file = m_directory.filePath(u"set.loommotif"_s);
    MotifLibrary library = openLibrary();
    ASSERT_TRUE(motif_package::save(library, {add(library, u"A"_s)}, file).ok());
    QFile source(file);
    ASSERT_TRUE(source.open(QIODevice::ReadOnly));
    const QByteArray good = source.readAll();
    const auto readable = [](QByteArray data) {
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        return motif_package::read(buffer).ok();
    };
    EXPECT_TRUE(readable(good));
    for (qsizetype length = 0; length < good.size(); ++length)
        ASSERT_FALSE(readable(good.left(length))) << length;
    for (qsizetype i = 0; i < good.size(); ++i) {
        if (i >= 10 && i < 16)
            continue; // the minor version and reserved bytes do not matter
        QByteArray bad = good;
        bad[i] = static_cast<char>(bad[i] ^ 0x20);
        ASSERT_FALSE(readable(bad)) << i;
    }
}

TEST_F(MotifLibraryTest, StaysFastWithThousandsOfMotifs)
{
    MotifLibrary library = openLibrary();
    const QByteArray png = encodeMotifPng(sampleMotif()).value();
    QList<NewMotif> many;
    for (int i = 0; i < 2000; ++i) {
        NewMotif motif;
        motif.details = {u"Motif %1"_s.arg(i), u"Category %1"_s.arg(i % 20), {u"tag %1"_s.arg(i % 50), u"all"_s},
                         u"Some longer notes about this motif."_s};
        motif.png = png;
        many << motif;
    }
    ASSERT_TRUE(library.add(many).ok());
    const auto fastest = [&](const MotifFilter& filter, qsizetype expected) {
        qint64 best = 1000000;
        for (int run = 0; run < 5; ++run) { // other tests may be using the computer
            QElapsedTimer timer;
            timer.start();
            const auto found = library.find(filter);
            best = std::min(best, timer.elapsed());
            EXPECT_EQ(found.value().size(), expected);
        }
        return best;
    };
    EXPECT_LT(fastest({}, 2000), 50);
    EXPECT_LT(fastest({u"motif 199"_s, {}, {}, {}}, 12), 50);
    EXPECT_LT(fastest({u"notes"_s, u"Category 3"_s, u"all"_s, {}}, 100), 50);

    QElapsedTimer timer;
    timer.start();
    const MotifLibrary again = openLibrary();
    EXPECT_TRUE(again.repair().isEmpty());
    EXPECT_LT(timer.elapsed(), 2000);
}

/// With a time limit: the answer may have been delivered just before the wait,
/// and then no further event would end it.
static void waitForEvents() { QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20); }

TEST_F(MotifLibraryTest, ThreadRunsWorkInOrderAndReportsErrors)
{
    QObject receiver;
    QStringList log;
    {
        MotifLibraryThread thread(path());
        thread.run<QString>(
            &receiver, [](MotifLibrary& library) { return library.add(sampleMotif(), {u"One"_s, {}, {}, {}}); },
            [&](const Result<QString>& id) {
                EXPECT_EQ(QThread::currentThread(), receiver.thread());
                log << (id.ok() ? u"added"_s : u"failed"_s);
            });
        thread.run<QList<MotifInfo>>(
            &receiver, [](MotifLibrary& library) { return library.find(); },
            [&](const Result<QList<MotifInfo>>& found) { log << QString::number(found.value().size()); });
        auto gone = std::make_unique<QObject>();
        thread.run<QStringList>(
            gone.get(), [](MotifLibrary& library) { return library.tags(); },
            [&](const Result<QStringList>&) { log << u"must not be called"_s; });
        gone.reset();
        while (thread.isBusy())
            waitForEvents();
        // Still finished although nobody waits for the answer.
        thread.run<QString>(
            &receiver, [](MotifLibrary& library) { return library.add(sampleMotif(), {u"Two"_s, {}, {}, {}}); }, {});
    }
    EXPECT_EQ(log, (QStringList{u"added"_s, u"1"_s}));
    EXPECT_EQ(names(openLibrary()).size(), 2);

    QFile blocked(m_directory.filePath(u"file"_s));
    ASSERT_TRUE(blocked.open(QIODevice::WriteOnly));
    MotifLibraryThread broken(m_directory.filePath(u"file/below"_s));
    bool failed = false;
    broken.run<QStringList>(&receiver, [](MotifLibrary& library) { return library.tags(); },
                            [&](const Result<QStringList>& result) { failed = !result.ok(); });
    while (broken.isBusy())
        waitForEvents();
    EXPECT_TRUE(failed);
}

// -------------------------------------------------------------------- tool

namespace {

const MotifReference kReference{"11111111-2222-4333-8444-555555555555", "Sample"};

struct Placing {
    explicit Placing(DocumentState state) : document(std::move(state)) {}
    bool place(Point at)
    {
        ToolContext context{document, kInk, {}, options, motif, {}, 1.0, {},
                            [this](ToolRefusal reason) { refusals.push_back(reason); }, {}};
        return placeMotif(context, at, [](const PixelImagePtr&) { return std::optional(kReference); });
    }
    Document document;
    ParamSet options = motifOptions();
    PixelImagePtr motif = shared(sampleMotif());
    std::vector<ToolRefusal> refusals;
};

} // namespace

TEST(MotifTool, PlacesExactPixelsCentredAndRemembersTheMotifInOneStep)
{
    Placing p(DocumentState::create({200, 150}, kTransparent));
    ASSERT_TRUE(p.place({127, 50}));
    EXPECT_EQ(region(p.document.state(), {126, 49, 3, 2}), "ABC/DE-/");
    ASSERT_EQ(p.document.state().motifs.size(), 1U);
    EXPECT_EQ(p.document.state().motifs[0], kReference);
    ASSERT_TRUE(p.document.undo());
    EXPECT_TRUE(p.document.state().motifs.empty());
    EXPECT_EQ(pixel(p.document.state(), 126, 49), kTransparent);
    EXPECT_FALSE(p.document.canUndo());
    ASSERT_TRUE(p.document.redo());

    p.options.set("rotation", ParamValue(90.0));
    ASSERT_TRUE(p.place({10, 10}));
    EXPECT_EQ(region(p.document.state(), {9, 9, 2, 3}), "DA/EB/-C/");
    EXPECT_EQ(p.document.state().motifs.size(), 1U); // listed once
    EXPECT_FALSE(p.place({10, 10}));                 // nothing changes
    EXPECT_FALSE(p.place({-50, 10}));
}

TEST(MotifTool, TransparentPartsKeepOrEraseTheDesign)
{
    Placing p(DocumentState::create({20, 20}, kInk));
    ASSERT_TRUE(p.place({5, 5}));
    EXPECT_EQ(pixel(p.document.state(), 6, 5), kInk);
    p.options.set("blend", "replace");
    ASSERT_TRUE(p.place({5, 5}));
    EXPECT_EQ(pixel(p.document.state(), 6, 5), kTransparent);
    EXPECT_EQ(pixel(p.document.state(), 7, 5), kInk);

    p.options.set("blend", "over");
    p.motif = shared(PixelImage(Size{1, 1}, Rgba8{0, 0, 0, 128}));
    ASSERT_TRUE(p.place({15, 15}));
    EXPECT_EQ(pixel(p.document.state(), 15, 15), (Rgba8{100, 5, 10, 255}));
}

TEST(MotifTool, RespectsSelectionAndDrawingAcrossTheRepeat)
{
    DocumentState state = DocumentState::create({20, 10}, kTransparent);
    state.selection = maskOf(state.size, {5, 5, 1, 5});
    Placing selected(state);
    ASSERT_TRUE(selected.place({5, 6}));
    EXPECT_EQ(region(selected.document.state(), {4, 5, 3, 2}), "-B-/-E-/");

    state.selection.reset();
    state.rapport.drawAcross = true;
    Placing across(state);
    ASSERT_TRUE(across.place({0, 0})); // corner at (-1, -1)
    EXPECT_EQ(region(across.document.state(), {19, 9, 1, 1}), "A/");
    EXPECT_EQ(region(across.document.state(), {0, 9, 2, 1}), "BC/");
    EXPECT_EQ(region(across.document.state(), {19, 0, 1, 1}), "D/");
    EXPECT_EQ(region(across.document.state(), {0, 0, 2, 1}), "E-/");
}

TEST(MotifTool, SnapsTheCornerToTheGrid)
{
    EXPECT_EQ(motifOrigin({3, 2}, {17, 17}, 0), (Point{16, 16}));
    EXPECT_EQ(motifOrigin({3, 2}, {17, 17}, 10), (Point{20, 20}));
    EXPECT_EQ(motifOrigin({3, 2}, {15, 15}, 10), (Point{10, 10}));
    EXPECT_EQ(motifOrigin({3, 2}, {-8, 0}, 10), (Point{-10, 0}));
}

TEST(MotifTool, SaysWhyItCannotWork)
{
    DocumentState state = DocumentState::create({20, 10}, kWhite);
    state.layers[0].locked = true;
    Placing p(state);
    EXPECT_FALSE(p.place({5, 5}));
    p.motif.reset();
    EXPECT_FALSE(p.place({5, 5}));
    EXPECT_EQ(p.refusals, (std::vector{ToolRefusal::LayerLocked, ToolRefusal::NoMotif}));
}

TEST(MotifTool, ShowsAnOutlineAndStaysReadyForTheNextClick)
{
    ToolRegistry registry;
    registerMotifTools(registry, {});
    const ToolDescriptor& tool = *registry.find("motif");
    Document document(DocumentState::create({50, 50}, kWhite));
    ToolContext context{document, kInk, {}, defaultParameters(tool.options), {}, {}, 1.0, {}, {}, {}};
    EXPECT_FALSE(tool.activate(context));
    context.motif = shared(PixelImage(Size{4, 2}, kInk));

    const auto interaction = tool.activate(context);
    ASSERT_TRUE(interaction);
    EXPECT_TRUE(interaction->overlay().isEmpty()); // the pointer is not known yet
    PointerSample sample;
    sample.position = {10.5, 20.5};
    interaction->hovered(sample);
    const ToolOverlay overlay = interaction->overlay();
    EXPECT_EQ(overlay.paths.size(), 4U); // the sides of the rectangle
    for (const ToolOverlay::Path& path : overlay.paths) {
        for (const PointF& point : path.points) {
            EXPECT_TRUE(point.x == 8.0 || point.x == 12.0);
            EXPECT_TRUE(point.y == 19.0 || point.y == 21.0);
        }
    }
    interaction->finish();
    EXPECT_FALSE(document.isModified());
    for (const double x : {10.5, 30.5}) {
        sample.position = {x, 20.5};
        interaction->pressed(sample);
        EXPECT_FALSE(interaction->released(sample));
    }
    EXPECT_EQ(pixel(document.state(), 8, 19), kInk);
    EXPECT_EQ(pixel(document.state(), 31, 20), kInk);
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(pixel(document.state(), 31, 20), kWhite);
    EXPECT_EQ(pixel(document.state(), 8, 19), kInk);

    sample.position = {40.5, 40.5}; // interrupted between press and release
    interaction->pressed(sample);
    interaction->finish();
    EXPECT_EQ(pixel(document.state(), 40, 40), kInk);
}

// --------------------------------------------------------------- operation

namespace {

OperationRegistry motifOperations()
{
    OperationRegistry registry;
    registerMotifOperations(registry);
    return registry;
}

} // namespace

TEST(MotifText, ComesBackUnchangedAndIsCheckedStrictly)
{
    const MotifReference reference{kReference.id, "G\xC3\xBCl: 100% \xE2\x80\x9Cred\xE2\x80\x9D"};
    const std::string text = encodeMotifText(reference, sampleMotif()).value();
    const MotifText decoded = decodeMotifText(text).value();
    EXPECT_EQ(decoded.reference, reference);
    EXPECT_EQ(decoded.image, sampleMotif());
    EXPECT_TRUE(decodeMotifText(encodeMotifText({}, sampleMotif()).value()).ok());
    EXPECT_FALSE(encodeMotifText({"../x", "x"}, sampleMotif()).ok());

    const std::string png = text.substr(text.rfind(':') + 1);
    const std::vector<std::string> wrong{"",
                                         "x",
                                         "loommotif1:",
                                         "loommotif1:::",
                                         "loommotif2::x:" + png,
                                         "loommotif1:not-an-id:x:" + png,
                                         "loommotif1::x\ny:" + png,
                                         "loommotif1::%6:" + png,
                                         "loommotif1::%00:" + png,
                                         "loommotif1::x:" + png + "!",
                                         "loommotif1::x: " + png,
                                         "loommotif1::x:" + png.substr(0, png.size() / 2),
                                         "loommotif1::x:AAAA"};
    for (const std::string& bad : wrong)
        EXPECT_FALSE(decodeMotifText(bad).ok()) << bad;
}

TEST(MotifArrange, FillsTheSelectionInEveryArrangement)
{
    const OperationRegistry registry = motifOperations();
    DocumentState state = DocumentState::create({300, 300}, kTransparent);
    state.selection = maskOf(state.size, {126, 126, 9, 6}); // across four tiles
    ParamSet parameters{{"motif", encodeMotifText(kReference, sampleMotif()).value()}};
    const auto arranged = [&] {
        const auto result = registry.run("motif.arrange", state, parameters);
        EXPECT_TRUE(result.ok()) << result.error().message;
        return region(result.value(), {126, 126, 10, 7});
    };
    EXPECT_EQ(arranged(), "ABCABCABC-/DE-DE-DE--/ABCABCABC-/DE-DE-DE--/ABCABCABC-/DE-DE-DE--/----------/");
    parameters.set("arrangement", "halfDrop");
    EXPECT_EQ(arranged(), "ABCDE-ABC-/DE-ABCDE--/ABCDE-ABC-/DE-ABCDE--/ABCDE-ABC-/DE-ABCDE--/----------/");
    parameters.set("arrangement", "brick");
    EXPECT_EQ(arranged(), "ABCABCABC-/DE-DE-DE--/CABCABCAB-/-DE-DE-DE-/ABCABCABC-/DE-DE-DE--/----------/");
    parameters.set("arrangement", "mirrored");
    EXPECT_EQ(arranged(), "ABCCBAABC-/DE--EDDE--/DE--EDDE--/ABCCBAABC-/ABCCBAABC-/DE--EDDE--/----------/");
    parameters.set("arrangement", "grid");
    parameters.set("spacingX", 1);
    parameters.set("spacingY", 1);
    EXPECT_EQ(arranged(), "ABC-ABC-A-/DE--DE--D-/----------/ABC-ABC-A-/DE--DE--D-/----------/----------/");
    parameters.set("whole", ParamValue(true));
    parameters.set("offsetX", -1);
    EXPECT_EQ(arranged(), "---ABC----/---DE-----/----------/---ABC----/---DE-----/----------/----------/");
}

TEST(MotifArrange, KeepsUntouchedTilesAndRecordsTheMotif)
{
    const OperationRegistry registry = motifOperations();
    DocumentState state = DocumentState::create({32768, 32768}, kWhite);
    state.selection = maskOf(state.size, {1000, 1000, 50, 50}, 128);
    const ParamSet parameters{{"motif", encodeMotifText(kReference, PixelImage(Size{5, 5}, kBlack)).value()}};
    const DocumentState next = registry.run("motif.arrange", state, parameters).value();
    EXPECT_NEAR(pixel(next, 1020, 1020).r, 127, 1); // soft edge of the selection
    EXPECT_EQ(next.motifs, std::vector{kReference});
    int different = 0;
    for (int y = 0; y < next.layers[0].pixels.rows(); ++y) {
        for (int x = 0; x < next.layers[0].pixels.columns(); ++x)
            different += next.layers[0].pixels.tileData({x, y}) != state.layers[0].pixels.tileData({x, y});
    }
    EXPECT_EQ(different, 4);

    Document document(state);
    ASSERT_TRUE(document.apply(next, "Arrange Motif"));
    ASSERT_TRUE(document.undo());
    EXPECT_TRUE(document.state().motifs.empty());
}

TEST(MotifArrange, RefusesInvalidInputAndCanBeCancelled)
{
    const OperationRegistry registry = motifOperations();
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    EXPECT_FALSE(registry.run("motif.arrange", state, {}).ok());
    EXPECT_FALSE(registry.run("motif.arrange", state, {{"motif", std::string("loommotif1::x:AAAA")}}).ok());
    const std::string motif = encodeMotifText(kReference, sampleMotif()).value();
    EXPECT_FALSE(registry.run("motif.arrange", state, {{"motif", motif}, {"spacingX", std::int64_t{-1}}}).ok());
    OperationContext cancelled;
    cancelled.cancelled = [] { return true; };
    EXPECT_EQ(registry.run("motif.arrange", state, {{"motif", motif}}, cancelled).error().code, ErrorCode::Cancelled);
    state.selection = std::make_shared<MaskGrid>(state.size); // nothing selected
    const DocumentState same = registry.run("motif.arrange", state, {{"motif", motif}}).value();
    EXPECT_TRUE(compareStates(state, same).isEmpty());
    state.selection.reset();
    state.layers[0].locked = true;
    EXPECT_FALSE(registry.run("motif.arrange", state, {{"motif", motif}}).ok());
}
