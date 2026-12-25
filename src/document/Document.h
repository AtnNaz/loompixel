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

    /// Sets pixels [x0, x1) of row y. Where the selection covers a pixel only
    /// partly, the colour is mixed in accordingly. Pixels of a protected colour stay
    /// as they are. If the document's rapport
    /// asks for it, spans beyond the canvas continue on the opposite edge.
    void fillSpan(int y, int x0, int x1, Rgba8 color);
    /// The same for a row of individual pixels.
    void writeSpan(int y, int x0, const Rgba8* pixels, int count);
    /// The layer's pixel as it was before this edit, at a position that may lie
    /// beyond the canvas when drawing across the repeat. Soft brushes need it:
    /// they blend a whole stroke, not each dab, with what was there.
    [[nodiscard]] Rgba8 original(int x, int y) const;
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
    template <typename Source>
    void mapSpan(int y, int x0, int x1, const Source& source);
    template <typename Source>
    void writeLocal(int y, int x0, int x1, const Source& source);
    void capture(int y, int x0, int x1);

    Document* m_document;
    TileGrid* m_grid;
    LayerId m_layer;
    std::string m_name;
    std::shared_ptr<const MaskGrid> m_selection;
    std::vector<Rgba8> m_protected;
    RapportLayout m_layout;
    bool m_wraps = false;
    std::vector<std::int32_t> m_captured; ///< index into m_saved + 1, or 0, per tile
    std::vector<SavedTile> m_saved;
    Rect m_touched;
    Rect m_unflushed;
};

/// Whether the mask selects at least one pixel of the canvas.
[[nodiscard]] bool selectsAnything(const MaskGrid& mask);

/// Whether a state is consistent: sizes match, ids are unique, limits are kept.
[[nodiscard]] bool isValidState(const DocumentState& state);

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
    /// Colours that drawing leaves alone where the layer has them. A setting for the
    /// work on this document, neither saved nor undone; edits that are open keep theirs.
    [[nodiscard]] const std::vector<Rgba8>& protectedColors() const { return m_protected; }
    void setProtectedColors(std::vector<Rgba8> colors) { m_protected = std::move(colors); }
    /// What the canvas shows: state(), or the preview while there is one.
    [[nodiscard]] const DocumentState& displayState() const { return m_preview ? *m_preview : m_state; }
    [[nodiscard]] const Layer* activeLayer() const { return m_state.findLayer(m_state.activeLayer); }

    /// Null when the layer does not exist, is hidden or locked, or when another
    /// edit is open. The document must outlive the returned edit.
    [[nodiscard]] std::unique_ptr<PixelEdit> beginPixelEdit(LayerId layer, std::string name);
    [[nodiscard]] bool isEditing() const { return m_edit != nullptr; }
    /// While locked, every modification is refused as during a pixel edit. Used
    /// while an operation works on a snapshot, whose result a change would make
    /// worthless. Saving and previews stay possible.
    void setLocked(bool locked) { m_locked = locked; }
    [[nodiscard]] bool isLocked() const { return m_locked; }

    /// Replaces the whole state as one undo step. Build `next` from snapshot():
    /// unchanged tiles then stay shared, and only differences cost memory.
    /// Returns false when a pixel edit is open, `next` is not valid, or nothing
    /// differs. Ends a preview. A selection that has become empty, for example by
    /// cropping, is removed: it would block all drawing without being visible.
    bool apply(DocumentState next, std::string undoName);

    /// Shows `state` on the canvas without changing the document. Any change to
    /// the document ends the preview.
    /// `isPartial`: it is right only where the canvas shows it.
    void setPreview(DocumentState state, bool isPartial = false);
    void clearPreview();
    [[nodiscard]] bool hasPreview() const { return m_preview != nullptr; }
    [[nodiscard]] bool isPreviewPartial() const { return m_preview && m_isPreviewPartial; }

    // Each of these is one undo step. They return false, and change nothing,
    // when the value is unchanged or invalid or a pixel edit is open.
    bool setPalette(Palette palette, std::string undoName);
    bool setProperties(DesignProperties properties, std::string undoName);
    bool setMetadata(DocumentMetadata metadata, std::string undoName);
    /// Resizes the canvas and places the old content at `offset`. Content that
    /// falls outside is cropped (undo restores it); new area is transparent.
    bool resizeCanvas(Size size, Point offset);
    /// Not an undo step: changes which layer is edited, not the design.
    bool setActiveLayer(LayerId layer);
    /// An undo step only if the repeat itself changes, not for viewing options.
    bool setRapport(const RapportSettings& settings);

    [[nodiscard]] bool canUndo() const { return canChange() && m_history.canUndo(); }
    [[nodiscard]] bool canRedo() const { return canChange() && m_history.canRedo(); }
    [[nodiscard]] std::string undoName() const { return m_history.undoName(); }
    [[nodiscard]] std::string redoName() const { return m_history.redoName(); }
    bool undo();
    bool redo();
    /// The steps that can be undone and redone, for a list of them.
    [[nodiscard]] const UndoStack& history() const { return m_history; }
    /// Undoes or redoes until so many steps of history() are applied. Observers hear of
    /// it once.
    bool goToStep(std::size_t position);

    [[nodiscard]] UndoStack::StateId stateId() const { return m_history.currentState(); }
    [[nodiscard]] UndoStack::StateId savedState() const { return m_savedState; }
    [[nodiscard]] bool isModified() const { return m_history.currentState() != m_savedState; }
    /// Records that the given state is what is on disk. Pass the stateId() that
    /// was current when the snapshot was taken: later edits stay "modified".
    void markSaved(UndoStack::StateId state);
    /// For content that exists in no file, such as a recovered design.
    void markUnsaved();

    void addObserver(DocumentObserver* observer);
    void removeObserver(DocumentObserver* observer);

private:
    friend class PixelEdit;
    [[nodiscard]] bool canChange() const { return !m_edit && !m_locked; }
    void push(std::unique_ptr<Command> command, DocumentChange change);
    void notify(const DocumentChange& change);
    template <typename T>
    bool setField(T DocumentState::*field, bool DocumentChange::*flag, T value, std::string undoName);

    DocumentState m_state;
    UndoStack m_history;
    UndoStack::StateId m_savedState = 0;
    PixelEdit* m_edit = nullptr;
    bool m_locked = false;
    std::vector<Rgba8> m_protected;
    std::unique_ptr<DocumentState> m_preview;
    bool m_isPreviewPartial = false;
    std::vector<DocumentObserver*> m_observers;
};

} // namespace loom
