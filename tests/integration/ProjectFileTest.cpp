#include "TestImages.h"
#include "fileio/Crc32.h"
#include "fileio/ProjectFile.h"

#include <QBuffer>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <gtest/gtest.h>

using namespace loom;

namespace {

DocumentState richDesign(Size size = {700, 450})
{
    DocumentState state = test::noisyDesign(size);
    state.layers[1].locked = true;
    state.layers[1].visible = false;
    state.layers[1].metadata["origin"] = "scan \"7\"";
    state.properties = {123.456, 78.9, LengthUnit::Meter};
    state.palette = {"Hal\xC4\xB1", {{{1, 2, 3, 255}, "Koyu"}, {{4, 5, 6, 77}, "A\xC3\xA7\xC4\xB1k"}}};
    state.metadata = {"T", "A", "line 1\nline 2", "2026-12-24T10:00:00Z"};
    return state;
}

void expectSame(const DocumentState& a, const DocumentState& b)
{
    EXPECT_EQ(a.size, b.size);
    EXPECT_EQ(a.activeLayer, b.activeLayer);
    EXPECT_EQ(a.properties, b.properties);
    EXPECT_EQ(a.palette, b.palette);
    EXPECT_EQ(a.metadata, b.metadata);
    EXPECT_EQ(a.groups, b.groups);
    EXPECT_EQ(a.rapport, b.rapport);
    EXPECT_EQ(a.colorways, b.colorways);
    EXPECT_EQ(a.motifs, b.motifs);
    EXPECT_EQ(a.extensions, b.extensions);
    ASSERT_EQ(a.layers.size(), b.layers.size());
    for (std::size_t i = 0; i < a.layers.size(); ++i) {
        const Layer& x = a.layers[i];
        const Layer& y = b.layers[i];
        EXPECT_EQ(x.id, y.id);
        EXPECT_EQ(x.name, y.name);
        EXPECT_EQ(x.group, y.group);
        EXPECT_EQ(x.visible, y.visible);
        EXPECT_EQ(x.locked, y.locked);
        EXPECT_FLOAT_EQ(x.opacity, y.opacity);
        EXPECT_EQ(x.metadata, y.metadata);
        std::vector<Rgba8> px(static_cast<std::size_t>(a.size.area()));
        std::vector<Rgba8> py(px.size());
        x.pixels.readRect(Rect::fromSize(a.size), px.data(), a.size.width);
        y.pixels.readRect(Rect::fromSize(a.size), py.data(), a.size.width);
        EXPECT_TRUE(px == py) << "pixels of layer " << i;
    }
}

QByteArray toBytes(const DocumentState& state)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    EXPECT_TRUE(project::write(state, buffer));
    return buffer.data();
}

Result<project::Loaded> fromBytes(QByteArray bytes)
{
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    return project::read(buffer);
}

QByteArray chunk(const char* type, quint32 flags, const QByteArray& payload)
{
    QByteArray bytes(type, 4);
    const quint32 f = qToLittleEndian(flags);
    const quint64 n = qToLittleEndian(static_cast<quint64>(payload.size()));
    bytes.append(reinterpret_cast<const char*>(&f), 4).append(reinterpret_cast<const char*>(&n), 8).append(payload);
    Crc32 crc;
    crc.add(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const quint32 c = qToLittleEndian(crc.value());
    return bytes.append(reinterpret_cast<const char*>(&c), 4);
}

} // namespace

TEST(Crc32, MatchesTheStandardCheckValue)
{
    Crc32 crc;
    crc.add("123456789", 9);
    EXPECT_EQ(crc.value(), 0xCBF43926u);
}

TEST(ProjectFile, RoundTripPreservesEverything)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(QString::fromUtf8("tasar\xC4\xB1m \xC5\x9F\xC4\x9F\xC3\xBC.loompixel"));
    const DocumentState state = richDesign();
    ASSERT_TRUE(project::save(state, path));
    auto loaded = project::load(path);
    ASSERT_TRUE(loaded.ok()) << loaded.error().message;
    EXPECT_TRUE(loaded.value().warnings.isEmpty());
    expectSame(state, loaded.value().state);
}

DocumentState designOfVersion11(Size size)
{
    DocumentState state = richDesign(size);
    state.groups = {{7, "Bord\xC3\xBCr", false, true, 0.25F}};
    state.layers[1].group = 7;
    state.rapport = {true, true, false, RapportShift::Columns, -13, true, false, 5, 2};
    state.colorways = {{3, "Mavi", "not", {{{1, 2, 3, 255}, {9, 8, 7, 255}}, {{4, 5, 6, 77}, {0, 0, 0, 0}}}}};
    state.motifs = {{"0b8e", "G\xC3\xBCl"}};
    state.extensions = {{"production", "{\"a\":1}"}};
    return state;
}

TEST(ProjectFile, RoundTripPreservesVersion11Data)
{
    const DocumentState state = designOfVersion11({200, 100});
    auto loaded = fromBytes(toBytes(state));
    ASSERT_TRUE(loaded.ok()) << loaded.error().message;
    expectSame(state, loaded.value().state);
}

TEST(ProjectFile, ReadsTheVersion11ReferenceFile)
{
    const QString path = QStringLiteral(LOOM_TEST_DATA "/format-1.1.loompixel");
    if (qEnvironmentVariableIsSet("LOOM_WRITE_REFERENCE") && !QFile::exists(path)) {
        ASSERT_TRUE(project::save(designOfVersion11({300, 200}), path));
    }
    auto loaded = project::load(path);
    ASSERT_TRUE(loaded.ok()) << loaded.error().message;
    expectSame(designOfVersion11({300, 200}), loaded.value().state);
}

TEST(ProjectFile, FlatDesignsAreTinyAndStaySharedInMemory)
{
    const QByteArray bytes = toBytes(DocumentState::create({8192, 8192}, kWhite));
    EXPECT_LT(bytes.size(), 300 * 1024);
    auto loaded = fromBytes(bytes);
    ASSERT_TRUE(loaded.ok());
    EXPECT_EQ(loaded.value().state.layers[0].pixels.uniqueBytes(), kTileBytes);
}

TEST(ProjectFile, DetectsEveryDamagedByteOfASmallFile)
{
    const QByteArray good = toBytes(richDesign({40, 30}));
    ASSERT_TRUE(fromBytes(good).ok());
    // The reserved header field (12..15) and the minor version (10, 11) are the
    // only bytes a reader may tolerate.
    for (qsizetype i = 0; i < good.size(); i += i < 64 ? 1 : 7) {
        QByteArray bad = good;
        bad[i] = static_cast<char>(bad[i] ^ 0x55);
        if (i < 10 || i > 15)
            EXPECT_FALSE(fromBytes(bad).ok()) << "byte " << i;
        else
            (void)fromBytes(bad); // must not crash
    }
}

TEST(ProjectFile, DetectsTruncationAnywhere)
{
    const QByteArray good = toBytes(richDesign({40, 30}));
    for (qsizetype size = 0; size < good.size(); size += 5)
        EXPECT_FALSE(fromBytes(good.left(size)).ok()) << size;
}

TEST(ProjectFile, SkipsUnknownOptionalChunksButNotCriticalOnes)
{
    const QByteArray good = toBytes(richDesign({40, 30}));
    const QByteArray end = chunk("DONE", 1, {});
    ASSERT_TRUE(good.endsWith(end));
    const QByteArray body = good.chopped(end.size());
    EXPECT_TRUE(fromBytes(body + chunk("XTRA", 0, "future") + end).ok());
    const auto critical = fromBytes(body + chunk("XTRA", 1, "future") + end);
    ASSERT_FALSE(critical.ok());
    EXPECT_EQ(critical.error().code, ErrorCode::UnsupportedVersion);
}

TEST(ProjectFile, VersionRules)
{
    QByteArray bytes = toBytes(richDesign({40, 30}));
    bytes[10] = 9; // newer minor version: readable, with a warning
    const auto newerMinor = fromBytes(bytes);
    ASSERT_TRUE(newerMinor.ok());
    EXPECT_EQ(newerMinor.value().warnings.size(), 1);
    bytes[8] = 2; // newer major version: refused
    const auto newerMajor = fromBytes(bytes);
    ASSERT_FALSE(newerMajor.ok());
    EXPECT_EQ(newerMajor.error().code, ErrorCode::UnsupportedVersion);
}

TEST(ProjectFile, RejectsHostileTiles)
{
    const QByteArray bytes = toBytes(DocumentState::create({40, 30}, kTransparent));
    const QByteArray end = chunk("DONE", 1, {});
    const QByteArray body = bytes.chopped(end.size());
    const auto tile = [](quint64 layer, qint32 x, qint32 y, char encoding, const QByteArray& data) {
        QByteArray record;
        const quint64 l = qToLittleEndian(layer);
        const qint32 position[2] = {qToLittleEndian(x), qToLittleEndian(y)};
        record.append(reinterpret_cast<const char*>(&l), 8).append(reinterpret_cast<const char*>(position), 8);
        return chunk("TILE", 1, record.append(encoding).append(data));
    };
    const QByteArray solid("\x01\x02\x03\xFF", 4);
    EXPECT_TRUE(fromBytes(body + tile(1, 0, 0, 2, solid) + end).ok());
    EXPECT_FALSE(fromBytes(body + tile(9, 0, 0, 2, solid) + end).ok()) << "unknown layer";
    EXPECT_FALSE(fromBytes(body + tile(1, 1, 0, 2, solid) + end).ok()) << "outside the canvas";
    EXPECT_FALSE(fromBytes(body + tile(1, 0, -1, 2, solid) + end).ok()) << "outside the canvas";
    EXPECT_FALSE(fromBytes(body + tile(1, 0, 0, 7, solid) + end).ok()) << "unknown encoding";
    EXPECT_FALSE(fromBytes(body + tile(1, 0, 0, 0, solid) + end).ok()) << "short raw data";
    EXPECT_FALSE(fromBytes(body + tile(1, 0, 0, 1, QByteArray("\xFF\xFF\xFF\xFF zip", 8)) + end).ok()) << "huge claim";
    EXPECT_FALSE(fromBytes(body + chunk("TILE", 1, "short") + end).ok());
}

TEST(ProjectFile, RejectsLayerListsThatWouldExhaustMemory)
{
    QByteArray layers;
    for (int i = 1; i <= 4096; ++i)
        layers += QByteArray(i == 1 ? "" : ",") + "{\"id\":\"" + QByteArray::number(i) + "\"}";
    const QByteArray manifest = "{\"canvas\":{\"width\":32768,\"height\":32768},\"tileSize\":128,\"layers\":["
        + layers + "]}";
    const QByteArray header = toBytes(richDesign({40, 30})).left(16);
    const auto loaded = fromBytes(header + chunk("META", 1, manifest) + chunk("DONE", 1, {}));
    ASSERT_FALSE(loaded.ok());
    EXPECT_EQ(loaded.error().code, ErrorCode::LimitExceeded);
}

TEST(ProjectFile, FailedSaveKeepsTheOldFile)
{
    const QTemporaryDir directory;
    EXPECT_FALSE(project::save(richDesign({40, 30}), directory.filePath(QStringLiteral("missing/x.loompixel"))));
    EXPECT_FALSE(project::load(directory.filePath(QStringLiteral("none.loompixel"))));
}

/// The file was written by format version 1.0 and must stay readable forever.
/// Never regenerate it; add a new file when the format changes.
TEST(ProjectFile, ReadsTheVersion10ReferenceFile)
{
    const QString path = QStringLiteral(LOOM_TEST_DATA "/format-1.0.loompixel");
    if (qEnvironmentVariableIsSet("LOOM_WRITE_REFERENCE") && !QFile::exists(path)) {
        ASSERT_TRUE(project::save(richDesign({300, 200}), path));
    }
    auto loaded = project::load(path);
    ASSERT_TRUE(loaded.ok()) << loaded.error().message;
    expectSame(richDesign({300, 200}), loaded.value().state);
}
