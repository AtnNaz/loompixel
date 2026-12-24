#include "colorways/ColorwayExport.h"

#include "colorways/ColorIndexMap.h"
#include "fileio/ImageFile.h"
#include "files/SaveFile.h"

#include <QDir>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

struct Picture {
    QString name;
    ColorMap map;
};

std::vector<Picture> picturesOf(const ColorwayExport& request)
{
    std::vector<Picture> pictures;
    if (request.includeOriginal)
        pictures.push_back({request.originalName, {}});
    for (const std::uint64_t id : request.colorways) {
        if (const Colorway* colorway = findColorway(request.state, id))
            pictures.push_back({QString::fromStdString(colorway->name), ColorMap(colorway->mappings)});
    }
    return pictures;
}

QString safeFileName(const QString& text)
{
    QString name;
    for (const QChar c : text.simplified()) {
        const bool allowed = c.category() != QChar::Other_Control && !u"<>:\"/\\|?*"_s.contains(c);
        name += allowed ? c : QChar(u'_');
    }
    name = name.left(80);
    if (!name.isEmpty() && name.back().isHighSurrogate())
        name.chop(1);
    while (name.endsWith(u'.') || name.endsWith(u' '))
        name.chop(1);
    return name;
}

} // namespace

QStringList colorwayFiles(const ColorwayExport& request)
{
    QStringList names;
    if (request.images) {
        for (const Picture& picture : picturesOf(request))
            names << picture.name;
    }
    if (request.contactSheet)
        names << request.contactSheetName;

    const QDir directory(request.directory);
    QString base = safeFileName(request.baseName);
    if (base.isEmpty())
        base = u"design"_s;
    QSet<QString> taken; // Windows and macOS do not distinguish case
    QStringList paths;
    for (const QString& name : std::as_const(names)) {
        const QString safe = safeFileName(name);
        const QString stem = safe.isEmpty() ? base : base + u" - "_s + safe;
        QString file = stem;
        for (int number = 2; taken.contains(file.toCaseFolded()); ++number)
            file = u"%1 (%2)"_s.arg(stem).arg(number);
        taken.insert(file.toCaseFolded());
        paths << directory.filePath(file + u".png"_s);
    }
    return paths;
}

Result<QImage> colorwayContactSheet(const ColorwayExport& request)
{
    const std::vector<Picture> pictures = picturesOf(request);
    if (pictures.empty())
        return Error{ErrorCode::InvalidArgument, "There is no colourway to show."};
    if (request.thumbnailSize < 64 || request.thumbnailSize > 2000)
        return Error{ErrorCode::InvalidArgument, "The size of the thumbnails must be between 64 and 2000 pixels."};

    const Size design = request.state.size;
    double scale = static_cast<double>(request.thumbnailSize) / std::max(design.width, design.height);
    if (scale > 1.0)
        scale = std::floor(scale); // whole multiples keep every design pixel the same size
    const int width = std::max(1, static_cast<int>(std::lround(design.width * scale)));
    const int height = std::max(1, static_cast<int>(std::lround(design.height * scale)));
    const int perPixel = scale >= 1.0 ? 1 : std::min(4, static_cast<int>(std::ceil(1.0 / scale)));

    QFont font;
    font.setPixelSize(std::clamp(request.thumbnailSize / 20, 11, 40));
    const QFontMetrics metrics(font);
    const int gap = std::max(12, request.thumbnailSize / 20);
    const int cellWidth = std::max(width, 64) + gap;
    const int cellHeight = height + metrics.height() + metrics.descent() + gap;
    const int count = static_cast<int>(pictures.size());
    const int columns = std::clamp(
        static_cast<int>(std::ceil(std::sqrt(static_cast<double>(count) * cellHeight / cellWidth))), 1, count);
    const int rows = (count + columns - 1) / columns;
    if (static_cast<qint64>(columns) * cellWidth + gap > kMaxCanvasDimension
        || static_cast<qint64>(rows) * cellHeight + gap > kMaxCanvasDimension)
        return Error{ErrorCode::LimitExceeded, "The contact sheet would be too large. Choose smaller thumbnails."};
    QImage sheet(columns * cellWidth + gap, rows * cellHeight + gap, QImage::Format_RGB32);
    QImage thumbnail(width, height, QImage::Format_RGBA8888_Premultiplied);
    if (sheet.isNull() || thumbnail.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the contact sheet."};
    sheet.fill(Qt::white);

    const ColorIndexMap map(request.state, evenSamples(design.width, width, perPixel),
                            evenSamples(design.height, height, perPixel));
    QPainter painter(&sheet);
    painter.setFont(font);
    for (int i = 0; i < count; ++i) {
        const Picture& picture = pictures[static_cast<std::size_t>(i)];
        paintIndexMap(map, map.colors(picture.map), perPixel, reinterpret_cast<Rgba8*>(thumbnail.bits()),
                      static_cast<std::ptrdiff_t>(thumbnail.bytesPerLine() / 4));
        const QPoint corner(gap + i % columns * cellWidth, gap + i / columns * cellHeight);
        painter.drawImage(corner, thumbnail);
        painter.setPen(QColor(0xA0, 0xA0, 0xA0));
        painter.drawRect(QRect(corner, thumbnail.size()).adjusted(-1, -1, 0, 0));
        painter.setPen(Qt::black);
        const int textWidth = cellWidth - gap;
        painter.drawText(QRect(corner.x(), corner.y() + height + metrics.descent(), textWidth, metrics.height()),
                         Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         metrics.elidedText(picture.name.simplified(), Qt::ElideRight, textWidth));
    }
    return sheet;
}

Status exportColorways(const ColorwayExport& request, const OperationContext& context)
{
    const std::vector<Picture> pictures = picturesOf(request);
    if (pictures.empty() || (!request.images && !request.contactSheet))
        return Error{ErrorCode::InvalidArgument, "There is nothing to export."};
    const QStringList files = colorwayFiles(request);
    qsizetype done = 0;
    const auto next = [&] { context.report(static_cast<double>(done) / static_cast<double>(files.size())); };
    if (request.images) {
        for (const Picture& picture : pictures) {
            if (context.isCancelled())
                return cancelledError();
            OperationContext recoloring;
            recoloring.cancelled = context.cancelled;
            const Result<DocumentState> state = recolored(request.state, picture.map, {}, recoloring);
            if (!state)
                return state.error();
            if (Status written = exportImage(state.value(), files[done], {}); !written)
                return written;
            ++done;
            next();
        }
    }
    if (request.contactSheet) {
        if (context.isCancelled())
            return cancelledError();
        const Result<QImage> sheet = colorwayContactSheet(request);
        if (!sheet)
            return sheet.error();
        SaveFile file(files.last());
        if (!file.open(QIODevice::WriteOnly) || !sheet.value().save(&file, "PNG") || !file.commit())
            return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
        ++done;
        next();
    }
    return okStatus();
}

} // namespace loom
