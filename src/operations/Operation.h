#pragma once

#include "document/DocumentState.h"
#include "operations/Parameters.h"
#include "raster/PixelImage.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace loom {

/// How a running operation talks to its caller. Both functions may be empty and
/// may be called from any thread.
struct OperationContext {
    std::function<void(double fraction)> progress;
    std::function<bool()> cancelled;

    void report(double fraction) const
    {
        if (progress)
            progress(fraction);
    }
    [[nodiscard]] bool isCancelled() const { return cancelled && cancelled(); }
};

[[nodiscard]] inline Error cancelledError() { return {ErrorCode::Cancelled, "Cancelled."}; }

/// A command that turns one document state into another, with no user interface.
///
/// Everything the menus do to a whole design is an operation. That makes it
/// undoable, previewable, recordable in macros and usable in batch processing
/// without further work. `run` is called on a worker thread. It must depend on
/// its arguments only, so that a macro gives the same result every time.
struct Operation {
    std::string id;       ///< stable, such as "image.invert"; stored in macros
    std::string label;    ///< menu text and undo name
    std::vector<ParamSpec> parameters;
    std::function<Result<DocumentState>(DocumentState, const ParamSet&, const OperationContext&)> run;

    /// Optional: replaces defaults with values that suit the open design.
    std::function<void(const DocumentState&, ParamSet&)> suggest;
    /// Optional: why the operation cannot run now, or nothing when it can.
    std::function<std::optional<std::string>(const DocumentState&)> unavailable;
    /// Removes information that later steps cannot bring back (crop, flatten).
    /// Batch processing asks before running such a macro.
    bool destructive = false;
};

class OperationRegistry {
public:
    /// The id must be new.
    void add(Operation operation);
    [[nodiscard]] const Operation* find(const std::string& id) const;
    [[nodiscard]] const std::vector<Operation>& all() const { return m_operations; }

    /// Validates the parameters, checks availability and runs the operation.
    [[nodiscard]] Result<DocumentState> run(const std::string& id, DocumentState state, const ParamSet& parameters,
                                            const OperationContext& context = {}) const;

private:
    std::vector<Operation> m_operations;
};

// ------------------------------------------------- helpers for pixel operations

/// Explains why the active layer cannot be changed (missing, hidden, locked).
[[nodiscard]] std::optional<std::string> activeLayerProblem(const DocumentState& state);

/// Runs a filter over the active layer. Only the selected area changes, with
/// soft selection edges mixed in. The filter gets the pixels of the selection's
/// bounding box plus `margin` pixels of context on each side (transparent beyond
/// the canvas) and changes them in place; it must keep the image size.
[[nodiscard]] Result<DocumentState> filterActiveLayer(DocumentState state, int margin,
                                                      const std::function<Status(PixelImage&)>& filter);

/// Bounding box of all selected pixels; the whole canvas without a selection.
[[nodiscard]] Rect selectionBounds(const DocumentState& state);

} // namespace loom
