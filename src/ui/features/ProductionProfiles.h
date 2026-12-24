#pragma once

#include "core/Result.h"
#include "production/ProductionData.h"

#include <QList>
#include <QString>

namespace loom::ui {

/// Construction, yarns and parameters under a name, for use in other designs.
struct ProductionProfile {
    QString file; ///< full path
    QString name;
    production::ProductionData data;
};

/// "production" in the library folder.
[[nodiscard]] QString profileDirectory();

// These read and write files; call them on a worker thread.

/// By name. Files that cannot be read are reported in the log and skipped.
[[nodiscard]] QList<ProductionProfile> loadProfiles(const QString& directory);
/// Replaces a profile of the same name. The number of pieces and the notes are
/// left out: they belong to an order.
[[nodiscard]] Status saveProfile(const QString& directory, const QString& name, production::ProductionData data);

} // namespace loom::ui
