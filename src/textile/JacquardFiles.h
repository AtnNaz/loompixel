#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "operations/Parameters.h"
#include "textile/JacquardExporter.h"

#include <QString>

namespace loom {

/// Adds the formats that need Qt: the lift plan as PNG and the data sheet. Does
/// nothing if they are there already.
void registerFileExporters(JacquardExporterRegistry& registry);

/// Exports to a file. An existing file survives a failed or cancelled export.
[[nodiscard]] Status exportJacquardFile(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings,
                                        const QString& path, const OperationContext& context = {});

} // namespace loom
