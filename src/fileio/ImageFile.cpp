#include "fileio/ImageFile.h"

#include "core/Parallel.h"
#include "fileio/TiffCodec.h"
#include "files/SaveFile.h"
#include "rendering/Compositor.h"

#include <QColorSpace>
#include <QColorTransform>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

/// Steps of 255 by which profiles of the same colour space may differ.
constexpr int kSameColorSpace = 3;
constexpr double kInchesPerMeter = 1.0 / 0.0254;

const char* qtFormatName(ImageFormat format)
{
    switch (format) {
    case ImageFormat::Png: return "png";
    case ImageFormat::Jpeg: return "jpg";
    case ImageFormat::Bmp: return "bmp";
    case ImageFormat::Tiff: return "tiff";
    }
    return "";
}

Error tooLarge()
{
    return {ErrorCode::LimitExceeded,
            u"The image is larger than %1 pixels per side."_s.arg(kMaxCanvasDimension).toStdString()};
}

/// Whether the file itself states a resolution. Qt does not tell: for files
/// without one it reports the density of the screen.
bool statesDensity(QIODevice& file)
{
    const QByteArray head = file.peek(256 * 1024);
    const auto at = [&](qsizetype i) { return i < head.size() ? static_cast<quint8>(head[i]) : quint8{0}; };
    if (head.startsWith("\x89PNG\r\n\x1A\n")) {
        for (qsizetype i = 8; i + 8 <= head.size();) {
            const QByteArray type = head.mid(i + 4, 4);
            if (type == "pHYs")
                return at(i + 16) == 1; // unit: metre
            if (type == "IDAT")
                return false;
            i += 12 + qsizetype{qFromBigEndian<quint32>(head.constData() + i)};
        }
        return false;
    }
    if (head.startsWith("BM") && head.size() >= 46)
        return qFromLittleEndian<qint32>(head.constData() + 38) > 0 && qFromLittleEndian<qint32>(head.constData() + 42) > 0;
    if (head.startsWith("\xFF\xD8")) {
        for (qsizetype i = 2; i + 4 <= head.size() && at(i) == 0xFF && at(i + 1) != 0xDA;) {
            if (at(i + 1) == 0xE0 && head.mid(i + 4, 4) == "JFIF")
                return at(i + 11) == 1 || at(i + 11) == 2; // per inch or per centimetre
            i += 2 + at(i + 2) * 256 + at(i + 3);
        }
    }
    return false;
}

struct DecodedImage {
    QImage image;
    bool hasDensity = false;
};

Result<DecodedImage> readImage(const QString& path)
{
    QFile file(path);
    if (!file.exists())
        return Error{ErrorCode::FileNotFound, "The file does not exist."};
    if (!file.open(QIODevice::ReadOnly))
        return Error{ErrorCode::ReadFailed, file.errorString().toStdString()};
    if (tiff::isAvailable() && imageFormatFromPath(path) == ImageFormat::Tiff) {
        Result<tiff::Decoded> decoded = tiff::read(file, kMaxCanvasDimension);
        if (!decoded)
            return decoded.error();
        return DecodedImage{decoded.value().image, decoded.value().hasDensity};
    }
    bool hasDensity = statesDensity(file);

    // Qt refuses images above 256 MB by default. The canvas limit applies here.
    QImageReader::setAllocationLimit(0);
    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    if (const QSize size = reader.size(); size.width() > kMaxCanvasDimension || size.height() > kMaxCanvasDimension)
        return tooLarge();
    QImage image;
    if (!reader.read(&image))
        return Error{ErrorCode::ReadFailed, reader.errorString().toStdString()};
    // Any other value than the screen's must have come from the file.
    const QImage unset(1, 1, QImage::Format_RGB32);
    hasDensity = hasDensity || image.dotsPerMeterX() != unset.dotsPerMeterX()
        || image.dotsPerMeterY() != unset.dotsPerMeterY();
    return DecodedImage{image, hasDensity};
}

Palette paletteFrom(const QImage& indexed)
{
    Palette palette;
    palette.name = "Image colours";
    std::set<QRgb> seen;
    for (const QRgb rgb : indexed.colorTable()) {
        if (qAlpha(rgb) == 0 || !seen.insert(rgb).second)
            continue;
        const Rgba8 color{static_cast<std::uint8_t>(qRed(rgb)), static_cast<std::uint8_t>(qGreen(rgb)),
                          static_cast<std::uint8_t>(qBlue(rgb)), static_cast<std::uint8_t>(qAlpha(rgb))};
        palette.entries.push_back({color, toHex(color)});
    }
    return palette;
}

/// Whether a colour means the same in both, but for rounding.
bool isAlike(const QColorSpace& source, const QColorSpace& other)
{
    const QColorTransform transform = source.transformationToColorSpace(other);
    int largest = 0;
    for (int r = 0; r <= 255; r += 51) {
        for (int g = 0; g <= 255; g += 51) {
            for (int b = 0; b <= 255; b += 51) {
                const QRgb to = transform.map(qRgb(r, g, b));
                largest = std::max({largest, std::abs(qRed(to) - r), std::abs(qGreen(to) - g), std::abs(qBlue(to) - b)});
            }
        }
    }
    return largest <= kSameColorSpace;
}

/// Turns the colours into sRGB if the file says that they mean something else, as those
/// of many scanners do. Nothing happens for sRGB itself: rounding would spoil the exact
/// colours of a design, and profiles of sRGB differ a little between programs.
void convertToSrgb(QImage& image)
{
    const QColorSpace source = image.colorSpace();
    if (!source.isValid() || source.colorModel() != QColorSpace::ColorModel::Rgb)
        return;
    // PNG files often state a gamma of 2.2, which is meant as sRGB too.
    if (isAlike(source, QColorSpace::SRgb) || isAlike(source, QColorSpace(QColorSpace::Primaries::SRgb, 2.2F)))
        return;
    const QColorTransform transform = source.transformationToColorSpace(QColorSpace::SRgb);
    if (image.colorCount() > 0) {
        QList<QRgb> table = image.colorTable();
        for (QRgb& color : table)
            color = transform.map(color);
        image.setColorTable(table);
        return;
    }
    image.convertTo(QImage::Format_RGBA8888);
    if (image.isNull())
        return;
    // Scans repeat few colours next to each other, but have many altogether: line by line.
    uchar* const bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    const int width = image.width();
    parallelFor(static_cast<std::size_t>(image.height()), [&](std::size_t y) {
        auto* row = reinterpret_cast<Rgba8*>(bits + static_cast<qsizetype>(y) * stride);
        Rgba8 from{};
        Rgba8 to{};
        bool known = false;
        for (int x = 0; x < width; ++x) {
            if (!known || !(row[x] == from)) {
                from = row[x];
                const QRgb mapped = transform.map(qRgba(from.r, from.g, from.b, from.a));
                to = {static_cast<std::uint8_t>(qRed(mapped)), static_cast<std::uint8_t>(qGreen(mapped)),
                      static_cast<std::uint8_t>(qBlue(mapped)), from.a};
                known = true;
            }
            row[x] = to;
        }
    });
}

bool isOpaque(const QImage& rgba)
{
    for (int y = 0; y < rgba.height(); ++y) {
        const auto* row = reinterpret_cast<const Rgba8*>(rgba.constScanLine(y));
        if (std::any_of(row, row + rgba.width(), [](Rgba8 c) { return c.a != 255; }))
            return false;
    }
    return true;
}

void placeOn(QImage& rgba, Rgba8 background)
{
    for (int y = 0; y < rgba.height(); ++y) {
        auto* row = reinterpret_cast<Rgba8*>(rgba.scanLine(y));
        for (int x = 0; x < rgba.width(); ++x) {
            const Rgba8 c = row[x];
            const unsigned rest = 255u - c.a;
            const auto mix = [&](unsigned above, unsigned below) {
                return static_cast<std::uint8_t>((above * c.a + below * rest + 127) / 255);
            };
            row[x] = {mix(c.r, background.r), mix(c.g, background.g), mix(c.b, background.b), 255};
        }
    }
}

} // namespace

std::optional<ImageFormat> imageFormatFromPath(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "png"_L1)
        return ImageFormat::Png;
    if (suffix == "jpg"_L1 || suffix == "jpeg"_L1)
        return ImageFormat::Jpeg;
    if (suffix == "bmp"_L1)
        return ImageFormat::Bmp;
    if (suffix == "tif"_L1 || suffix == "tiff"_L1)
        return ImageFormat::Tiff;
    return std::nullopt;
}

bool isImageFormatAvailable(ImageFormat format)
{
    if (format == ImageFormat::Tiff && tiff::isAvailable())
        return true;
    const QByteArray name = qtFormatName(format);
    return QImageReader::supportedImageFormats().contains(name) && QImageWriter::supportedImageFormats().contains(name);
}

Result<DocumentState> importImage(const QString& path)
{
    Result<DecodedImage> decoded = readImage(path);
    if (!decoded)
        return decoded.error();
    const bool hasDensity = decoded.value().hasDensity;
    QImage image = std::move(decoded.value().image);
    if (image.isNull())
        return Error{ErrorCode::CorruptData, "The image is empty."};
    if (image.width() > kMaxCanvasDimension || image.height() > kMaxCanvasDimension)
        return tooLarge();

    convertToSrgb(image);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};
    const Size size{image.width(), image.height()};
    DocumentState state;
    state.size = size;
    state.palette = Palette::defaultPalette();
    if (image.colorCount() > 0) { // also the two-colour formats
        if (Palette own = paletteFrom(image); !own.entries.empty())
            state.palette = std::move(own);
    }
    if (hasDensity && image.dotsPerMeterX() > 0 && image.dotsPerMeterY() > 0) {
        state.properties.pixelsPerInchX = image.dotsPerMeterX() / kInchesPerMeter;
        state.properties.pixelsPerInchY = image.dotsPerMeterY() / kInchesPerMeter;
    }

    image.convertTo(QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the image."};

    const QString name = QFileInfo(path).completeBaseName();
    Layer layer;
    layer.id = 1;
    layer.name = name.toStdString();
    layer.pixels = TileGrid(size);
    layer.pixels.writeRect(Rect::fromSize(size), reinterpret_cast<const Rgba8*>(image.constBits()),
                           image.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    state.layers.push_back(std::move(layer));
    state.activeLayer = 1;
    state.metadata.title = name.toStdString();
    return state;
}

Result<QImage> flattenToImage(const DocumentState& state)
{
    QImage image(state.size.width, state.size.height, QImage::Format_RGBA8888);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory to flatten the design."};
    auto* pixels = reinterpret_cast<Rgba8*>(image.bits());
    const auto stride = static_cast<std::ptrdiff_t>(image.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    const int bands = (state.size.height + kTileSize - 1) / kTileSize;
    parallelFor(static_cast<std::size_t>(bands), [&](std::size_t band) {
        const int top = static_cast<int>(band) * kTileSize;
        const int height = std::min(kTileSize, state.size.height - top);
        compositeStraight(state, {0, top, state.size.width, height}, pixels + top * stride, stride);
    });
    image.setDotsPerMeterX(static_cast<int>(std::lround(state.properties.pixelsPerInchX * kInchesPerMeter)));
    image.setDotsPerMeterY(static_cast<int>(std::lround(state.properties.pixelsPerInchY * kInchesPerMeter)));
    return image;
}

Status exportImage(const DocumentState& state, const QString& path, const ExportOptions& options)
{
    if (!isImageFormatAvailable(options.format))
        return Error{ErrorCode::UnsupportedFormat, "This build cannot write that image format."};
    Result<QImage> flattened = flattenToImage(state);
    if (!flattened)
        return flattened.error();
    QImage image = std::move(flattened).value();
    if (!isOpaque(image)) {
        if (!supportsTransparency(options.format)) {
            placeOn(image, options.background);
            image.convertTo(QImage::Format_RGB888);
        }
    } else {
        image.convertTo(QImage::Format_RGB888);
    }
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory to export the design."};

    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    if (options.format == ImageFormat::Tiff && tiff::isAvailable()) {
        if (Status written = tiff::write(image, file); !written)
            return written;
    } else {
        QImageWriter writer(&file, qtFormatName(options.format));
        if (options.format == ImageFormat::Jpeg)
            writer.setQuality(options.jpegQuality);
        if (!writer.write(image))
            return Error{ErrorCode::WriteFailed, writer.errorString().toStdString()};
    }
    if (!file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

} // namespace loom
