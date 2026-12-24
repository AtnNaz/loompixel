#pragma once

#include <QCoreApplication>
#include <QString>

#include <string>

namespace loom::reports {

/// Translates texts of a report. One context for the whole module.
[[nodiscard]] inline QString reportText(const char* text) { return QCoreApplication::translate("Report", text); }

/// Texts of the production module, which knows no Qt.
[[nodiscard]] inline QString engineText(const std::string& text)
{
    return text.empty() ? QString() : QCoreApplication::translate("Engine", text.c_str());
}

/// A formula of the production module with its few words in the language of the
/// interface.
[[nodiscard]] QString formulaText(const std::string& formula);

} // namespace loom::reports
