#include "ui/CanvasView.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"
#include "ui/features/SimulationWindow.h"

#include <QCoreApplication>
#include <QList>
#include <QString>

namespace loom::ui {
namespace {

QString tr(const char* text) { return QCoreApplication::translate("Simulation", text); }

} // namespace

void installSimulationFeature(FeatureHost& host)
{
    host.addAction(
        MenuId::Textile, QStringLiteral("simulation.show"), tr("&Simulate Carpet or Cloth…"),
        [&host] {
            DocumentSession* session = host.currentSession();
            if (!session)
                return;
            if (CanvasViewport* viewport = host.currentViewport())
                viewport->finishInteraction(); // the simulation shows what is drawn
            const auto windows = host.window()->findChildren<SimulationWindow*>();
            for (SimulationWindow* window : windows) {
                if (window->session() == session && window->isVisible()) {
                    window->raise();
                    window->activateWindow();
                    return;
                }
            }
            (new SimulationWindow(host, *session))->show();
        },
        {}, QStringLiteral("simulation"));
}

} // namespace loom::ui
