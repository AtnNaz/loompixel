#pragma once

#include <QCoreApplication>
#include <QString>

#include <string>

namespace loom::ui {

/// Translates a text that comes from the engine, which knows no Qt: labels of
/// operations, tools and parameters, undo names and error messages.
[[nodiscard]] inline QString engineText(const std::string& text)
{
    return text.empty() ? QString() : QCoreApplication::translate("Engine", text.c_str());
}

} // namespace loom::ui
