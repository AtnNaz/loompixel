#include "fileio/TiffCodec.h"

#ifdef LOOM_HAVE_LIBTIFF

#include "core/Logger.h"

#include <QIODevice>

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

void readResolution(TIFF* tiff, QImage& image)
{
    float x = 0.0F;
    float y = 0.0F;
    uint16_t unit = RESUNIT_INCH;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_RESOLUTIONUNIT, &unit);
    if (!TIFFGetField(tiff, TIFFTAG_XRESOLUTION, &x) || !TIFFGetField(tiff, TIFFTAG_YRESOLUTION, &y))
        return;
    const double perMeter = unit == RESUNIT_INCH ? 1.0 / 0.0254 : unit == RESUNIT_CENTIMETER ? 100.0 : 0.0;
    const double dotsX = static_cast<double>(x) * perMeter;
    const double dotsY = static_cast<double>(y) * perMeter;
    if (dotsX >= 1.0 && dotsY >= 1.0 && dotsX < 1e8 && dotsY < 1e8) {
        image.setDotsPerMeterX(static_cast<int>(std::lround(dotsX)));
        image.setDotsPerMeterY(static_cast<int>(std::lround(dotsY)));
    }
}

} // namespace

bool isAvailable() { return true; }

Result<QImage> read(QIODevice& device, int maximumDimension)
{
    const Handle tiff = open(device, "rm");
    uint32_t width = 0;
    uint32_t height = 0;
    if (!tiff || !TIFFGetField(tiff.get(), TIFFTAG_IMAGEWIDTH, &width)
        || !TIFFGetField(tiff.get(), TIFFTAG_IMAGELENGTH, &height) || width == 0 || height == 0)
        return Error{ErrorCode::CorruptData, "The TIFF file is damaged or not a TIFF file."};
    if (width > static_cast<uint32_t>(maximumDimension) || height > static_cast<uint32_t>(maximumDimension))
        return Error{ErrorCode::LimitExceeded, "The image is larger than the largest supported canvas."};

    QImage image(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};

    uint16_t bits = 1;
    uint16_t samples = 1;
    uint16_t planar = PLANARCONFIG_CONTIG;
    uint16_t photometric = 0;
    uint16_t orientation = ORIENTATION_TOPLEFT;
    uint16_t format = SAMPLEFORMAT_UINT;
    uint16_t extraCount = 0;
    uint16_t* extras = nullptr;
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_SAMPLESPERPIXEL, &samples);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_ORIENTATION, &orientation);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_SAMPLEFORMAT, &format);
    TIFFGetFieldDefaulted(tiff.get(), TIFFTAG_EXTRASAMPLES, &extraCount, &extras);
    TIFFGetField(tiff.get(), TIFFTAG_PHOTOMETRIC, &photometric);

    const bool straightAlpha = samples == 4 && extraCount == 1 && extras && extras[0] == EXTRASAMPLE_UNASSALPHA;
    const bool direct = bits == 8 && format == SAMPLEFORMAT_UINT && planar == PLANARCONFIG_CONTIG
        && photometric == PHOTOMETRIC_RGB && orientation == ORIENTATION_TOPLEFT && !TIFFIsTiled(tiff.get())
        && (samples == 3 || straightAlpha) && TIFFScanlineSize(tiff.get()) >= tmsize_t{width} * samples;
    if (direct) {
        std::vector<uint8_t> row(static_cast<std::size_t>(TIFFScanlineSize(tiff.get())));
        for (uint32_t y = 0; y < height; ++y) {
            if (TIFFReadScanline(tiff.get(), row.data(), y) < 0)
                return Error{ErrorCode::CorruptData, "The TIFF file is damaged."};
            uchar* out = image.scanLine(static_cast<int>(y));
            if (samples == 4) {
                std::memcpy(out, row.data(), static_cast<std::size_t>(width) * 4);
            } else {
                for (uint32_t x = 0; x < width; ++x) {
                    std::copy_n(row.data() + std::size_t{x} * 3, 3, out + std::size_t{x} * 4);
                    out[std::size_t{x} * 4 + 3] = 255;
                }
            }
        }
        readResolution(tiff.get(), image);
        return image;
    }

    std::vector<uint32_t> raster(static_cast<std::size_t>(width) * height);
    if (!TIFFReadRGBAImageOriented(tiff.get(), width, height, raster.data(), ORIENTATION_TOPLEFT, 1))
        return Error{ErrorCode::UnsupportedFormat, "The TIFF file is damaged or uses an unsupported layout."};
    for (uint32_t y = 0; y < height; ++y) {
        uchar* out = image.scanLine(static_cast<int>(y));
        for (uint32_t x = 0; x < width; ++x, out += 4) {
            const uint32_t pixel = raster[static_cast<std::size_t>(y) * width + x];
            const unsigned alpha = TIFFGetA(pixel);
            // libtiff returns premultiplied colour.
            const auto straight = [alpha](unsigned v) {
                return static_cast<uchar>(alpha == 0 ? 0u : std::min(255u, (v * 255u + alpha / 2) / alpha));
            };
            out[0] = straight(TIFFGetR(pixel));
            out[1] = straight(TIFFGetG(pixel));
            out[2] = straight(TIFFGetB(pixel));
            out[3] = static_cast<uchar>(alpha);
        }
    }
    readResolution(tiff.get(), image);
    return image;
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
Result<QImage> read(QIODevice&, int) { return Error{ErrorCode::UnsupportedFormat, "Built without TIFF support."}; }
Status write(const QImage&, QIODevice&) { return Error{ErrorCode::UnsupportedFormat, "Built without TIFF support."}; }

} // namespace loom::tiff

#endif
