// The yarns of the library and of the threads of a design.

#include "production/ProductionData.h"
#include "textile/TextileJson.h"
#include "textile/ThreadSelection.h"
#include "textile/YarnFiles.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/GeneratedNames.h"
#include "ui/features/Features.h"
#include "ui/features/YarnDialog.h"

#include <QCoreApplication>
#include <QMessageBox>
#include <QPointer>

#include <algorithm>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Yarns {
    Q_DECLARE_TR_FUNCTIONS(Yarns)
};

/// The colours of all warp and weft threads.
std::vector<YarnDialog::Thread> threadsOf(const TextileData& data, const Palette& palette)
{
    std::vector<YarnDialog::Thread> threads;
    const auto add = [&](const std::vector<ThreadGroup>& groups, const QString& use) {
        for (const ThreadGroup& group : groups) {
            const auto known = std::find_if(threads.begin(), threads.end(), [&](const YarnDialog::Thread& t) { return t.color == group.color; });
            if (known == threads.end() && threads.size() < YarnSet::kMaxLinks)
                threads.push_back({group.color, use, colorLabel(palette, group.color)});
            else if (known != threads.end() && !known->use.contains(use))
                known->use += u", "_s + use;
        }
    };
    add(data.warp, Yarns::tr("Warp"));
    for (const ThreadSystem& system : data.extraWarps)
        add(system.colors, Yarns::tr("Warp"));
    add(data.weft, Yarns::tr("Weft"));
    for (const ThreadSystem& system : data.extraWefts)
        add(system.colors, Yarns::tr("Weft"));
    return threads;
}

production::DensityUnit unitOf(YarnCountUnit unit)
{
    switch (unit) {
    case YarnCountUnit::Tex: return production::DensityUnit::Tex;
    case YarnCountUnit::Dtex: return production::DensityUnit::Dtex;
    case YarnCountUnit::Denier: return production::DensityUnit::Denier;
    case YarnCountUnit::Nm: return production::DensityUnit::Nm;
    case YarnCountUnit::Ne: return production::DensityUnit::Ne;
    }
    return production::DensityUnit::Tex;
}

/// Adds yarns that are not there yet, by their names.
void enterInProduction(DocumentState& state, const YarnSet& set)
{
    Result<production::ProductionData> data = production::productionData(state);
    if (!data)
        return; // not readable, so it must not be written over
    for (const YarnSample& yarn : set.yarns) {
        std::vector<production::Yarn>& known = data.value().yarns;
        if (known.size() >= production::kMaxYarns
            || std::any_of(known.begin(), known.end(), [&](const production::Yarn& y) { return y.name == yarn.name; }))
            continue;
        known.push_back({data.value().nextYarnId(), yarn.name, yarn.count, unitOf(yarn.unit), std::nullopt});
    }
    production::setProductionData(state, data.value());
}

void editYarns(FeatureHost& host)
{
    if (CanvasViewport* viewport = host.currentViewport())
        viewport->finishInteraction();
    const QPointer<DocumentSession> session = host.currentSession();
    if (!session)
        return;
    const QString title = Yarns::tr("Yarns");
    const Result<TextileData> data = textileDataOf(session->document().state());
    if (!data) {
        host.showError(title, engineText(data.error().message));
        return;
    }
    Result<YarnSet> set = yarnsOf(session->document().state());
    if (!set) {
        if (set.error().code == ErrorCode::UnsupportedVersion) {
            host.showError(title, engineText(set.error().message));
            return;
        }
        if (QMessageBox::question(host.window(), title, engineText(set.error().message) + u'\n' + Yarns::tr("Start again without yarns?")) != QMessageBox::Yes
            || !session)
            return;
        set = YarnSet{};
    }
    const QPointer<QWidget> window = host.window();
    YarnDialog dialog(std::move(set).value(), threadsOf(data.value(), session->document().state().palette), host.lastDirectory(), host.window());
    if (dialog.exec() != QDialog::Accepted || !window || !session || session != host.currentSession())
        return;
    if (session->isBusy()) {
        host.showStatus(Yarns::tr("Wait until the running operation has finished."));
        return;
    }
    DocumentState state = session->document().snapshot();
    const auto before = state.extensions;
    setYarns(state, dialog.yarns());
    if (dialog.forProduction())
        enterInProduction(state, dialog.yarns());
    if (state.extensions != before)
        session->document().apply(std::move(state), "Change Yarns");
}

} // namespace

void installYarnFeature(FeatureHost& host)
{
    host.addAction(MenuId::Textile, u"textile.yarnLibrary"_s, Yarns::tr("Yarn Library and &Scan…"), [&host] { editYarns(host); });
}

} // namespace loom::ui
