#include "macros/Macro.h"

#include "document/Document.h"

#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace loom {
namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Macro)
};

QString engineText(const std::string& text)
{
    return text.empty() ? QString() : QCoreApplication::translate("Engine", text.c_str());
}

Error stepError(const OperationRegistry& registry, const Macro& macro, std::size_t index, ErrorCode code,
                const QString& reason)
{
    return {code, Text::tr("Step %1, “%2”: %3")
                      .arg(QString::number(index + 1), operationLabel(registry, macro.steps[index].operation), reason)
                      .toStdString()};
}

} // namespace

bool Macro::hasActiveSteps() const
{
    return std::any_of(steps.begin(), steps.end(), [](const MacroStep& step) { return step.enabled; });
}

QString operationLabel(const OperationRegistry& registry, const std::string& id)
{
    const Operation* operation = registry.find(id);
    return operation ? engineText(operation->label) : QString::fromStdString(id);
}

std::optional<QString> stepProblem(const OperationRegistry& registry, const MacroStep& step)
{
    const Operation* operation = registry.find(step.operation);
    if (!operation)
        return Text::tr("This version of LoomPixel has no command “%1”.").arg(QString::fromStdString(step.operation));
    if (const Result<ParamSet> valid = validate(operation->parameters, step.parameters); !valid)
        return engineText(valid.error().message);
    return std::nullopt;
}

ParamSet repairedParameters(const Operation& operation, const ParamSet& values)
{
    ParamSet result = defaultParameters(operation.parameters);
    for (const ParamSpec& spec : operation.parameters) {
        const auto it = values.values().find(spec.id);
        if (it == values.values().end())
            continue;
        ParamSet single;
        single.set(spec.id, it->second);
        if (const Result<ParamSet> valid = validate({spec}, single); valid)
            result.set(spec.id, valid.value().values().at(spec.id));
    }
    return result;
}

QStringList destructiveSteps(const OperationRegistry& registry, const Macro& macro)
{
    QStringList labels;
    for (const MacroStep& step : macro.steps) {
        const Operation* operation = registry.find(step.operation);
        if (step.enabled && operation && operation->destructive)
            labels << engineText(operation->label);
    }
    labels.removeDuplicates();
    return labels;
}

Result<DocumentState> runMacro(const OperationRegistry& registry, const Macro& macro, DocumentState state,
                               const OperationContext& context)
{
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < macro.steps.size(); ++i) {
        if (!macro.steps[i].enabled)
            continue;
        if (const std::optional<QString> problem = stepProblem(registry, macro.steps[i]))
            return stepError(registry, macro, i, ErrorCode::InvalidArgument, *problem);
        active.push_back(i);
    }
    if (active.empty())
        return Error{ErrorCode::InvalidArgument, Text::tr("The macro has no active steps.").toStdString()};

    const double total = static_cast<double>(active.size());
    for (std::size_t n = 0; n < active.size(); ++n) {
        if (context.isCancelled())
            return cancelledError();
        const MacroStep& step = macro.steps[active[n]];
        OperationContext part;
        part.cancelled = context.cancelled;
        part.progress = [&context, n, total](double fraction) {
            context.report((static_cast<double>(n) + std::clamp(fraction, 0.0, 1.0)) / total);
        };
        Result<DocumentState> next = registry.run(step.operation, std::move(state), step.parameters, part);
        if (!next) {
            if (next.error().code == ErrorCode::Cancelled)
                return next.error();
            return stepError(registry, macro, active[n], next.error().code, engineText(next.error().message));
        }
        // Without this, a faulty step would only show as a macro without effect.
        if (!isValidState(next.value()))
            return stepError(registry, macro, active[n], ErrorCode::Internal, Text::tr("The result is not a valid design."));
        state = std::move(next).value();
        context.report(static_cast<double>(n + 1) / total);
    }
    // Filters stop early when cancelled and may return what they have so far.
    if (context.isCancelled())
        return cancelledError();
    return state;
}

} // namespace loom
