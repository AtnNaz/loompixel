#include "colorways/Colorway.h"
#include "ui/FeatureHost.h"
#include "ui/features/ColorwayPanel.h"
#include "ui/features/Features.h"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QMenu>

namespace loom::ui {
namespace {

QString tr(const char* text) { return QCoreApplication::translate("Colourways", text); }

} // namespace

void installColorwaysFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    registerColorwayOperations(host.operations().registry());

    auto* panel = new ColorwayPanel(host);
    QDockWidget* dock = host.addPanel(u"panel.colorways"_s, tr("Colourways"), panel, true, u"colors"_s);
    const auto add = [&host, panel, dock](const QString& id, const QString& text, void (ColorwayPanel::*command)()) {
        host.addAction(MenuId::Colors, id, text, [panel, dock, command] {
            dock->show();
            dock->raise();
            (panel->*command)();
        });
    };
    host.menu(MenuId::Colors)->addSeparator();
    add(u"colorways.fromDesign"_s, tr("&New Colourway from the Design"), &ColorwayPanel::createFromDesign);
    add(u"colorways.fromPalette"_s, tr("New Colourway from the &Palette"), &ColorwayPanel::createFromPalette);
    add(u"colorways.generate"_s, tr("&Generate Colourways…"), &ColorwayPanel::generate);
    QAction* preview = host.addAction(MenuId::Colors, u"colorways.preview"_s, tr("&Show Colourway on Canvas"),
                                      [panel] { panel->setPreviewed(!panel->isPreviewed()); });
    preview->setCheckable(true);
    QObject::connect(panel, &ColorwayPanel::previewChanged, preview, &QAction::setChecked);
    add(u"colorways.apply"_s, tr("&Apply Colourway to the Design…"), &ColorwayPanel::applyToDesign);
    add(u"colorways.compare"_s, tr("&Compare Colourways…"), &ColorwayPanel::compare);
    add(u"colorways.export"_s, tr("&Export Colourways…"), &ColorwayPanel::exportPictures);
}

} // namespace loom::ui
