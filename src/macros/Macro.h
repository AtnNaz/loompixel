#pragma once

#include "operations/Operation.h"

#include <QString>
#include <QStringList>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace loom {

/// One operation with its values. Disabled steps are kept but not carried out.
struct MacroStep {
    std::string operation;
    ParamSet parameters;
    bool enabled = true;
    friend bool operator==(const MacroStep&, const MacroStep&) = default;
};

/// Operations that run one after another on the same design. A macro may name
/// operations that this version does not have; it can still be shown, changed
/// and saved, but not run.
struct Macro {
    QString name;
    QString description;
    std::vector<MacroStep> steps;
    friend bool operator==(const Macro&, const Macro&) = default;

    [[nodiscard]] bool hasActiveSteps() const;
};

/// The operation's label in the user's language, or the id if it is unknown.
[[nodiscard]] QString operationLabel(const OperationRegistry& registry, const std::string& id);

/// Why the step cannot run in any design: its operation is unknown, or a value
/// is not valid. Nothing if the step is all right.
[[nodiscard]] std::optional<QString> stepProblem(const OperationRegistry& registry, const MacroStep& step);

/// The step's values, with the default for each that is missing or not valid.
/// Values the operation does not know are dropped.
[[nodiscard]] ParamSet repairedParameters(const Operation& operation, const ParamSet& values);

/// Labels of the active steps that remove information, each once.
[[nodiscard]] QStringList destructiveSteps(const OperationRegistry& registry, const Macro& macro);

/// Runs the active steps on one state. All of them are checked before the first
/// one starts. Errors name the step, counted from 1 as in the step list.
[[nodiscard]] Result<DocumentState> runMacro(const OperationRegistry& registry, const Macro& macro, DocumentState state,
                                             const OperationContext& context = {});

} // namespace loom
