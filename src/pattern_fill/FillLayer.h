#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <cstdint>
#include <functional>

namespace loom {

/// An endless pattern in design coordinates.
struct FillPattern {
    /// Writes `count` pixels of row y, starting at x. Called from several
    /// threads; must depend on its arguments only.
    std::function<void(int x, int y, int count, Rgba8* out)> row;
    /// The pattern repeats after this many pixels. 0 when it does not, or when
    /// that is unknown. Lets equal tiles be computed and stored once.
    std::int64_t periodX = 0;
    std::int64_t periodY = 0;
};

/// Fills the selection, or the whole active layer, with a pattern. Soft edges of
/// the selection are mixed in. With `keepUnderTransparent`, the layer stays as
/// it is where the pattern is fully transparent; otherwise it is cleared there.
[[nodiscard]] Result<DocumentState> fillActiveLayer(DocumentState state, const FillPattern& pattern,
                                                    bool keepUnderTransparent, const OperationContext& context = {});

} // namespace loom
