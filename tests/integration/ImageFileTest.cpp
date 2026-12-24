#include "TestImages.h"
#include "fileio/ImageFile.h"
#include "fileio/TiffCodec.h"

#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

std::vector<Rgba8> pixelsOf(const DocumentState& state)
{
    std::vector<Rgba8> pixels(static_cast<std::size_t>(state.size.area()));
    state.layers.at(0).pixels.readRect(Rect::fromSize(state.size), pixels.data(), state.size.width);
    return pixels;
}

DocumentState flatDesign(bool transparent)
{
    DocumentState state = test::noisyDesign({333, 211});
    state.layers.pop_back();
    state.activeLayer = 1;
    if (transparent)
        state.layers[0].pixels.fillSpan(3, 0, 50, {9, 8, 7, 40});
    else
        for (int y = 0; y < 211; ++y)
            state.layers[0].pixels.fillSpan(y, 100, 200, {9, 8, 7, 255});
    state.properties = {150.0, 75.0, LengthUnit::Centimeter};
    return state;
}

} // namespace

TEST(ImageFile, LosslessFormatsRoundTripExactly)
{
    const QTemporaryDir directory;
    for (const bool transparent : {true, false}) {
        const DocumentState state = flatDesign(transparent);
        for (const auto& [format, name] : {std::pair{ImageFormat::Png, u"a.png"_s}, {ImageFormat::Tiff, u"a.tif"_s},
                                           {ImageFormat::Bmp, u"a.bmp"_s}}) {
            if (!isImageFormatAvailable(format) || (transparent && !supportsTransparency(format)))
                continue;
            const QString path = directory.filePath(name);
            ExportOptions options;
            options.format = format;
            ASSERT_TRUE(exportImage(state, path, options)) << name.toStdString();
            const auto back = importImage(path);
            ASSERT_TRUE(back.ok()) << back.error().message;
            EXPECT_EQ(back.value().size, state.size);
            EXPECT_TRUE(pixelsOf(back.value()) == pixelsOf(state)) << name.toStdString() << transparent;
            EXPECT_NEAR(back.value().properties.pixelsPerInchX, 150.0, 0.05);
            EXPECT_NEAR(back.value().properties.pixelsPerInchY, 75.0, 0.05);
        }
    }
}

TEST(ImageFile, JpegIsCloseAndUsesTheBackground)
{
    const QTemporaryDir directory;
    const DocumentState state = DocumentState::create({64, 64}, kTransparent);
    ExportOptions options;
    options.format = ImageFormat::Jpeg;
    options.background = {200, 100, 50, 255};
    const QString path = directory.filePath(u"a.jpg"_s);
    ASSERT_TRUE(exportImage(state, path, options));
    const auto back = importImage(path);
    ASSERT_TRUE(back.ok());
    const Rgba8 pixel = back.value().layers[0].pixels.pixel(30, 30);
    EXPECT_NEAR(pixel.r, 200, 3);
    EXPECT_NEAR(pixel.g, 100, 3);
    EXPECT_NEAR(pixel.b, 50, 3);
    EXPECT_EQ(pixel.a, 255);
}

TEST(ImageFile, IndexedImagesBringTheirPalette)
{
    const QTemporaryDir directory;
    QImage image(20, 10, QImage::Format_Indexed8);
    image.setColorTable({qRgb(1, 2, 3), qRgb(200, 100, 50), qRgb(1, 2, 3)});
    image.fill(1);
    const QString path = directory.filePath(u"indexed.png"_s);
    ASSERT_TRUE(image.save(path));
    const auto imported = importImage(path);
    ASSERT_TRUE(imported.ok());
    ASSERT_EQ(imported.value().palette.entries.size(), 2u);
    EXPECT_EQ(imported.value().palette.entries[1].color, (Rgba8{200, 100, 50, 255}));
    EXPECT_EQ(imported.value().layers[0].pixels.pixel(5, 5), (Rgba8{200, 100, 50, 255}));
}

TEST(ImageFile, ReportsUnreadableFiles)
{
    const QTemporaryDir directory;
    const auto missing = importImage(directory.filePath(u"none.png"_s));
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, ErrorCode::FileNotFound);
    for (const QString& name : {u"bad.png"_s, u"bad.tif"_s, u"bad.jpg"_s, u"bad.bmp"_s}) {
        QFile file(directory.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("this is not an image");
        file.close();
        EXPECT_FALSE(importImage(file.fileName()).ok()) << name.toStdString();
    }
}

TEST(ImageFile, RecognisesExtensions)
{
    EXPECT_EQ(imageFormatFromPath(u"a/b.PNG"_s), ImageFormat::Png);
    EXPECT_EQ(imageFormatFromPath(u"b.jpeg"_s), ImageFormat::Jpeg);
    EXPECT_EQ(imageFormatFromPath(u"b.tiff"_s), ImageFormat::Tiff);
    EXPECT_FALSE(imageFormatFromPath(u"b.gif"_s));
    EXPECT_FALSE(imageFormatFromPath(u"png"_s));
}
