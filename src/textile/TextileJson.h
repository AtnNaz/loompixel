#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "textile/TextileData.h"

#include <QJsonObject>

#include <string>

namespace loom {

// The JSON behind DocumentState::extensions["textile"], see docs/JACQUARD.md.
// Its content is not trusted: anything that is not valid is refused as a whole.

[[nodiscard]] std::string writeTextileData(const TextileData& data);
/// UnsupportedVersion if a newer program wrote it.
[[nodiscard]] Result<TextileData> readTextileData(const std::string& json);

/// The data of a design, or defaults if it has none.
[[nodiscard]] Result<TextileData> textileDataOf(const DocumentState& state);

[[nodiscard]] QJsonObject machineToJson(const MachineProfile& profile);
[[nodiscard]] Result<MachineProfile> machineFromJson(const QJsonObject& object);
[[nodiscard]] QJsonObject harnessToJson(const HarnessPlan& plan);
[[nodiscard]] Result<HarnessPlan> harnessFromJson(const QJsonObject& object);

} // namespace loom
