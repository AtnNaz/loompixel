#pragma once

#include "document/DocumentChange.h"
#include "document/DocumentState.h"
#include "document/UndoStack.h"

#include <memory>
#include <string>
#include <vector>

namespace loom {

class Document;

/// An interactive pixel edit on one layer, for example one pencil stroke.
///
/// Pixels change immediately. commit() turns the whole edit into a single undo
/// step; destroying or cancelling an open edit restores the original pixels.
/// While an edit is open the document refuses every other modification.
class PixelEdit {
public:
    ~PixelEdit();
    PixelEdit(const PixelEdit&) = delete;
    PixelEdit& operator=(const PixelEdit&) = delete;

    void fillSpan(int y, int x0, int x1, Rgba8 color);
    /// Tells observers about the pixels touched since the previous flush.
    void flush();
    /// Returns false when nothing changed; no undo step is created then.
    bool commit();
    void cancel();
    [[nodiscard]] bool isOpen() const { return m_document != nullptr; }

private:
    friend class Document;
    PixelEdit(Document& document, Layer& layer, std::string name);

    struct SavedTile {
        TileCoord coord;
        TilePtr before;
    };

    Document* m_document;
    TileGrid* m_grid;
    LayerId m_layer;
    std::string m_name;
    std::vector<bool> m_captured;
    std::vector<SavedTile> m_saved;
    Rect m_touched;
    Rect m_unflushed;
};

/// Owns a DocumentState and its history. Knows nothing about rendering, files
/// or widgets. Belongs to one thread; hand snapshots to others.
class Document {
public:
    explicit Document(DocumentState initial, std::size_t undoMemoryLimit = UndoStack::kDefaultMemoryLimit);
    ~Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    [[nodiscard]] const DocumentState& state() const { return m_state; }
    [[nodiscard]] DocumentState snapshot() const { return m_state; }
    [[nodiscard]] Size size() const { return m_state.size; }
    [[nodiscard]] const Layer* activeLayer() const { return m_state.findLayer(m_state.activeLayer); }

    /// Null when the layer does not exist, is hidden or locked, or when another
    /// edit is open. The document must outlive the returned edit.
    [[nodiscard]] std::unique_ptr<PixelEdit> beginPixelEdit(LayerId layer, std::string name);
    [[nodiscard]] bool isEditing() const { return m_edit != nullptr; }

    // Each of these is one undo step. They return false, and change nothing,
    // when the value is unchanged or invalid or a pixel edit is open.
    bool setPalette(Palette palette, std::string undoName);
    bool setProperties(DesignProperties properties, std::string undoName);
    bool setMetadata(DocumentMetadata metadata, std::string undoName);
    /// Resizes the canvas and places the old content at `offset`. Content that
    /// falls outside is cropped (undo restores it); new area is transparent.
    bool resizeCanvas(Size size, Point offset);

    [[nodiscard]] bool canUndo() const { return !isEditing() && m_history.canUndo(); }
    [[nodiscard]] bool canRedo() const { return !isEditing() && m_history.canRedo(); }
    [[nodiscard]] std::string undoName() const { return m_history.undoName(); }
    [[nodiscard]] std::string redoName() const { return m_history.redoName(); }
    bool undo();
    bool redo();

    [[nodiscard]] UndoStack::StateId stateId() const { return m_history.currentState(); }
    [[nodiscard]] bool isModified() const { return m_history.currentState() != m_savedState; }
    /// Records that the given state is what is on disk. Pass the stateId() that
    /// was current when the snapshot was taken: later edits stay "modified".
    void markSaved(UndoStack::StateId state);

    void addObserver(DocumentObserver* observer);
    void removeObserver(DocumentObserver* observer);

private:
    friend class PixelEdit;
    void push(std::unique_ptr<Command> command, DocumentChange change);
    void notify(const DocumentChange& change);
    template <typename T>
    bool setField(T DocumentState::*field, bool DocumentChange::*flag, T value, std::string undoName);

    DocumentState m_state;
    UndoStack m_history;
    UndoStack::StateId m_savedState = 0;
    PixelEdit* m_edit = nullptr;
    std::vector<DocumentObserver*> m_observers;
};

} // namespace loom
