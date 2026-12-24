#pragma once

#include <QString>

namespace loom {

/// Text for searching: without case, accents and the difference between dotted
/// and dotless i, so that "ipek" finds "İPEK" and "isik" finds "IŞIK".
[[nodiscard]] QString foldText(const QString& text);

} // namespace loom
