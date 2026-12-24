#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/PileCarpet.h"

#include <QString>

namespace loom {

/// Writes which frame makes each tuft: an indexed PNG with one pixel for a tuft. The
/// index is the number of the frame, 0 without pile and 255 where no frame has the
/// yarn. The colours only tell frames apart.
[[nodiscard]] Status writeFrameMap(const DocumentState& state, const PileCarpet& carpet, const QString& path, const OperationContext& context = {});
/// Writes creelCsv().
[[nodiscard]] Status writeCreelList(const DocumentState& state, const PileCarpet& carpet, const QString& path, const OperationContext& context = {});

} // namespace loom
