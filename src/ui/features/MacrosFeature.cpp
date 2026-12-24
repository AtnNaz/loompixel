#include "ui/features/Features.h"

#include "ui/FeatureHost.h"
#include "ui/features/MacroPanel.h"

#include <QAction>
#include <QDockWidget>
#include <QMenu>

namespace loom::ui {

void installMacrosFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    auto* panel = new MacroPanel(host);
    const auto add = [&](const QString& id, const QString& text, void (MacroPanel::*command)(), bool needsDocument,
                         const QString& icon = {}, const QList<QKeySequence>& shortcuts = {}) {
        return host.addAction(MenuId::Tools, id, text, [panel, command] { (panel->*command)(); }, shortcuts, icon,
                              needsDocument);
    };
    // For the panel only. They keep an entry in the list of shortcuts.
    QMenu* tools = host.menu(MenuId::Tools);
    const auto addToPanel = [&](const QString& id, const QString& text, void (MacroPanel::*command)(),
                                const QString& icon = {}) {
        QAction* action = add(id, text, command, false, icon);
        tools->removeAction(action);
        return action;
    };

    QAction* record = add(u"macro.record"_s, MacroPanel::tr("Start &Recording Macro"), &MacroPanel::toggleRecording, true,
                          u"macro-record"_s, {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R)});
    record->setCheckable(true);
    QMenu* runMenu = tools->addMenu(MacroPanel::tr("Run &Macro"));
    runMenu->setObjectName(u"macroRunMenu"_s);
    QAction* batch = add(u"macro.batch"_s, MacroPanel::tr("&Batch Processing…"), &MacroPanel::showBatch, false,
                         u"macro-batch"_s);
    tools->addSeparator(); // the tools follow

    QAction* run = add(u"macro.run"_s, MacroPanel::tr("Run Chosen Macro"), &MacroPanel::runSelected, true, u"macro-run"_s);
    QAction* runAll = add(u"macro.runAll"_s, MacroPanel::tr("Run Chosen Macro on All Open Designs"),
                          &MacroPanel::runOnAllDesigns, true);
    tools->removeAction(run);
    tools->removeAction(runAll);
    const auto fillRunMenu = [panel, runMenu, runAll] {
        panel->fillRunMenu(*runMenu);
        runMenu->addSeparator();
        runMenu->addAction(runAll);
    };
    QObject::connect(runMenu, &QMenu::aboutToShow, panel, fillRunMenu);
    // macOS leaves out a submenu without entries, and then never asks for them.
    fillRunMenu();
    QAction* create = addToPanel(u"macro.new"_s, MacroPanel::tr("New Macro…"), &MacroPanel::createNew, u"macro-new"_s);
    QAction* rename = addToPanel(u"macro.rename"_s, MacroPanel::tr("Rename Macro…"), &MacroPanel::editDetails);
    QAction* duplicate = addToPanel(u"macro.duplicate"_s, MacroPanel::tr("Duplicate Macro"),
                                    &MacroPanel::duplicateSelected, u"layer-duplicate"_s);
    QAction* remove = addToPanel(u"macro.delete"_s, MacroPanel::tr("Delete Macro…"), &MacroPanel::deleteSelected,
                                 u"motif-delete"_s);
    QAction* importing = addToPanel(u"macro.import"_s, MacroPanel::tr("Import Macros…"), &MacroPanel::importFiles,
                                    u"motif-import"_s);
    QAction* exporting = addToPanel(u"macro.export"_s, MacroPanel::tr("Export Macro…"), &MacroPanel::exportSelected,
                                    u"motif-export"_s);
    auto* separator = new QAction(panel);
    separator->setSeparator(true);
    panel->setActions({record, run, create, duplicate, importing, exporting, batch, remove},
                      {run, runAll, batch, separator, rename, duplicate, exporting, remove});

    const auto update = [=] {
        const bool chosen = !panel->selectedId().isEmpty();
        for (QAction* action : {duplicate, exporting})
            action->setEnabled(chosen);
        rename->setEnabled(chosen && !panel->isTemplateSelected());
        remove->setEnabled(chosen && !panel->isTemplateSelected());
        const bool recording = panel->recorder().isRecording();
        record->setChecked(recording);
        record->setText(recording ? MacroPanel::tr("Stop &Recording Macro") : MacroPanel::tr("Start &Recording Macro"));
    };
    QObject::connect(panel, &MacroPanel::selectionChanged, panel, update);
    // A click toggles the check mark, whatever the user then decides.
    QObject::connect(record, &QAction::triggered, panel, update);
    update();

    QDockWidget* dock = host.addPanel(u"panel.macros"_s, MacroPanel::tr("Macros"), panel, false, u"design"_s);
    QObject::connect(panel, &MacroPanel::selectionNeeded, panel, [&host, dock] {
        dock->show();
        dock->raise();
        host.showStatus(MacroPanel::tr("Choose a macro in the Macros panel first."));
    });
}

} // namespace loom::ui
