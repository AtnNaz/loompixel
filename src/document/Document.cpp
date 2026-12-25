#include "document/Document.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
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

class StateCommand final : public Command {
public:
    StateCommand(std::string name, DocumentState before, DocumentState after)
        : Command(std::move(name)), m_before(std::move(before)), m_after(std::move(after))
    {
    }
    DocumentChange undo(DocumentState& state) override { return replace(state, m_before); }
    DocumentChange redo(DocumentState& state) override { return replace(state, m_after); }
    /// Counts only what one of the two states has alone. The rest is shared with
    /// the document or belongs to neighbouring edits, and charging it would push
    /// those out of the history for no gain.
    [[nodiscard]] std::size_t memoryCost() const override { return memoryDifference(m_before, m_after) + 4096; }

private:
    static DocumentChange replace(DocumentState& state, const DocumentState& next)
    {
        // Neither the active layer nor the way the rapport is shown is history.
        const LayerId active = state.activeLayer;
        DocumentState replacement = next;
        if (replacement.findLayer(active))
            replacement.activeLayer = active;
        replacement.rapport = next.rapport.withViewOf(state.rapport);
        const DocumentChange change = compareStates(state, replacement);
        state = std::move(replacement);
        return change;
    }

    DocumentState m_before;
    DocumentState m_after;
};

bool isValidDensity(double value) { return std::isfinite(value) && value > 0.0; }

} // namespace

// ---------------------------------------------------------------- PixelEdit

PixelEdit::PixelEdit(Document& document, Layer& layer, std::string name)
    : m_document(&document)
    , m_grid(&layer.pixels)
    , m_layer(layer.id)
    , m_name(std::move(name))
    , m_selection(document.m_state.selection)
    , m_protected(document.m_protected)
    , m_layout(document.m_state.rapport, document.m_state.size)
    , m_wraps(document.m_state.rapport.drawAcross)
    , m_captured(static_cast<std::size_t>(layer.pixels.columns()) * static_cast<std::size_t>(layer.pixels.rows()))
{
    document.m_edit = this;
}

PixelEdit::~PixelEdit() { cancel(); }

void PixelEdit::capture(int y, int x0, int x1)
{
    const int ty = y / kTileSize;
    for (int tx = x0 / kTileSize; tx <= (x1 - 1) / kTileSize; ++tx) {
        std::int32_t& slot = m_captured[m_grid->tileIndex({tx, ty})];
        if (slot == 0) {
            // Holding this reference makes the grid's next write copy the tile.
            m_saved.push_back({{tx, ty}, m_grid->tile({tx, ty})});
            slot = static_cast<std::int32_t>(m_saved.size());
        }
    }
    const Rect span = Rect::fromEdges(x0, y, x1, y + 1);
    m_touched = m_touched.united(span);
    m_unflushed = m_unflushed.united(span);
}

/// Writes a span that lies inside the canvas. `source(x)` gives the new pixel.
template <typename Source>
void PixelEdit::writeLocal(int y, int x0, int x1, const Source& source)
{
    if (!m_selection && m_protected.empty()) {
        capture(y, x0, x1);
        for (int x = x0; x < x1;) {
            int end = x + 1;
            const Rgba8 color = source(x);
            while (end < x1 && source(end) == color)
                ++end;
            m_grid->fillSpan(y, x, end, color);
            x = end;
        }
        return;
    }
    const auto coverageAt = [&](int x) -> std::uint8_t {
        // Asked of the original, so that a stroke can cross its own colour.
        if (!m_protected.empty() && std::find(m_protected.begin(), m_protected.end(), original(x, y)) != m_protected.end())
            return 0;
        return m_selection ? m_selection->pixel(x, y) : std::uint8_t{255};
    };
    for (int x = x0; x < x1;) {
        const std::uint8_t coverage = coverageAt(x);
        if (coverage == 0) {
            ++x;
            continue;
        }
        // Against the original, so passing twice does not strengthen the edge.
        const auto mixed = [&](int at, std::uint8_t c) {
            return c == 255 ? source(at) : mixColors(original(at, y), source(at), c);
        };
        const Rgba8 color = mixed(x, coverage);
        int end = x + 1;
        for (; end < x1; ++end) {
            const std::uint8_t next = coverageAt(end);
            if (next == 0 || mixed(end, next) != color)
                break;
        }
        capture(y, x, end);
        m_grid->fillSpan(y, x, end, color);
        x = end;
    }
}

/// Splits a span of world pixels into spans inside the canvas.
template <typename Source>
void PixelEdit::mapSpan(int y, int x0, int x1, const Source& source)
{
    if (!m_document || x0 >= x1)
        return;
    const Size size = m_grid->size();
    if (!m_wraps) {
        const int left = std::max(x0, 0);
        const int right = std::min(x1, size.width);
        if (y >= 0 && y < size.height && left < right)
            writeLocal(y, left, right, source);
        return;
    }
    for (int x = x0; x < x1;) {
        const RapportLayout::Hit hit = m_layout.locate({x, y});
        const int end = std::min(x1, hit.instance.origin.x + size.width);
        const int count = end - x;
        if (hit.instance.mirrorX) {
            const int last = hit.pixel.x; // the design runs backwards here
            writeLocal(hit.pixel.y, last - count + 1, last + 1, [&](int at) { return source(x + (last - at)); });
        } else {
            const int first = hit.pixel.x;
            writeLocal(hit.pixel.y, first, first + count, [&](int at) { return source(x + (at - first)); });
        }
        x = end;
    }
}

void PixelEdit::fillSpan(int y, int x0, int x1, Rgba8 color)
{
    mapSpan(y, x0, x1, [color](int) { return color; });
}

void PixelEdit::writeSpan(int y, int x0, const Rgba8* pixels, int count)
{
    mapSpan(y, x0, x0 + count, [pixels, x0](int x) { return pixels[x - x0]; });
}

Rgba8 PixelEdit::original(int x, int y) const
{
    if (!m_document)
        return kTransparent;
    if (m_wraps) {
        const Point pixel = m_layout.locate({x, y}).pixel;
        x = pixel.x;
        y = pixel.y;
    } else if (!m_grid->bounds().contains(Point{x, y})) {
        return kTransparent;
    }
    const TileCoord coord{x / kTileSize, y / kTileSize};
    const std::int32_t slot = m_captured[m_grid->tileIndex(coord)];
    const Tile* tile = slot == 0 ? m_grid->tileData(coord) : m_saved[static_cast<std::size_t>(slot - 1)].before.get();
    return tile ? tile->row(y % kTileSize)[x % kTileSize] : kTransparent;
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
    if (!canChange() || !layer || !m_state.isVisible(*layer) || m_state.isLocked(*layer))
        return nullptr;
    clearPreview();
    return std::unique_ptr<PixelEdit>(new PixelEdit(*this, *layer, std::move(name)));
}

template <typename T>
bool Document::setField(T DocumentState::*field, bool DocumentChange::*flag, T value, std::string undoName)
{
    if (!canChange() || m_state.*field == value)
        return false;
    clearPreview();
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
    if (size == m_state.size && offset == Point{})
        return false;
    if (size.isEmpty() || size.width > kMaxCanvasDimension || size.height > kMaxCanvasDimension
        || !fitsTileBudget(size, m_state.layers.size()))
        return false;
    DocumentState next = m_state;
    next.size = size;
    for (Layer& layer : next.layers)
        layer.pixels = layer.pixels.resized(size, offset);
    if (next.selection)
        next.selection = std::make_shared<const MaskGrid>(next.selection->resized(size, offset));
    return apply(std::move(next), "Canvas Size");
}

bool selectsAnything(const MaskGrid& mask)
{
    for (int ty = 0; ty < mask.rows(); ++ty) {
        for (int tx = 0; tx < mask.columns(); ++tx) {
            const MaskGrid::Tile* tile = mask.tileData({tx, ty});
            if (!tile)
                continue;
            // Only what lies on the canvas; the rest of an edge tile has no meaning.
            const int width = std::min(kTileSize, mask.size().width - tx * kTileSize);
            const int height = std::min(kTileSize, mask.size().height - ty * kTileSize);
            for (int y = 0; y < height; ++y) {
                const std::uint8_t* row = tile->row(y);
                if (std::any_of(row, row + width, [](std::uint8_t c) { return c != 0; }))
                    return true;
            }
        }
    }
    return false;
}

bool isValidState(const DocumentState& state)
{
    if (state.size.isEmpty() || state.size.width > kMaxCanvasDimension || state.size.height > kMaxCanvasDimension
        || state.layers.empty() || !fitsTileBudget(state.size, state.layers.size())
        || !isValidDensity(state.properties.pixelsPerInchX) || !isValidDensity(state.properties.pixelsPerInchY)
        || !state.findLayer(state.activeLayer) || (state.selection && state.selection->size() != state.size))
        return false;
    std::unordered_set<GroupId> groups;
    for (const LayerGroup& group : state.groups) {
        if (group.id == 0 || !groups.insert(group.id).second)
            return false;
    }
    std::unordered_set<LayerId> ids;
    std::unordered_set<GroupId> finished;
    GroupId current = 0;
    for (const Layer& layer : state.layers) {
        if (layer.id == 0 || !ids.insert(layer.id).second || layer.pixels.size() != state.size)
            return false;
        if (layer.group != current) {
            finished.insert(current);
            current = layer.group;
            if (current != 0 && (!groups.contains(current) || finished.contains(current)))
                return false; // unknown group, or its members are not adjacent
        }
    }
    return true;
}

bool Document::apply(DocumentState next, std::string undoName)
{
    if (!canChange() || !isValidState(next))
        return false;
    if (next.selection && next.selection != m_state.selection && !selectsAnything(*next.selection))
        next.selection = nullptr;
    DocumentChange change = compareStates(m_state, next);
    if (change.isEmpty())
        return false;
    clearPreview();
    auto command = std::make_unique<StateCommand>(std::move(undoName), m_state, next);
    m_state = std::move(next);
    push(std::move(command), change);
    return true;
}

void Document::setPreview(DocumentState state, bool isPartial)
{
    if (isEditing() || !isValidState(state))
        return;
    auto next = std::make_unique<DocumentState>(std::move(state));
    DocumentChange change = compareStates(displayState(), *next);
    change.display = true;
    // `next` keeps the previous preview alive until every observer has let go.
    std::swap(m_preview, next);
    m_isPreviewPartial = isPartial;
    notify(change);
}

void Document::clearPreview()
{
    if (!m_preview)
        return;
    const std::unique_ptr<DocumentState> ended = std::move(m_preview);
    DocumentChange change = compareStates(*ended, m_state);
    change.display = true;
    notify(change);
}

bool Document::setActiveLayer(LayerId layer)
{
    if (!canChange() || layer == m_state.activeLayer || !m_state.findLayer(layer))
        return false;
    clearPreview();
    m_state.activeLayer = layer;
    DocumentChange change;
    change.layers = true;
    notify(change);
    return true;
}

bool Document::setRapport(const RapportSettings& settings)
{
    if (!canChange() || settings == m_state.rapport)
        return false;
    if (settings.withViewOf(m_state.rapport) != m_state.rapport) {
        DocumentState next = m_state;
        next.rapport = settings;
        return apply(std::move(next), "Rapport");
    }
    clearPreview();
    m_state.rapport = settings;
    DocumentChange change;
    change.rapport = true;
    notify(change);
    return true;
}

bool Document::undo()
{
    if (!canUndo())
        return false;
    clearPreview();
    DocumentChange change = m_history.undo(m_state);
    change.history = true;
    notify(change);
    return true;
}

bool Document::redo()
{
    if (!canRedo())
        return false;
    clearPreview();
    DocumentChange change = m_history.redo(m_state);
    change.history = true;
    notify(change);
    return true;
}

bool Document::goToStep(std::size_t position)
{
    if (position > m_history.count() || !canChange())
        return false;
    if (position == m_history.position())
        return true;
    clearPreview();
    DocumentChange change;
    while (m_history.position() != position)
        change.merge(m_history.position() > position ? m_history.undo(m_state) : m_history.redo(m_state));
    if (change.canvasSize)
        change.pixels = Rect::fromSize(m_state.size); // the regions belong to different canvases
    change.history = true;
    notify(change); // once: there may be thousands of steps
    return true;
}

void Document::markSaved(UndoStack::StateId state)
{
    m_savedState = state;
    DocumentChange change;
    change.history = true;
    notify(change);
}

void Document::markUnsaved() { markSaved(std::numeric_limits<UndoStack::StateId>::max()); }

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
