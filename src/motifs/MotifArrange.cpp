#include "motifs/MotifArrange.h"

#include "core/Parallel.h"
#include "motifs/Motif.h"
#include "motifs/MotifTool.h"

#include <QByteArray>
#include <QString>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace loom {
namespace {

constexpr std::string_view kPrefix = "loommotif1:";
constexpr std::size_t kMaxTextLength = std::size_t{256} * 1024 * 1024;

Error invalidMotif() { return {ErrorCode::InvalidArgument, "The motif in the parameters is not valid."}; }

enum class Arrangement { Grid, HalfDrop, Brick, Mirrored };

/// Finds the copy of the motif at a pixel. Copies lie `spacing` apart, so there
/// is never more than one.
struct Cells {
    Size motif;
    Point start; ///< corner of the first copy
    int pitchX = 1;
    int pitchY = 1;
    Arrangement arrangement = Arrangement::Grid;
    std::optional<Rect> whole; ///< copies that reach out of it are left out

    [[nodiscard]] std::optional<Point> locate(int x, int y) const
    {
        int u = x - start.x;
        int v = y - start.y;
        int column = 0;
        int row = 0;
        int dropX = 0;
        int dropY = 0;
        if (arrangement == Arrangement::Brick) {
            row = floorDiv(v, pitchY);
            dropX = row % 2 != 0 ? pitchX / 2 : 0;
            u -= dropX;
            column = floorDiv(u, pitchX);
        } else {
            column = floorDiv(u, pitchX);
            dropY = arrangement == Arrangement::HalfDrop && column % 2 != 0 ? pitchY / 2 : 0;
            v -= dropY;
            row = floorDiv(v, pitchY);
        }
        u -= column * pitchX;
        v -= row * pitchY;
        if (u >= motif.width || v >= motif.height)
            return std::nullopt;
        if (whole && !whole->contains(Rect{x - u, y - v, motif.width, motif.height}))
            return std::nullopt;
        if (arrangement == Arrangement::Mirrored) {
            if (column % 2 != 0)
                u = motif.width - 1 - u;
            if (row % 2 != 0)
                v = motif.height - 1 - v;
        }
        return Point{u, v};
    }
};

Result<DocumentState> arrange(DocumentState state, const ParamSet& parameters, const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    Result<MotifText> decoded = decodeMotifText(parameters.text("motif"));
    if (!decoded)
        return decoded.error();
    const MotifReference reference = decoded.value().reference;
    const TransformedMotif motif(std::make_shared<const PixelImage>(std::move(decoded.value().image)),
                                 motifTransformFrom(parameters));
    const MotifBlend blend = motifBlendFrom(parameters);
    const Rect area = selectionBounds(state);
    if (area.isEmpty())
        return state;

    Cells cells;
    cells.motif = motif.size();
    cells.start = {area.x + parameters.integer("offsetX"), area.y + parameters.integer("offsetY")};
    cells.pitchX = motif.size().width + parameters.integer("spacingX");
    cells.pitchY = motif.size().height + parameters.integer("spacingY");
    const std::string arrangement = parameters.text("arrangement");
    cells.arrangement = arrangement == "halfDrop" ? Arrangement::HalfDrop
        : arrangement == "brick"                  ? Arrangement::Brick
        : arrangement == "mirrored"               ? Arrangement::Mirrored
                                                  : Arrangement::Grid;
    if (parameters.boolean("whole"))
        cells.whole = area;

    TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
    const MaskGrid* selection = state.selection.get();
    std::vector<TileCoord> tiles;
    for (int ty = area.top() / kTileSize; ty <= (area.bottom() - 1) / kTileSize; ++ty) {
        for (int tx = area.left() / kTileSize; tx <= (area.right() - 1) / kTileSize; ++tx) {
            if (!selection || selection->tileData({tx, ty}))
                tiles.push_back({tx, ty});
        }
    }

    // Computed side by side and put into the grid afterwards. An entry stays
    // null when nothing changes, so that the old tile remains shared.
    std::vector<std::shared_ptr<Tile>> results(tiles.size());
    std::atomic<std::size_t> finished = 0;
    parallelFor(tiles.size(), [&](std::size_t index) {
        if (context.isCancelled())
            return;
        const TileCoord coord = tiles[index];
        const Tile* before = grid.tileData(coord);
        const MaskGrid::Tile* mask = selection ? selection->tileData(coord) : nullptr;
        const Point corner{coord.x * kTileSize, coord.y * kTileSize};
        const Rect part = Rect{corner.x, corner.y, kTileSize, kTileSize}.intersected(area);
        std::shared_ptr<Tile> after;
        for (int y = part.top(); y < part.bottom(); ++y) {
            for (int x = part.left(); x < part.right(); ++x) {
                const std::uint8_t coverage = mask ? mask->row(y - corner.y)[x - corner.x] : std::uint8_t{255};
                if (coverage == 0)
                    continue;
                const std::optional<Point> inside = cells.locate(x, y);
                if (!inside)
                    continue;
                const std::optional<Rgba8> color = motif.sample(inside->x, inside->y);
                if (!color || (blend == MotifBlend::Over && color->a == 0))
                    continue;
                const Rgba8 old = before ? before->row(y - corner.y)[x - corner.x] : kTransparent;
                const Rgba8 placed = blend == MotifBlend::Replace
                    ? *color
                    : mixColors(old, {color->r, color->g, color->b, 255}, color->a);
                const Rgba8 mixed = mixColors(old, placed, coverage);
                if (mixed == old)
                    continue;
                if (!after)
                    after = before ? std::make_shared<Tile>(*before) : std::make_shared<Tile>();
                after->row(y - corner.y)[x - corner.x] = mixed;
            }
        }
        results[index] = std::move(after);
        context.report(static_cast<double>(++finished) / static_cast<double>(tiles.size()));
    });
    if (context.isCancelled())
        return cancelledError();

    bool changed = false;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        if (!results[i])
            continue;
        grid.setTile(tiles[i], std::move(results[i]));
        changed = true;
    }
    const bool known = std::any_of(state.motifs.begin(), state.motifs.end(),
                                   [&](const MotifReference& m) { return m.id == reference.id; });
    if (changed && !reference.id.empty() && !known)
        state.motifs.push_back(reference);
    return state;
}

} // namespace

Result<std::string> encodeMotifText(const MotifReference& reference, const PixelImage& image)
{
    const QString id = QString::fromStdString(reference.id);
    if (!id.isEmpty() && !isMotifId(id))
        return invalidMotif();
    const Result<QByteArray> png = encodeMotifPng(image);
    if (!png)
        return png.error();
    const QString name = cleanMotifText(QString::fromStdString(reference.name), kMaxMotifNameLength);
    std::string text{kPrefix};
    text += reference.id;
    text += ':';
    text += name.toUtf8().toPercentEncoding().toStdString();
    text += ':';
    text += png.value().toBase64().toStdString();
    if (text.size() > kMaxTextLength)
        return Error{ErrorCode::LimitExceeded, "The motif has too many details to be used as a parameter."};
    return text;
}

Result<MotifText> decodeMotifText(std::string_view text)
{
    if (text.empty())
        return Error{ErrorCode::InvalidArgument, "Choose a motif in the Motifs panel first."};
    if (text.size() > kMaxTextLength || !text.starts_with(kPrefix))
        return invalidMotif();
    text.remove_prefix(kPrefix.size());
    const std::size_t idEnd = text.find(':');
    const std::size_t nameEnd = idEnd == std::string_view::npos ? idEnd : text.find(':', idEnd + 1);
    if (nameEnd == std::string_view::npos)
        return invalidMotif();
    const auto bytes = [](std::string_view part) {
        return QByteArray(part.data(), static_cast<qsizetype>(part.size()));
    };

    MotifText result;
    result.reference.id = text.substr(0, idEnd);
    if (!result.reference.id.empty() && !isMotifId(QString::fromStdString(result.reference.id)))
        return invalidMotif();
    const QByteArray encodedName = bytes(text.substr(idEnd + 1, nameEnd - idEnd - 1));
    const QString name = QString::fromUtf8(QByteArray::fromPercentEncoding(encodedName));
    if (cleanMotifText(name, kMaxMotifNameLength) != name || name.toUtf8().toPercentEncoding() != encodedName)
        return invalidMotif();
    result.reference.name = name.toStdString();
    const QByteArray::FromBase64Result png
        = QByteArray::fromBase64Encoding(bytes(text.substr(nameEnd + 1)), QByteArray::AbortOnBase64DecodingErrors);
    if (!png)
        return invalidMotif();
    Result<PixelImage> image = decodeMotifPng(*png);
    if (!image)
        return image.error();
    result.image = std::move(image).value();
    return result;
}

void registerMotifOperations(OperationRegistry& registry)
{
    Operation operation;
    operation.id = "motif.arrange";
    operation.label = "Arrange Motif";
    operation.parameters = {
        ParamSpec::text("motif", "Motif", {}).withHelp("The motif itself, encoded as text."),
        ParamSpec::choice("arrangement", "Arrangement", "grid",
                          {{"grid", "Grid"}, {"halfDrop", "Half-drop"}, {"brick", "Brick"}, {"mirrored", "Mirrored"}})
            .withHelp("Half-drop moves every other column down by half, brick every other row to the right. "
                      "Mirrored turns over every other column and row."),
        ParamSpec::integer("spacingX", "Horizontal spacing", 0, 0, 10000, " px"),
        ParamSpec::integer("spacingY", "Vertical spacing", 0, 0, 10000, " px"),
        ParamSpec::integer("offsetX", "Horizontal offset", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px")
            .withHelp("Counted from the top left corner of the selection."),
        ParamSpec::integer("offsetY", "Vertical offset", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px")
            .withHelp("Counted from the top left corner of the selection."),
        ParamSpec::boolean("whole", "Whole motifs only", false)
            .withHelp("Leaves out motifs that would be cut off at the edge of the selection's box."),
    };
    for (ParamSpec& spec : motifTransformParameters())
        operation.parameters.push_back(std::move(spec));
    operation.parameters.push_back(motifBlendParameter());
    operation.unavailable = activeLayerProblem;
    operation.run = arrange;
    registry.add(std::move(operation));
}

} // namespace loom
