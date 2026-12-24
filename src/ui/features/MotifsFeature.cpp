#include "motifs/MotifArrange.h"
#include "motifs/MotifTool.h"
#include "ui/CanvasView.h"
#include "ui/features/Features.h"
#include "ui/features/MotifPanel.h"

#include <QAction>
#include <QMenu>

#include <memory>

namespace loom::ui {

void installMotifsFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    auto* panel = new MotifPanel(host);
    registerMotifOperations(host.operations().registry());
    registerMotifTools(host.editor().tools(),
                       [panel](const PixelImagePtr& image) { return panel->referenceFor(image); });

    const auto add = [&](const QString& id, const QString& text, void (MotifPanel::*command)(), bool needsDocument,
                         const QString& icon = {}) {
        return host.addAction(MenuId::Motifs, id, text, [panel, command] { (panel->*command)(); }, {}, icon,
                              needsDocument);
    };
    QAction* create = add(u"motif.create"_s, MotifPanel::tr("&Create from Selection…"), &MotifPanel::createFromDesign, true,
                          u"motif-create"_s);
    create->setStatusTip(MotifPanel::tr("Makes a motif of the selected part, or of the whole layer without a selection."));
    QAction* importing = add(u"motif.import"_s, MotifPanel::tr("&Import…"), &MotifPanel::importFiles, false, u"motif-import"_s);
    QAction* package = add(u"motif.exportPackage"_s, MotifPanel::tr("Export as &Package…"), &MotifPanel::exportPackage, false,
                           u"motif-export"_s);
    QAction* png = add(u"motif.exportPng"_s, MotifPanel::tr("Export as P&NG…"), &MotifPanel::exportPng, false);
    host.menu(MenuId::Motifs)->addSeparator();
    QAction* edit = add(u"motif.edit"_s, MotifPanel::tr("&Edit Details…"), &MotifPanel::editDetails, false);
    QAction* duplicate = add(u"motif.duplicate"_s, MotifPanel::tr("&Duplicate"), &MotifPanel::duplicateSelected, false);
    QAction* transform = add(u"motif.transform"_s, MotifPanel::tr("&Transform…"), &MotifPanel::transformSelected, false);
    QAction* remove = add(u"motif.delete"_s, MotifPanel::tr("De&lete…"), &MotifPanel::deleteSelected, false, u"motif-delete"_s);
    host.menu(MenuId::Motifs)->addSeparator();
    // Not addOperationAction(): the motif parameter is filled in from the panel.
    add(u"motif.arrange"_s, MotifPanel::tr("&Arrange in Design…"), &MotifPanel::arrangeInDesign, true);

    auto* separator = new QAction(panel);
    separator->setSeparator(true);
    panel->setActions({create, importing, package, remove},
                      {edit, duplicate, transform, png, package, separator, remove});
    const auto updateActions = [=] {
        const auto count = panel->selectedIds().size();
        for (QAction* action : {package, duplicate, transform, remove})
            action->setEnabled(count > 0);
        for (QAction* action : {png, edit})
            action->setEnabled(count == 1);
    };
    QObject::connect(panel, &MotifPanel::selectionChanged, panel, updateActions);
    updateActions();
    host.addPanel(u"panel.motifs"_s, MotifPanel::tr("Motifs"), panel, true, u"design"_s);

    // A running tool keeps the motif and options it was started with.
    const auto restart = [&host] {
        CanvasViewport* viewport = host.currentViewport();
        if (viewport && host.editor().tool().id == "motif") {
            viewport->cancelInteraction();
            viewport->activateTool();
        }
    };
    QObject::connect(&host.editor(), &EditorState::motifChanged, panel, restart);
    QObject::connect(&host.editor(), &EditorState::toolOptionsChanged, panel, restart);
    // Operations and saving end it. Bring the outline back without a click.
    const auto resume = [&host] {
        if (CanvasViewport* viewport = host.currentViewport(); viewport && host.editor().tool().id == "motif")
            viewport->activateTool();
    };
    QObject::connect(&host.operations(), &OperationRunner::activityChanged, panel, resume);
    QObject::connect(&host.fileTasks(), &FileTasks::activityChanged, panel, resume);

    const auto connection = std::make_shared<QMetaObject::Connection>();
    host.onSessionChanged(panel, [&host, panel, connection](DocumentSession*) {
        QObject::disconnect(*connection);
        if (CanvasViewport* viewport = host.currentViewport())
            *connection = QObject::connect(viewport, &CanvasViewport::motifDropped, panel, &MotifPanel::placeDropped);
    });
}

} // namespace loom::ui
