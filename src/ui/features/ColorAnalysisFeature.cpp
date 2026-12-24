#include "color_operations/ColorCounting.h"
#include "color_operations/ColorOperations.h"
#include "colors/PaletteTools.h"
#include "ui/CanvasView.h"
#include "ui/FeatureHost.h"
#include "ui/OperationDialog.h"
#include "ui/features/ColorReductionDialog.h"
#include "ui/features/ColorStatisticsPanel.h"
#include "ui/features/ColorTask.h"
#include "ui/features/Features.h"
#include "ui/features/PaletteComparisonDialog.h"

#include <QCoreApplication>
#include <QMenu>
#include <QPointer>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QString text(const char* source) { return QCoreApplication::translate("ColorAnalysis", source); }

/// Shows an operation's dialog with some values filled in, then runs it.
void askWith(FeatureHost& host, const std::string& id, const std::function<void(ParamSet&)>& fill)
{
    const QPointer<DocumentSession> session = host.currentSession();
    const Operation* operation = host.operations().registry().find(id);
    if (!session || !operation)
        return;
    host.currentViewport()->finishInteraction();
    ParamSet values = defaultParameters(operation->parameters);
    if (operation->suggest)
        operation->suggest(session->document().state(), values);
    fill(values);
    OperationDialog dialog(host.operations(), *session, *operation, values, host.window());
    if (dialog.exec() == QDialog::Accepted && session && session == host.currentSession())
        host.runOperation(id, dialog.values());
}

/// The operation comes from the selection module, which this one does not know:
/// use it if it takes a colour, and ask for exact matches.
const ParamSpec* colorParameter(const Operation* operation)
{
    if (!operation)
        return nullptr;
    const auto found = std::find_if(operation->parameters.begin(), operation->parameters.end(),
                                    [](const ParamSpec& spec) { return spec.type == ParamType::Color; });
    return found == operation->parameters.end() ? nullptr : &*found;
}

const Operation* selectByColor(FeatureHost& host) { return host.operations().registry().find("select.byColor"); }

void selectColor(FeatureHost& host, Rgba8 color)
{
    const Operation* operation = selectByColor(host);
    const ParamSpec* parameter = colorParameter(operation);
    if (!parameter)
        return;
    ParamSet values;
    values.setColor(parameter->id, color);
    for (const ParamSpec& spec : operation->parameters) {
        if (spec.id == "tolerance" && spec.type == ParamType::Integer)
            values.set(spec.id, ParamValue(static_cast<std::int64_t>(spec.minimum)));
        else if (spec.id == "tolerance" && spec.type == ParamType::Real)
            values.set(spec.id, ParamValue(spec.minimum));
    }
    host.runOperation(operation->id, values);
}

void replaceChosen(FeatureHost& host, const std::vector<Rgba8>& colors, CountedPixels source)
{
    const std::string id = colors.size() == 1 ? "colors.replace" : "colors.replaceSeveral";
    askWith(host, id, [&](ParamSet& values) {
        if (colors.size() == 1) {
            values.setColor("from", colors.front());
            values.setColor("to", colors.front());
        } else {
            values.setColors("from", colors);
            values.setColors("to", colors);
        }
        values.set("layers", source == CountedPixels::Layer ? "active" : "all");
    });
}

void reduceColors(FeatureHost& host)
{
    const QPointer<DocumentSession> session = host.currentSession();
    if (!session)
        return;
    host.currentViewport()->finishInteraction();
    ColorReductionDialog dialog(host, session->document().state(), host.window());
    if (dialog.exec() == QDialog::Accepted && session && session == host.currentSession())
        host.runOperation("colors.reduce", dialog.parameters());
}

void comparePalettes(FeatureHost& host)
{
    DocumentSession* current = host.currentSession();
    if (!current)
        return;
    std::vector<PaletteComparisonDialog::Choice> choices;
    choices.push_back({text("Palette of %1").arg(current->displayName()), current->document().state().palette});
    for (const DocumentSession* other : host.sessions()) {
        if (other != current)
            choices.push_back({text("Palette of %1").arg(other->displayName()), other->document().state().palette});
    }
    choices.push_back({text("LoomPixel's standard palette"), Palette::defaultPalette()});
    PaletteComparisonDialog dialog(std::move(choices), host.window());

    // The colours in use take a moment to count; they join the list then.
    constexpr std::size_t kMost = 256;
    ColorTask task(&dialog);
    struct Used {
        Palette palette;
        bool complete = true;
    };
    task.start<Used>(
        [state = current->document().snapshot()](const OperationContext& context) -> Result<Used> {
            const Result<ColorCounts> counts = countColors(state, CountedPixels::Design, context);
            if (!counts)
                return counts.error();
            QuantizeRequest request;
            request.count = kMost;
            request.cancelled = context.cancelled;
            return Used{paletteOf(quantize(counts.value().colors, request), {}), counts.value().colors.size() <= kMost};
        },
        [&dialog, name = current->displayName()](const Result<Used>& used) {
            if (used)
                dialog.addChoice({(used.value().complete ? text("Colours used in %1") : text("Main colours of %1")).arg(name),
                                  used.value().palette});
        });
    dialog.exec();
}

} // namespace

void installColorAnalysisFeature(FeatureHost& host)
{
    registerColorOperations(host.operations().registry());

    host.menu(MenuId::Colors)->addSeparator();
    host.addAction(MenuId::Colors, u"colors.replace"_s, text("&Replace Colour…"), [&host] {
        askWith(host, "colors.replace", [&](ParamSet& p) { p.setColor("from", host.editor().color()); });
    });
    host.addOperationAction(MenuId::Colors, "colors.replaceSeveral");
    host.addAction(MenuId::Colors, u"colors.swap"_s, text("S&wap Two Colours…"), [&host] {
        askWith(host, "colors.swap", [&](ParamSet& p) { p.setColor("first", host.editor().color()); });
    });
    host.menu(MenuId::Colors)->addSeparator();
    host.addAction(MenuId::Colors, u"colors.reduce"_s, text("Re&duce Colours…"), [&host] { reduceColors(host); });
    host.addOperationAction(MenuId::Colors, "colors.mapToPalette");
    host.addOperationAction(MenuId::Colors, "colors.mergeSimilar");
    host.menu(MenuId::Colors)->addSeparator();
    host.addOperationAction(MenuId::Colors, "colors.paletteFromDesign");
    host.addOperationAction(MenuId::Colors, "colors.sortPalette");
    host.addOperationAction(MenuId::Colors, "colors.harmonise");
    host.addOperationAction(MenuId::Colors, "colors.adjustPalette");
    host.addAction(MenuId::Colors, u"colors.comparePalettes"_s, text("&Compare Palettes…"), [&host] { comparePalettes(host); });

    ColorPanelActions actions;
    actions.replace = [&host](const std::vector<Rgba8>& colors, CountedPixels source) { replaceChosen(host, colors, source); };
    actions.select = [&host](Rgba8 color) { selectColor(host, color); };
    actions.canSelect = [&host] { return colorParameter(selectByColor(host)) != nullptr; };
    host.addPanel(u"panel.colorStatistics"_s, text("Colour Statistics"),
                  new ColorStatisticsPanel(host, std::move(actions)), true, u"colors"_s);
}

} // namespace loom::ui
