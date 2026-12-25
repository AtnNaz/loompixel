#include "fileio/TiffCodec.h"

#ifdef LOOM_HAVE_LIBTIFF

#include "core/Logger.h"

#include <QByteArray>
#include <QColorSpace>
#include <QIODevice>
#include <QList>
#include <QTransform>

#include <tiffio.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace loom::tiff {
namespace {

QIODevice& deviceOf(thandle_t handle) { return *static_cast<QIODevice*>(handle); }

tmsize_t readProc(thandle_t handle, void* data, tmsize_t size)
{
    return static_cast<tmsize_t>(deviceOf(handle).read(static_cast<char*>(data), size));
}
tmsize_t writeProc(thandle_t handle, void* data, tmsize_t size)
{
    return static_cast<tmsize_t>(deviceOf(handle).write(static_cast<const char*>(data), size));
}
toff_t seekProc(thandle_t handle, toff_t offset, int whence)
{
    QIODevice& device = deviceOf(handle);
    qint64 target = static_cast<qint64>(offset);
    if (whence == SEEK_CUR)
        target += device.pos();
    else if (whence == SEEK_END)
        target += device.size();
    return device.seek(target) ? static_cast<toff_t>(device.pos()) : static_cast<toff_t>(-1);
}
int closeProc(thandle_t) { return 0; }
toff_t sizeProc(thandle_t handle) { return static_cast<toff_t>(deviceOf(handle).size()); }

void logWarning(const char*, const char* format, va_list args)
{
    char text[512];
    std::vsnprintf(text, sizeof text, format, args);
    log::warning("tiff", text);
}

struct Closer {
    void operator()(TIFF* tiff) const { TIFFClose(tiff); }
};
using Handle = std::unique_ptr<TIFF, Closer>;

Handle open(QIODevice& device, const char* mode)
{
    static std::once_flag once;
    std::call_once(once, [] {
        TIFFSetErrorHandler(logWarning);
        TIFFSetWarningHandler(logWarning);
    });
    return Handle(TIFFClientOpen("image", mode, &device, readProc, writeProc, seekProc, closeProc, sizeProc, nullptr,
                                 nullptr));
}

bool readResolution(TIFF* tiff, QImage& image)
{
    float x = 0.0F;
    float y = 0.0F;
    uint16_t unit = RESUNIT_INCH;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_RESOLUTIONUNIT, &unit);
    if (!TIFFGetField(tiff, TIFFTAG_XRESOLUTION, &x) || !TIFFGetField(tiff, TIFFTAG_YRESOLUTION, &y))
        return false;
    const double perMeter = unit == RESUNIT_INCH ? 1.0 / 0.0254 : unit == RESUNIT_CENTIMETER ? 100.0 : 0.0;
    const double dotsX = static_cast<double>(x) * perMeter;
    const double dotsY = static_cast<double>(y) * perMeter;
    if (!(dotsX >= 1.0 && dotsY >= 1.0 && dotsX < 1e8 && dotsY < 1e8))
        return false;
    image.setDotsPerMeterX(static_cast<int>(std::lround(dotsX)));
    image.setDotsPerMeterY(static_cast<int>(std::lround(dotsY)));
    return true;
}

QImage flip(const QImage& image, Qt::Orientations axes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    return image.flipped(axes);
#else
    return image.mirrored(axes.testFlag(Qt::Horizontal), axes.testFlag(Qt::Vertical));
#endif
}

/// Turns pixels from the stored order into the upright picture.
QImage upright(const QImage& stored, uint16_t orientation)
{
    const auto rotated = [&](int degrees) {
        QImage image = stored.transformed(QTransform().rotate(degrees));
        image.setDotsPerMeterX(stored.dotsPerMeterY());
        image.setDotsPerMeterY(stored.dotsPerMeterX());
        return image;
    };
    switch (orientation) {
    case ORIENTATION_TOPRIGHT: return flip(stored, Qt::Horizontal);
    case ORIENTATION_BOTRIGHT: return flip(stored, Qt::Horizontal | Qt::Vertical);
    case ORIENTATION_BOTLEFT: return flip(stored, Qt::Vertical);
    case ORIENTATION_LEFTTOP: return flip(rotated(90), Qt::Horizontal);
    case ORIENTATION_RIGHTTOP: return rotated(90);
    case ORIENTATION_RIGHTBOT: return flip(rotated(270), Qt::Horizontal);
    case ORIENTATION_LEFTBOT: return rotated(270);
    default: return stored;
    }
}

struct Layout {
    uint16_t bits = 1;
    uint16_t samples = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint16_t photometric = 0;
    uint16_t orientation = ORIENTATION_TOPLEFT;
    uint16_t format = SAMPLEFORMAT_UINT;
    uint16_t extraCount = 0;
    uint16_t extra = EXTRASAMPLE_UNSPECIFIED;

    explicit Layout(TIFF* tiff)
    {
        uint16_t* extras = nullptr;
        TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &samples);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_PLANARCONFIG, &planar);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_ORIENTATION, &orientation);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &format);
        TIFFGetFieldDefaulted(tiff, TIFFTAG_EXTRASAMPLES, &extraCount, &extras);
        TIFFGetField(tiff, TIFFTAG_PHOTOMETRIC, &photometric);
        if (extraCount > 0 && extras)
            extra = extras[0];
    }
};

Error damaged() { return {ErrorCode::CorruptData, "The TIFF file is damaged."}; }

/// Copies 8-bit scanlines without any conversion.
Result<QImage> readScanlines(TIFF* tiff, const Layout& layout, int width, int height)
{
    QImage image(width, height, layout.samples == 1 ? QImage::Format_Indexed8 : QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};
    if (layout.samples == 1) {
        uint16_t* red = nullptr;
        uint16_t* green = nullptr;
        uint16_t* blue = nullptr;
        if (!TIFFGetField(tiff, TIFFTAG_COLORMAP, &red, &green, &blue))
            return damaged();
        // The standard asks for 16-bit entries, but some programs write 8-bit.
        const auto small = [](const uint16_t* map) { return std::all_of(map, map + 256, [](uint16_t v) { return v < 256; }); };
        const int shift = small(red) && small(green) && small(blue) ? 0 : 8;
        QList<QRgb> colors(256);
        for (int i = 0; i < 256; ++i)
            colors[i] = qRgb(red[i] >> shift, green[i] >> shift, blue[i] >> shift);
        image.setColorTable(colors);
    }
    std::vector<uint8_t> row(static_cast<std::size_t>(TIFFScanlineSize(tiff)));
    for (int y = 0; y < height; ++y) {
        if (TIFFReadScanline(tiff, row.data(), static_cast<uint32_t>(y)) < 0)
            return damaged();
        uchar* out = image.scanLine(y);
        if (layout.samples != 3) {
            std::memcpy(out, row.data(), static_cast<std::size_t>(width) * layout.samples);
            continue;
        }
        for (std::size_t x = 0; x < static_cast<std::size_t>(width); ++x) {
            std::copy_n(row.data() + x * 3, 3, out + x * 4);
            out[x * 4 + 3] = 255;
        }
    }
    return image;
}

Result<QImage> readConverted(TIFF* tiff, const Layout& layout, int width, int height)
{
    QImage image(width, height, QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};
    std::vector<uint32_t> raster(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    // Asking for the stored orientation keeps libtiff from flipping: it cannot
    // rotate, so upright() does all of it.
    if (!TIFFReadRGBAImageOriented(tiff, static_cast<uint32_t>(width), static_cast<uint32_t>(height), raster.data(),
                                   layout.orientation, 1))
        return Error{ErrorCode::UnsupportedFormat, "The TIFF file is damaged or uses an unsupported layout."};
    const bool premultiplied = layout.extraCount > 0
        && (layout.extra == EXTRASAMPLE_ASSOCALPHA || layout.extra == EXTRASAMPLE_UNASSALPHA);
    const uint32_t* pixel = raster.data();
    for (int y = 0; y < height; ++y) {
        uchar* out = image.scanLine(y);
        for (int x = 0; x < width; ++x, out += 4, ++pixel) {
            const unsigned alpha = TIFFGetA(*pixel);
            const auto straight = [&](unsigned v) {
                if (!premultiplied)
                    return static_cast<uchar>(v);
                return static_cast<uchar>(alpha == 0 ? 0u : std::min(255u, (v * 255u + alpha / 2) / alpha));
            };
            out[0] = straight(TIFFGetR(*pixel));
            out[1] = straight(TIFFGetG(*pixel));
            out[2] = straight(TIFFGetB(*pixel));
            out[3] = static_cast<uchar>(alpha);
        }
    }
    return image;
}

} // namespace

bool isAvailable() { return true; }

Result<Decoded> read(QIODevice& device, int maximumDimension)
{
    const Handle tiff = open(device, "rm");
    uint32_t width = 0;
    uint32_t height = 0;
    if (!tiff || !TIFFGetField(tiff.get(), TIFFTAG_IMAGEWIDTH, &width)
        || !TIFFGetField(tiff.get(), TIFFTAG_IMAGELENGTH, &height) || width == 0 || height == 0)
        return Error{ErrorCode::CorruptData, "The TIFF file is damaged or not a TIFF file."};
    if (width > static_cast<uint32_t>(maximumDimension) || height > static_cast<uint32_t>(maximumDimension))
        return Error{ErrorCode::LimitExceeded, "The image is larger than the largest supported canvas."};

    const Layout layout(tiff.get());
    const bool plainBytes = layout.bits == 8 && layout.format == SAMPLEFORMAT_UINT && !TIFFIsTiled(tiff.get())
        && (layout.planar == PLANARCONFIG_CONTIG || layout.samples == 1)
        && TIFFScanlineSize(tiff.get()) >= static_cast<tmsize_t>(width) * layout.samples;
    // A fourth channel without a stated meaning is taken as straight alpha.
    const bool rgb = layout.photometric == PHOTOMETRIC_RGB
        && (layout.samples == 3
            || (layout.samples == 4 && (layout.extraCount == 0 || layout.extra != EXTRASAMPLE_ASSOCALPHA)));
    const bool mapped = layout.photometric == PHOTOMETRIC_PALETTE && layout.samples == 1;

    Result<QImage> stored = plainBytes && (rgb || mapped)
        ? readScanlines(tiff.get(), layout, static_cast<int>(width), static_cast<int>(height))
        : readConverted(tiff.get(), layout, static_cast<int>(width), static_cast<int>(height));
    if (!stored)
        return stored.error();
    Decoded decoded{std::move(stored).value(), false};
    decoded.hasDensity = readResolution(tiff.get(), decoded.image);
    decoded.image = upright(decoded.image, layout.orientation);
    if (decoded.image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};
    uint32_t profileSize = 0;
    const void* profile = nullptr;
    const bool isColored = mapped || layout.photometric == PHOTOMETRIC_RGB || layout.photometric == PHOTOMETRIC_YCBCR;
    if (isColored && TIFFGetField(tiff.get(), TIFFTAG_ICCPROFILE, &profileSize, &profile) && profile && profileSize < 16U * 1024 * 1024)
        decoded.image.setColorSpace(QColorSpace::fromIccProfile(QByteArray(static_cast<const char*>(profile), static_cast<qsizetype>(profileSize))));
    return decoded;
}

Status write(const QImage& rgba, QIODevice& device)
{
    const Error failed{ErrorCode::WriteFailed, "Could not write the TIFF file."};
    // Classic TIFF cannot address more than 4 GB; "w8" writes BigTIFF.
    const bool big = rgba.sizeInBytes() > qint64{3} * 1024 * 1024 * 1024;
    const Handle tiff = open(device, big ? "w8" : "w");
    if (!tiff)
        return failed;
    const bool alpha = rgba.hasAlphaChannel();
    const QImage image = rgba.convertToFormat(alpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory to write the image."};

    TIFF* t = tiff.get();
    TIFFSetField(t, TIFFTAG_IMAGEWIDTH, static_cast<uint32_t>(image.width()));
    TIFFSetField(t, TIFFTAG_IMAGELENGTH, static_cast<uint32_t>(image.height()));
    TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, alpha ? 4 : 3);
    TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(t, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
    TIFFSetField(t, TIFFTAG_PREDICTOR, PREDICTOR_HORIZONTAL);
    if (alpha) {
        const uint16_t kind = EXTRASAMPLE_UNASSALPHA;
        TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &kind);
    }
    TIFFSetField(t, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH);
    TIFFSetField(t, TIFFTAG_XRESOLUTION, image.dotsPerMeterX() * 0.0254);
    TIFFSetField(t, TIFFTAG_YRESOLUTION, image.dotsPerMeterY() * 0.0254);
    TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, TIFFDefaultStripSize(t, 0));

    std::vector<uchar> row(static_cast<std::size_t>(image.width()) * (alpha ? 4 : 3));
    for (int y = 0; y < image.height(); ++y) {
        // The predictor modifies its input, so give it a copy.
        std::memcpy(row.data(), image.constScanLine(y), row.size());
        if (TIFFWriteScanline(t, row.data(), static_cast<uint32_t>(y)) < 0)
            return failed;
    }
    if (!TIFFFlush(t))
        return failed;
    return okStatus();
}

} // namespace loom::tiff

#else

namespace loom::tiff {

bool isAvailable() { return false; }
Result<Decoded> read(QIODevice&, int) { return Error{ErrorCode::UnsupportedFormat, "Built without TIFF support."}; }
Status write(const QImage&, QIODevice&) { return Error{ErrorCode::UnsupportedFormat, "Built without TIFF support."}; }

} // namespace loom::tiff

#endif
