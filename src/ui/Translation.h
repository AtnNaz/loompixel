#pragma once

#include <QString>

namespace loom::ui {

/// "system", or a language code that availableLanguages() lists.
void installLanguage(const QString& setting);

struct Language {
    QString code;
    QString name; ///< in the language itself
};
[[nodiscard]] QList<Language> availableLanguages();

} // namespace loom::ui
