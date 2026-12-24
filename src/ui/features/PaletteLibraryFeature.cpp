#include "ui/FeatureHost.h"
#include "ui/features/Features.h"
#include "ui/features/PaletteLibraryPanel.h"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QMenu>

namespace loom::ui {
namespace {

QString tr(const char* text) { return QCoreApplication::translate("PaletteLibrary", text); }

} // namespace

void installPaletteLibraryFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    auto* panel = new PaletteLibraryPanel(host);
    QDockWidget* dock = host.addPanel(u"panel.paletteLibrary"_s, tr("Palette Library"), panel, true, u"colors"_s);
    // Not a show event: docks behind another tab count as shown.
    QObject::connect(dock, &QDockWidget::visibilityChanged, panel, [panel](bool visible) {
        if (visible)
            panel->refresh();
    });
    const auto add = [&host, panel, dock](const QString& id, const QString& text, void (PaletteLibraryPanel::*command)(),
                                          bool needsDocument) {
        host.addAction(
            MenuId::Colors, id, text,
            [panel, dock, command] {
                dock->show();
                dock->raise();
                (panel->*command)();
            },
            {}, {}, needsDocument);
    };
    host.menu(MenuId::Colors)->addSeparator();
    add(u"palettes.save"_s, tr("&Save Palette to Library…"), &PaletteLibraryPanel::saveDesignPalette, true);
    add(u"palettes.load"_s, tr("&Load Palette from Library"), &PaletteLibraryPanel::replaceDesignPalette, true);
    add(u"palettes.append"_s, tr("Append Palette from Library"), &PaletteLibraryPanel::appendToDesignPalette, true);
    add(u"palettes.import"_s, tr("&Import Palettes…"), &PaletteLibraryPanel::chooseAndImport, false);
    add(u"palettes.export"_s, tr("E&xport Library Palette…"), &PaletteLibraryPanel::chooseAndExport, false);
}

} // namespace loom::ui
