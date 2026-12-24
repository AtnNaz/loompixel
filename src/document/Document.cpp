#include "document/Document.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace loom {
namespace {

struct TileDelta {
    TileCoord coord;
    TilePtr before;
    TilePtr after;
};

class TileEditCommand final : public Command {
public:
    TileEditCommand(std::string name, LayerId layer, std::vector<TileDelta> deltas, Rect region)
        : Command(std::move(name)), m_layer(layer), m_deltas(std::move(deltas)), m_region(region)
    {
    }

    DocumentChange undo(DocumentState& state) override { return apply(state, &TileDelta::before); }
    DocumentChange redo(DocumentState& state) override { return apply(state, &TileDelta::after); }
    [[nodiscard]] std::size_t memoryCost() const override
    {
        std::size_t bytes = 0;
        for (const TileDelta& delta : m_deltas)
            bytes += sizeof(TileDelta) + (delta.before ? kTileBytes : 0) + (delta.after ? kTileBytes : 0);
        return bytes;
    }

private:
    DocumentChange apply(DocumentState& state, TilePtr TileDelta::*version)
    {
        DocumentChange change;
        if (Layer* layer = state.findLayer(m_layer)) {
            for (const TileDelta& delta : m_deltas)
                layer->pixels.setTile(delta.coord, delta.*version);
            change.pixels = m_region;
        }
        return change;
    }

    LayerId m_layer;
    std::vector<TileDelta> m_deltas;
    Rect m_region;
};

template <typename T>
class FieldCommand final : public Command {
public:
    FieldCommand(std::string name, T DocumentState::*field, bool DocumentChange::*flag, T before, T after)
        : Command(std::move(name)), m_field(field), m_flag(flag), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    DocumentChange undo(DocumentState& state) override { return apply(state, m_before); }
    DocumentChange redo(DocumentState& state) override { return apply(state, m_after); }
    [[nodiscard]] std::size_t memoryCost() const override { return 2 * sizeof(T) + 1024; }

private:
    DocumentChange apply(DocumentState& state, const T& value)
    {
        state.*m_field = value;
        DocumentChange change;
        change.*m_flag = true;
        return change;
    }

    T DocumentState::*m_field;
    bool DocumentChange::*m_flag;
    T m_before;
    T m_after;
};

/// Keeps the pixels of every layer from before and after. Only tiles cut by the
/// new border are really duplicated; see TileGrid::resized().
class ResizeCanvasCommand final : public Command {
public:
    struct Version {
        Size size;
        std::vector<std::pair<LayerId, TileGrid>> grids;
    };

    ResizeCanvasCommand(Version before, Version after)
        : Command("Canvas Size"), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    DocumentChange undo(DocumentState& state) override { return apply(state, m_before); }
    DocumentChange redo(DocumentState& state) override { return apply(state, m_after); }
    /// Counts only tiles that one of the two versions has alone. The others are
    /// shared with the document or belong to the edits around this command, and
    /// charging them would push those edits out of the history for no gain.
    [[nodiscard]] std::size_t memoryCost() const override
    {
        const std::unordered_set<const Tile*> before = tilesOf(m_before);
        const std::unordered_set<const Tile*> after = tilesOf(m_after);
        const auto missingFrom = [](const auto& other) {
            return [&other](const Tile* tile) { return !other.contains(tile); };
        };
        const auto own = std::count_if(before.begin(), before.end(), missingFrom(after))
            + std::count_if(after.begin(), after.end(), missingFrom(before));
        return pointerBytes(m_before) + pointerBytes(m_after) + static_cast<std::size_t>(own) * kTileBytes;
    }

    static DocumentChange apply(DocumentState& state, const Version& version)
    {
        state.size = version.size;
        for (const auto& [id, grid] : version.grids) {
            if (Layer* layer = state.findLayer(id))
                layer->pixels = grid;
        }
        DocumentChange change;
        change.canvasSize = true;
        change.pixels = Rect::fromSize(version.size);
        return change;
    }

private:
    static std::unordered_set<const Tile*> tilesOf(const Version& version)
    {
        std::unordered_set<const Tile*> tiles;
        for (const auto& [id, grid] : version.grids) {
            for (int y = 0; y < grid.rows(); ++y) {
                for (int x = 0; x < grid.columns(); ++x) {
                    if (const Tile* tile = grid.tileData({x, y}))
                        tiles.insert(tile);
                }
            }
        }
        return tiles;
    }
    static std::size_t pointerBytes(const Version& version)
    {
        std::size_t bytes = 0;
        for (const auto& [id, grid] : version.grids)
            bytes += static_cast<std::size_t>(grid.columns()) * static_cast<std::size_t>(grid.rows()) * sizeof(TilePtr);
        return bytes;
    }

    Version m_before;
    Version m_after;
};

bool isValidDensity(double value) { return std::isfinite(value) && value > 0.0; }

} // namespace

// ---------------------------------------------------------------- PixelEdit

PixelEdit::PixelEdit(Document& document, Layer& layer, std::string name)
    : m_document(&document)
    , m_grid(&layer.pixels)
    , m_layer(layer.id)
    , m_name(std::move(name))
    , m_captured(static_cast<std::size_t>(layer.pixels.columns()) * static_cast<std::size_t>(layer.pixels.rows()))
{
    document.m_edit = this;
}

PixelEdit::~PixelEdit() { cancel(); }

void PixelEdit::fillSpan(int y, int x0, int x1, Rgba8 color)
{
    if (!m_document)
        return;
    const Rect span = Rect::fromEdges(x0, y, x1, y + 1).intersected(m_grid->bounds());
    if (span.isEmpty())
        return;
    const int ty = y / kTileSize;
    for (int tx = span.left() / kTileSize; tx <= (span.right() - 1) / kTileSize; ++tx) {
        const std::size_t index = m_grid->tileIndex({tx, ty});
        if (!m_captured[index]) {
            m_captured[index] = true;
            // Holding this reference makes the grid's next write copy the tile.
            m_saved.push_back({{tx, ty}, m_grid->tile({tx, ty})});
        }
    }
    m_grid->fillSpan(y, span.left(), span.right(), color);
    m_touched = m_touched.united(span);
    m_unflushed = m_unflushed.united(span);
}

void PixelEdit::flush()
{
    if (!m_document || m_unflushed.isEmpty())
        return;
    DocumentChange change;
    change.pixels = m_unflushed;
    m_unflushed = {};
    m_document->notify(change);
}

bool PixelEdit::commit()
{
    if (!m_document)
        return false;
    std::vector<TileDelta> deltas;
    for (SavedTile& saved : m_saved) {
        TilePtr after = m_grid->tile(saved.coord);
        if (after != saved.before)
            deltas.push_back({saved.coord, std::move(saved.before), std::move(after)});
    }

    Document& document = *m_document;
    DocumentChange change;
    change.pixels = m_unflushed;
    m_document = nullptr;
    document.m_edit = nullptr;
    if (deltas.empty())
        return false;
    document.push(std::make_unique<TileEditCommand>(std::move(m_name), m_layer, std::move(deltas), m_touched), change);
    return true;
}

void PixelEdit::cancel()
{
    if (!m_document)
        return;
    for (SavedTile& saved : m_saved)
        m_grid->setTile(saved.coord, std::move(saved.before));
    Document& document = *m_document;
    m_document = nullptr;
    document.m_edit = nullptr;
    if (!m_touched.isEmpty()) {
        DocumentChange change;
        change.pixels = m_touched;
        document.notify(change);
    }
}

// ----------------------------------------------------------------- Document

Document::Document(DocumentState initial, std::size_t undoMemoryLimit)
    : m_state(std::move(initial)), m_history(undoMemoryLimit)
{
}

Document::~Document() = default;

std::unique_ptr<PixelEdit> Document::beginPixelEdit(LayerId id, std::string name)
{
    Layer* layer = m_state.findLayer(id);
    if (isEditing() || !layer || !layer->visible || layer->locked)
        return nullptr;
    return std::unique_ptr<PixelEdit>(new PixelEdit(*this, *layer, std::move(name)));
}

template <typename T>
bool Document::setField(T DocumentState::*field, bool DocumentChange::*flag, T value, std::string undoName)
{
    if (isEditing() || m_state.*field == value)
        return false;
    auto command = std::make_unique<FieldCommand<T>>(std::move(undoName), field, flag, m_state.*field, std::move(value));
    const DocumentChange change = command->redo(m_state);
    push(std::move(command), change);
    return true;
}

bool Document::setPalette(Palette palette, std::string undoName)
{
    return setField(&DocumentState::palette, &DocumentChange::palette, std::move(palette), std::move(undoName));
}

bool Document::setProperties(DesignProperties properties, std::string undoName)
{
    if (!isValidDensity(properties.pixelsPerInchX) || !isValidDensity(properties.pixelsPerInchY))
        return false;
    return setField(&DocumentState::properties, &DocumentChange::properties, properties, std::move(undoName));
}

bool Document::setMetadata(DocumentMetadata metadata, std::string undoName)
{
    return setField(&DocumentState::metadata, &DocumentChange::metadata, std::move(metadata), std::move(undoName));
}

bool Document::resizeCanvas(Size size, Point offset)
{
    if (isEditing() || size.isEmpty() || size.width > kMaxCanvasDimension || size.height > kMaxCanvasDimension)
        return false;
    if (size == m_state.size && offset == Point{})
        return false;
    // The same limit as for loading: whatever can be saved can be opened again.
    if (!fitsTileBudget(size, m_state.layers.size()))
        return false;

    ResizeCanvasCommand::Version before{m_state.size, {}};
    ResizeCanvasCommand::Version after{size, {}};
    for (const Layer& layer : m_state.layers) {
        before.grids.emplace_back(layer.id, layer.pixels);
        after.grids.emplace_back(layer.id, layer.pixels.resized(size, offset));
    }
    auto command = std::make_unique<ResizeCanvasCommand>(std::move(before), std::move(after));
    const DocumentChange change = command->redo(m_state);
    push(std::move(command), change);
    return true;
}

bool Document::undo()
{
    if (!canUndo())
        return false;
    DocumentChange change = m_history.undo(m_state);
    change.history = true;
    notify(change);
    return true;
}

bool Document::redo()
{
    if (!canRedo())
        return false;
    DocumentChange change = m_history.redo(m_state);
    change.history = true;
    notify(change);
    return true;
}

void Document::markSaved(UndoStack::StateId state)
{
    m_savedState = state;
    DocumentChange change;
    change.history = true;
    notify(change);
}

void Document::addObserver(DocumentObserver* observer) { m_observers.push_back(observer); }

void Document::removeObserver(DocumentObserver* observer) { std::erase(m_observers, observer); }

void Document::push(std::unique_ptr<Command> command, DocumentChange change)
{
    m_history.push(std::move(command));
    change.history = true;
    notify(change);
}

void Document::notify(const DocumentChange& change)
{
    // Copied, so an observer may unregister itself from inside the callback.
    const std::vector<DocumentObserver*> observers = m_observers;
    for (DocumentObserver* observer : observers)
        observer->documentChanged(change);
}

} // namespace loom
