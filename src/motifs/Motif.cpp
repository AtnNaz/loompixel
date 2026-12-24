#include "motifs/Motif.h"

#include "motifs/MotifTransform.h"
#include "operations/Operation.h"

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QUuid>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

Error tooLarge(const std::string& advice)
{
    return {ErrorCode::LimitExceeded, "A motif can have at most " + std::to_string(kMaxMotifSide) + " x "
                + std::to_string(kMaxMotifSide) + " pixels." + advice};
}

Rect visibleBounds(const TileGrid& grid)
{
    Rect bounds;
    for (int ty = 0; ty < grid.rows(); ++ty) {
        for (int tx = 0; tx < grid.columns(); ++tx) {
            const Tile* tile = grid.tileData({tx, ty});
            if (!tile)
                continue;
            // Edge tiles hold meaningless pixels beyond the canvas.
            const Rect part = Rect{tx * kTileSize, ty * kTileSize, kTileSize, kTileSize}.intersected(grid.bounds());
            for (int y = 0; y < part.height; ++y) {
                const Rgba8* row = tile->row(y);
                const auto visible = [](Rgba8 c) { return c.a != 0; };
                const Rgba8* first = std::find_if(row, row + part.width, visible);
                if (first == row + part.width)
                    continue;
                const Rgba8* last = row + part.width - 1;
                while (!visible(*last))
                    --last;
                bounds = bounds.united(Rect::fromEdges(part.x + static_cast<int>(first - row), part.y + y,
                                                       part.x + static_cast<int>(last - row) + 1, part.y + y + 1));
            }
        }
    }
    return bounds;
}

} // namespace

Result<PixelImage> motifFromDesign(const DocumentState& state)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return Error{ErrorCode::InvalidArgument, "The design has no layer to work on."};
    const Rect box = state.selection ? selectionBounds(state) : visibleBounds(layer->pixels);
    if (box.isEmpty())
        return Error{ErrorCode::InvalidArgument, "There is nothing to make a motif from here."};
    if (box.width > kMaxMotifSide || box.height > kMaxMotifSide)
        return tooLarge(" Select a smaller part of the design.");

    PixelImage image(box.size());
    layer->pixels.readRect(box, image.pixels.data(), box.width);
    std::vector<std::uint8_t> coverage(static_cast<std::size_t>(box.width), std::uint8_t{255});
    bool anything = false;
    for (int y = 0; y < box.height; ++y) {
        if (state.selection)
            state.selection->readRect({box.x, box.y + y, box.width, 1}, coverage.data(), box.width);
        Rgba8* row = image.row(y);
        for (int x = 0; x < box.width; ++x) {
            row[x].a = mul255(row[x].a, coverage[static_cast<std::size_t>(x)]);
            if (row[x].a == 0)
                row[x] = kTransparent;
            else
                anything = true;
        }
    }
    if (!anything)
        return Error{ErrorCode::InvalidArgument, "There is nothing to make a motif from here."};
    return image;
}

Result<QByteArray> encodeMotifPng(const PixelImage& image)
{
    if (image.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The motif is empty."};
    if (image.size.width > kMaxMotifSide || image.size.height > kMaxMotifSide)
        return tooLarge({});
    const QImage view(reinterpret_cast<const uchar*>(image.pixels.data()), image.size.width, image.size.height,
                      qsizetype{image.size.width} * 4, QImage::Format_RGBA8888);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    if (!writer.write(view))
        return Error{ErrorCode::WriteFailed, writer.errorString().toStdString()};
    return png;
}

Result<PixelImage> decodeMotifPng(const QByteArray& png)
{
    QBuffer buffer;
    buffer.setData(png);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    reader.setAutoDetectImageFormat(false);
    const QSize size = reader.size();
    if (!size.isValid() || size.isEmpty())
        return Error{ErrorCode::CorruptData, "The motif's image is damaged."};
    if (size.width() > kMaxMotifSide || size.height() > kMaxMotifSide)
        return tooLarge({});
    QImageReader::setAllocationLimit(0); // the size is checked above
    QImage decoded;
    if (!reader.read(&decoded))
        return Error{ErrorCode::CorruptData, "The motif's image is damaged."};
    decoded.convertTo(QImage::Format_RGBA8888);
    if (decoded.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the motif."};
    PixelImage image(Size{decoded.width(), decoded.height()});
    for (int y = 0; y < image.size.height; ++y)
        std::copy_n(reinterpret_cast<const Rgba8*>(decoded.constScanLine(y)), image.size.width, image.row(y));
    return image;
}

bool isMotifId(const QString& text)
{
    const QUuid id = QUuid::fromString(text);
    return !id.isNull() && id.toString(QUuid::WithoutBraces) == text;
}

QString cleanMotifText(const QString& text, qsizetype length)
{
    QString line = text;
    for (QChar& c : line) {
        if (c.category() == QChar::Other_Control || c == QChar::LineSeparator || c == QChar::ParagraphSeparator)
            c = u' ';
    }
    line = line.simplified();
    if (line.size() > length) {
        // Not through the middle of a surrogate pair.
        line.truncate(line[length - 1].isHighSurrogate() ? length - 1 : length);
    }
    return line.trimmed();
}

} // namespace loom
