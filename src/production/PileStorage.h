#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "textile/PileCarpet.h"

#include <string>
#include <string_view>

namespace loom::production {

/// The key in DocumentState::extensions.
inline constexpr const char* kPileExtension = "pile";

[[nodiscard]] std::string pileToJson(const PileCarpet& carpet);
/// Untrusted text. Fails when anything in it makes no sense, or when it comes from
/// a newer version, which must then not be overwritten.
[[nodiscard]] Result<PileCarpet> pileFromJson(std::string_view text);

/// A carpet without frames if the design has none.
[[nodiscard]] Result<PileCarpet> pileCarpet(const DocumentState& state);
/// A carpet without anything in it removes the entry.
void setPileCarpet(DocumentState& state, const PileCarpet& carpet);

} // namespace loom::production
