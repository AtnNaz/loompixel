// Files that other programs write and LoomPixel does not, made with libtiff.

#include "fileio/ImageFile.h"
#include "fileio/TiffCodec.h"

#include <QColorSpace>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>
#include <tiffio.h>

#include <functional>

using namespace loom;

namespace {

/// Writes 8-bit rows of `samples` channels after `configure` has set more tags.
QString writeTiff(const QTemporaryDir& directory, int width, int height, uint16_t samples, uint16_t photometric,
                  std::vector<uint8_t> pixels, const std::function<void(TIFF*)>& configure)
{
    const QString path = directory.filePath(QStringLiteral("foreign.tif"));
    TIFF* tiff = TIFFOpen(QFile::encodeName(path).constData(), "w");
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(width));
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(height));
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, samples);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, photometric);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, static_cast<uint32_t>(height));
    configure(tiff);
    for (int y = 0; y < height; ++y)
        TIFFWriteScanline(tiff, pixels.data() + y * width * samples, static_cast<uint32_t>(y));
    TIFFClose(tiff);
    return path;
}

} // namespace

TEST(Tiff, EveryOrientationComesInUpright)
{
    // Stored 3 x 2; the first stored pixel is red, the last one blue.
    std::vector<uint8_t> pixels(3 * 2 * 3, 255);
    pixels[1] = pixels[2] = 0;
    pixels[15] = pixels[16] = 0;
    struct Expected {
        uint16_t orientation;
        Size size;
        Point first, last;
    };
    // Per TIFF 6.0: where row 0 and column 0 of the stored data are.
    for (const Expected& e : {Expected{1, {3, 2}, {0, 0}, {2, 1}}, Expected{2, {3, 2}, {2, 0}, {0, 1}},
                              Expected{3, {3, 2}, {2, 1}, {0, 0}}, Expected{4, {3, 2}, {0, 1}, {2, 0}},
                              Expected{5, {2, 3}, {0, 0}, {1, 2}}, Expected{6, {2, 3}, {1, 0}, {0, 2}},
                              Expected{7, {2, 3}, {1, 2}, {0, 0}}, Expected{8, {2, 3}, {0, 2}, {1, 0}}}) {
        const QTemporaryDir directory;
        const auto image = importImage(writeTiff(directory, 3, 2, 3, PHOTOMETRIC_RGB, pixels, [&](TIFF* tiff) {
            TIFFSetField(tiff, TIFFTAG_ORIENTATION, e.orientation);
            TIFFSetField(tiff, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
            TIFFSetField(tiff, TIFFTAG_XRESOLUTION, 200.0);
            TIFFSetField(tiff, TIFFTAG_YRESOLUTION, 50.0);
        }));
        ASSERT_TRUE(image.ok());
        const DocumentState& state = image.value();
        ASSERT_EQ(state.size, e.size) << e.orientation;
        EXPECT_EQ(state.layers[0].pixels.pixel(e.first.x, e.first.y), (Rgba8{255, 0, 0, 255})) << e.orientation;
        EXPECT_EQ(state.layers[0].pixels.pixel(e.last.x, e.last.y), (Rgba8{0, 0, 255, 255})) << e.orientation;
        EXPECT_NEAR(state.properties.pixelsPerInchX, e.orientation >= 5 ? 50 : 200, 0.1);
    }
}

TEST(Tiff, FourthChannelWithoutAMeaningLeavesColorsAlone)
{
    for (const bool tagged : {false, true}) {
        const QTemporaryDir directory;
        const auto image = importImage(
            writeTiff(directory, 1, 1, 4, PHOTOMETRIC_RGB, {100, 80, 60, 128}, [&](TIFF* tiff) {
                const uint16_t kind = EXTRASAMPLE_UNSPECIFIED;
                if (tagged)
                    TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &kind);
            }));
        ASSERT_TRUE(image.ok());
        EXPECT_EQ(image.value().layers[0].pixels.pixel(0, 0), (Rgba8{100, 80, 60, 128})) << tagged;
        EXPECT_EQ(image.value().properties, DesignProperties{}) << "the file states no resolution";
    }
}

TEST(Tiff, ColorMappedFilesBringTheirPalette)
{
    const QTemporaryDir directory;
    std::vector<uint16_t> red(256);
    std::vector<uint16_t> green(256);
    std::vector<uint16_t> blue(256);
    red[1] = 200 * 257;
    green[1] = 100 * 257;
    blue[1] = 50 * 257;
    const auto image = importImage(
        writeTiff(directory, 2, 1, 1, PHOTOMETRIC_PALETTE, {0, 1}, [&](TIFF* tiff) {
            TIFFSetField(tiff, TIFFTAG_COLORMAP, red.data(), green.data(), blue.data());
        }));
    ASSERT_TRUE(image.ok());
    EXPECT_EQ(image.value().layers[0].pixels.pixel(1, 0), (Rgba8{200, 100, 50, 255}));
    EXPECT_EQ(image.value().palette.entries.size(), 2u);
}

TEST(Tiff, ProfilesAreConverted)
{
    const QByteArray profile = QColorSpace(QColorSpace::AdobeRgb).iccProfile();
    ASSERT_FALSE(profile.isEmpty());
    const QTemporaryDir directory;
    const auto read = [&](const QByteArray& embedded) {
        const QString path = writeTiff(directory, 1, 1, 3, PHOTOMETRIC_RGB, {150, 100, 60}, [&](TIFF* tiff) {
            TIFFSetField(tiff, TIFFTAG_ICCPROFILE, static_cast<uint32_t>(embedded.size()), embedded.constData());
        });
        const Result<DocumentState> design = importImage(path);
        return design.ok() ? design.value().layers.at(0).pixels.pixel(0, 0) : Rgba8{};
    };
    EXPECT_NEAR(read(profile).r, 167, 1);
    // Associated alpha takes another way through the reader.
    const QString path = writeTiff(directory, 1, 1, 4, PHOTOMETRIC_RGB, {150, 100, 60, 255}, [&](TIFF* tiff) {
        const uint16_t alpha = EXTRASAMPLE_ASSOCALPHA;
        TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, &alpha);
        TIFFSetField(tiff, TIFFTAG_ICCPROFILE, static_cast<uint32_t>(profile.size()), profile.constData());
    });
    EXPECT_NEAR(importImage(path).value().layers.at(0).pixels.pixel(0, 0).r, 167, 1);
    EXPECT_EQ(read(QByteArray("not a profile")), (Rgba8{150, 100, 60, 255}));
    EXPECT_EQ(read(profile.first(profile.size() / 2)), (Rgba8{150, 100, 60, 255}));
}
