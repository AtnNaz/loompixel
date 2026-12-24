#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "textile/Yarns.h"

#include <QImage>
#include <QJsonObject>

#include <string>
#include <string_view>

namespace loom {

/// The key in DocumentState::extensions.
inline constexpr const char* kYarnExtension = "yarns";

[[nodiscard]] std::string writeYarnSet(const YarnSet& set);
/// Untrusted text. Fails if anything in it is not valid or comes from a newer version.
[[nodiscard]] Result<YarnSet> readYarnSet(std::string_view json);
/// An empty set if the design has none.
[[nodiscard]] Result<YarnSet> yarnsOf(const DocumentState& state);
/// An empty set removes the entry.
void setYarns(DocumentState& state, const YarnSet& set);

[[nodiscard]] QJsonObject yarnToJson(const YarnSample& yarn);
[[nodiscard]] Result<YarnSample> yarnFromJson(const QJsonObject& object);

[[nodiscard]] QImage toImage(const YarnTexture& texture);
/// Fails for pictures of more than 200 megapixels.
[[nodiscard]] Result<YarnScan> toScan(const QImage& image);

} // namespace loom
