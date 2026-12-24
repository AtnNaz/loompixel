#pragma once

#include "core/Geometry.h"

namespace loom {

/// What an edit touched. Observers use it to refresh only what is stale.
struct DocumentChange {
    Rect pixels;             ///< canvas region whose composited result may differ
    bool canvasSize = false; ///< the canvas has new dimensions; everything is stale
    bool layers = false;     ///< layer list, layer properties or active layer
    bool properties = false; ///< physical design properties
    bool palette = false;
    bool metadata = false;
    bool history = false; ///< undo/redo availability or modified state

    DocumentChange& merge(const DocumentChange& other)
    {
        pixels = pixels.united(other.pixels);
        canvasSize |= other.canvasSize;
        layers |= other.layers;
        properties |= other.properties;
        palette |= other.palette;
        metadata |= other.metadata;
        history |= other.history;
        return *this;
    }
};

class DocumentObserver {
public:
    virtual ~DocumentObserver() = default;
    /// Must not modify the document from inside the callback.
    virtual void documentChanged(const DocumentChange& change) = 0;
};

} // namespace loom
