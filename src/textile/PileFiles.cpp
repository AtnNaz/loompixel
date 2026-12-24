#include "textile/PileFiles.h"

#include "core/Parallel.h"
#include "files/SaveFile.h"
#include "rendering/Compositor.h"

#include <QImage>
#include <QImageWriter>
#include <QList>

#include <algorithm>
#include <vector>

namespace loom {
namespace {

Error writeError() { return Error{ErrorCode::WriteFailed, "The file could not be written."}; }

} // namespace

Status writeFrameMap(const DocumentState& state, const PileCarpet& carpet, const QString& path, const OperationContext& context)
{
    const Result<PilePlan> plan = PilePlan::build(state, carpet, context);
    if (!plan)
        return plan.error();
    const Size size = plan.value().tufts();
    QImage image(size.width, size.height, QImage::Format_Indexed8);
    if (image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
    QList<QRgb> colors(256, qRgb(255, 0, 255));
    colors[0] = qRgb(128, 128, 128);
    for (int frame = 1; frame <= static_cast<int>(PileCarpet::kMaxFrames); ++frame) {
        const Rgba8 color = frameColor(frame);
        colors[frame] = qRgb(color.r, color.g, color.b);
    }
    image.setColorTable(colors);
    uchar* bits = image.bits();
    const qsizetype stride = image.bytesPerLine();
    parallelFor(static_cast<std::size_t>(state.size.height), [&](std::size_t line) {
        if (context.isCancelled())
            return;
        thread_local std::vector<Rgba8> pixels;
        pixels.resize(static_cast<std::size_t>(state.size.width));
        compositeStraight(state, Rect{0, static_cast<int>(line), state.size.width, 1}, pixels.data(), state.size.width);
        uchar* first = bits + static_cast<qsizetype>(line) * carpet.tuftsPerPixelY * stride;
        for (int column = 0; column < size.width; ++column)
            first[column] = plan.value().frameAt(pixels[static_cast<std::size_t>(column / carpet.tuftsPerPixelX)], column);
        for (int row = 1; row < carpet.tuftsPerPixelY; ++row)
            std::copy_n(first, size.width, first + row * stride);
    });
    if (context.isCancelled())
        return cancelledError();
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return writeError();
    QImageWriter writer(&file, "png");
    if (!writer.write(image) || !file.commit())
        return writeError();
    return okStatus();
}

Status writeCreelList(const DocumentState& state, const PileCarpet& carpet, const QString& path, const OperationContext& context)
{
    const Result<PilePlan> plan = PilePlan::build(state, carpet, context);
    if (!plan)
        return plan.error();
    const std::string text = creelCsv(carpet, plan.value());
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size())
        || !file.commit())
        return writeError();
    return okStatus();
}

} // namespace loom
