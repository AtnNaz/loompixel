#pragma once

#include "motifs/MotifTransform.h"
#include "operations/Operation.h"

#include <string>
#include <string_view>

namespace loom {

/// A motif as the text parameter of an operation. Macros thus contain the motif
/// itself and work on computers that do not have it in their library.
struct MotifText {
    MotifReference reference; ///< the id may be empty
    PixelImage image;
};

/// "loommotif1:<id>:<name, percent-encoded>:<PNG in Base64>".
[[nodiscard]] Result<std::string> encodeMotifText(const MotifReference& reference, const PixelImage& image);
/// Refuses everything that encodeMotifText() would not write.
[[nodiscard]] Result<MotifText> decodeMotifText(std::string_view text);

/// The operation "motif.arrange".
void registerMotifOperations(OperationRegistry& registry);

} // namespace loom
