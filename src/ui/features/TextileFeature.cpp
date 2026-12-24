// The Textile menu: weaves, the weaving data of a design, checks and export.

#include "ui/features/Features.h"

#include "pattern_fill/RapportOperations.h"
#include "textile/JacquardExporter.h"
#include "textile/JacquardFiles.h"
#include "textile/TextileJson.h"
#include "textile/WifReader.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/EdgeStripes.h"
#include "ui/features/FloatRepairDialog.h"
#include "ui/features/HarnessDialog.h"
#include "ui/features/JacquardDialogs.h"
#include "ui/features/JacquardPanel.h"
#include "ui/features/JacquardPreview.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/WeavePanel.h"
#include "ui/features/WifImportDialog.h"
#include "ui/features/YarnColorsDialog.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Textile {
    Q_DECLARE_TR_FUNCTIONS(Textile)
};

/// Connects the panels, the menu and the current design. Owned by the window.
class TextileController final : public QObject {
public:
    explicit TextileController(FeatureHost& host) : QObject(host.window()), m_host(host)
    {
        registerFileExporters(jacquardExporters());
        m_workspace = new TextileWorkspace(host, this);
        m_weaves = new WeavePanel(*m_workspace);
        m_jacquard = new JacquardPanel(*m_workspace);

        host.addAction(MenuId::Textile, u"textile.weaves"_s, Textile::tr("&Weave Editor"), [this] { show(m_weaveDock); }, {},
                       u"weave"_s, false);
        host.addAction(MenuId::Textile, u"textile.jacquard"_s, Textile::tr("&Jacquard Data"),
                       [this] { showPage(JacquardPanel::ClothPage); }, {}, u"jacquard"_s);
        host.addAction(MenuId::Textile, u"textile.assign"_s, Textile::tr("&Assign Weaves to Colours"),
                       [this] { showPage(JacquardPanel::WeavesPage); });
        host.addAction(MenuId::Textile, u"textile.harness"_s, Textile::tr("&Harness Plan…"), [this] { editHarness(); });
        host.addAction(MenuId::Textile, u"textile.yarns"_s, Textile::tr("&Thread Colours from the Design…"),
                       [this] { chooseYarns(); });
        m_stripes = host.addAction(MenuId::Textile, u"textile.stripes"_s, Textile::tr("&Show Thread Colours at the Edges"),
                                   [this] { showStripes(); });
        m_stripes->setCheckable(true);
        host.menu(MenuId::Textile)->addSeparator();
        QAction* check = host.addAction(MenuId::Textile, u"textile.check"_s, Textile::tr("&Check Design for Weaving"), [this] {
            finishStroke();
            showPage(JacquardPanel::CheckPage);
            m_workspace->prepare();
        });
        QAction* preview = host.addAction(MenuId::Textile, u"textile.preview"_s, Textile::tr("Cloth and Lift Plan &Preview"),
                                          [this] { showPreview(); });
        QAction* fit = host.addAction(MenuId::Textile, u"textile.fitRepeat"_s, Textile::tr("&Fit Size to Weaves…"),
                                      [this] { withPlan([this] { fitRepeat(); }); });
        QAction* repair = host.addAction(MenuId::Textile, u"textile.repairFloats"_s, Textile::tr("&Repair Long Floats…"),
                                         [this] { withPlan([this] { repairLongFloats(); }); });
        host.menu(MenuId::Textile)->addSeparator();
        host.addAction(MenuId::Textile, u"textile.export"_s, Textile::tr("&Export for Weaving…"),
                       [this] { withPlan([this] { exportPlan(); }); });
        host.addAction(MenuId::Textile, u"textile.importWif"_s, Textile::tr("&Import WIF…"), [this] { importWif(); }, {}, {}, false);
        for (QAction* action : {check, preview, repair, fit})
            m_jacquard->addCheckAction(action);

        m_weaveDock = host.addPanel(u"panel.weave"_s, Textile::tr("Weave"), m_weaves, false, u"design"_s);
        m_jacquardDock = host.addPanel(u"panel.jacquard"_s, Textile::tr("Jacquard"), m_jacquard, false, u"design"_s);

        connect(m_jacquard, &JacquardPanel::weaveEditRequested, this, [this](const std::string& id) {
            m_weaves->editWeave(id);
            show(m_weaveDock);
        });
        connect(m_jacquard, &JacquardPanel::findingActivated, this, [this](const Rect& threads) {
            m_workspace->showOnCanvas(threads);
            if (m_preview)
                m_preview->view().showPlace(threads);
        });
        connect(m_workspace, &TextileWorkspace::jobChanged, this, &TextileController::runPending);
        host.onSessionChanged(this, [this](DocumentSession*) {
            m_pending = nullptr;
            showStripes();
        });
    }

private:
    void show(QDockWidget* dock)
    {
        dock->show();
        dock->raise();
        // In a small window the docks share their column evenly, which is too little here.
        constexpr int kUseful = 380;
        auto* window = qobject_cast<QMainWindow*>(m_host.window());
        if (window && !dock->isFloating() && dock->height() < kUseful)
            window->resizeDocks({dock}, {kUseful}, Qt::Vertical);
    }
    void showPage(JacquardPanel::Page page)
    {
        m_jacquard->showPage(page);
        show(m_jacquardDock);
    }
    void finishStroke()
    {
        if (CanvasViewport* viewport = m_host.currentViewport())
            viewport->finishInteraction();
    }

    /// Does something that needs the plan of the design as it is now, at once or
    /// as soon as the plan is ready.
    void withPlan(std::function<void()> action)
    {
        finishStroke();
        if (!m_workspace->isUsable()) {
            m_host.showStatus(m_workspace->problem());
            return;
        }
        if (m_workspace->isJobCurrent()) {
            action();
            return;
        }
        m_pending = std::move(action);
        m_host.showStatus(Textile::tr("Calculating the lift plan…"));
        m_workspace->prepare();
    }
    void runPending()
    {
        if (!m_pending || m_workspace->isPreparing())
            return;
        const std::function<void()> action = std::exchange(m_pending, nullptr);
        if (!m_workspace->isJobCurrent())
            return; // failed, which was reported, or the design changed meanwhile
        // Later: a dialog must not hold up the others who listen to the signal.
        QMetaObject::invokeMethod(this, action, Qt::QueuedConnection);
    }

    /// The strips belong to one canvas; another design gets its own.
    void showStripes()
    {
        for (const QPointer<EdgeStripes>& strip : m_strips)
            delete strip;
        m_strips.clear();
        CanvasViewport* viewport = m_host.currentViewport();
        if (!m_stripes->isChecked() || !viewport)
            return;
        m_strips = {new EdgeStripes(*m_workspace, *viewport, true), new EdgeStripes(*m_workspace, *viewport, false)};
    }

    void editHarness()
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session || !m_workspace->isUsable()) {
            m_host.showStatus(m_workspace->problem());
            return;
        }
        const QPointer<QObject> guard(this);
        HarnessDialog dialog(*m_workspace, session->document().size().width * m_workspace->data().threadsPerPixelX(), m_host.window());
        if (dialog.exec() == QDialog::Accepted && guard && session && session == m_host.currentSession())
            m_workspace->change("Change Harness Plan", [&](TextileData& data) { data.harness = dialog.plan(); });
    }

    void chooseYarns()
    {
        finishStroke();
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session || !m_workspace->isUsable()) {
            m_host.showStatus(m_workspace->problem());
            return;
        }
        const QPointer<QObject> guard(this);
        YarnColorsDialog dialog(*m_workspace, session->document().snapshot(), m_host.window());
        if (dialog.exec() != QDialog::Accepted || !guard || !session || session != m_host.currentSession())
            return;
        const bool changed = m_workspace->change("Take Thread Colours from the Design", [&](TextileData& data) {
            data.yarnRules = dialog.rules();
            for (const ThreadSelection::System& system : dialog.selection().systems) {
                if (system.index == 0)
                    (system.warp ? data.warp : data.weft) = system.colors;
                else
                    (system.warp ? data.extraWarps : data.extraWefts)[static_cast<std::size_t>(system.index) - 1].colors = system.colors;
            }
        });
        if (changed && !m_stripes->isChecked()) {
            m_stripes->setChecked(true); // shows what has been found
            showStripes();
        }
    }

    void showPreview()
    {
        finishStroke();
        if (!m_preview)
            m_preview = new JacquardPreviewWindow(*m_workspace, m_host.window());
        m_preview->show();
        m_preview->raise();
        m_preview->activateWindow();
    }

    void repairLongFloats()
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        const TextileWorkspace::JobPtr job = m_workspace->job();
        if (!session || !job)
            return;
        const QPointer<QObject> guard(this);
        FloatRepairDialog dialog(*m_workspace, session->document().snapshot(), job, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !guard || !session || session != m_host.currentSession())
            return;
        m_workspace->change(dialog.removesAll() ? "Remove Binding Points" : "Repair Long Floats", [&](TextileData& data) {
            if (dialog.removesAll()) {
                data.bindings.clear();
                data.bindingsSize = {};
            } else {
                addBindings(data, dialog.points(), {job->plan.ends(), job->plan.picks()});
            }
        });
    }

    void fitRepeat()
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        const TextileWorkspace::JobPtr job = m_workspace->job();
        if (!session || !job)
            return;
        RepeatFitDialog dialog(*job, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !session || session != m_host.currentSession())
            return;
        const SizeCorrection correction = dialog.correction();
        if (correction.size.isEmpty())
            return;
        if (correction.kind == SizeCorrection::Kind::RepeatDesign)
            m_host.runOperation(kTileDesignOperation, {{"columns", std::int64_t{correction.columns}},
                                                       {"rows", std::int64_t{correction.rows}}});
        else if (session->isBusy())
            m_host.showStatus(Textile::tr("Wait until the running operation has finished."));
        else if (!session->document().resizeCanvas(correction.size, {0, 0}))
            m_host.showStatus(Textile::tr("The canvas cannot have this size."));
    }

    void exportPlan()
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        const TextileWorkspace::JobPtr job = m_workspace->job();
        if (!session || !job)
            return;
        const QString title = Textile::tr("Export for Weaving");
        const QPointer<QObject> guard(this);
        JacquardExportDialog dialog(job, jacquardExporters(), m_format, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !guard || !session || !dialog.exporter())
            return;
        const JacquardExporter* exporter = dialog.exporter();
        const ParamSet settings = dialog.settings();
        m_format = exporter->id();

        const QString suffix = u'.' + QString::fromStdString(exporter->suffix());
        const QString base = QFileInfo(session->displayName()).completeBaseName();
        QString path = QFileDialog::getSaveFileName(m_host.window(), title, QDir(m_host.lastDirectory()).filePath(base + suffix),
                                                    u"%1 (*%2)"_s.arg(engineText(exporter->name()), suffix));
        if (path.isEmpty() || !guard)
            return;
        if (!path.endsWith(suffix, Qt::CaseInsensitive)) {
            path += suffix;
            // The dialog only asked about the name without the extension.
            if (QFileInfo::exists(path)
                && QMessageBox::question(m_host.window(), title,
                                         Textile::tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                    != QMessageBox::Yes)
                return;
            if (!guard)
                return;
        }
        m_host.rememberDirectory(path);
        const QString name = QFileInfo(path).fileName();
        m_host.fileTasks().runTask(
            Textile::tr("Exporting %1").arg(name), this,
            [job, exporter, settings, path] { return exportJacquardFile(*exporter, *job, settings, path); },
            [this, name](const Status& status) {
                if (status)
                    m_host.showStatus(Textile::tr("Exported %1").arg(name));
                else
                    m_host.showError(Textile::tr("“%1” could not be exported.").arg(name), engineText(status.error().message));
            });
    }

    void importWif()
    {
        const QString title = Textile::tr("Import WIF");
        const QPointer<QObject> guard(this);
        const QString path = QFileDialog::getOpenFileName(m_host.window(), title, m_host.lastDirectory(),
                                                          Textile::tr("Weaving Information File") + u" (*.wif)"_s);
        if (path.isEmpty() || !guard)
            return;
        m_host.rememberDirectory(path);
        importWifFile(path);
    }
    /// What the file task hands over. Large drafts take a moment, so everything that
    /// looks at all crossings happens there.
    struct WifImport {
        std::optional<WifDraft> draft;
        std::optional<Weave> repeat;
        std::optional<DocumentState> design;
    };
    void importWifFile(const QString& path)
    {
        const QString name = QFileInfo(path).fileName();
        const auto import = std::make_shared<WifImport>();
        m_host.fileTasks().runTask(
            Textile::tr("Reading %1").arg(name), this,
            [path, import]() -> Status {
                QFile file(path);
                if (!file.open(QIODevice::ReadOnly))
                    return Error{ErrorCode::ReadFailed, "The file could not be read."};
                Result<WifDraft> draft = readWif(file.read(static_cast<qint64>(kMaxWifBytes) + 1).toStdString());
                if (!draft)
                    return draft.error();
                import->draft = std::move(draft).value();
                import->repeat = repeatOf(import->draft->plan);
                return okStatus();
            },
            [this, path, name, import](const Status& status) {
                if (status)
                    useDraft(import, QFileInfo(path).completeBaseName());
                else
                    m_host.showError(Textile::tr("“%1” could not be read.").arg(name), engineText(status.error().message));
            });
    }
    void useDraft(const std::shared_ptr<WifImport>& import, const QString& name)
    {
        const QPointer<QObject> guard(this);
        WifImportDialog dialog(*import->draft, import->repeat, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !guard)
            return;
        if (const std::optional<Weave> weave = dialog.weave()) {
            m_weaves->showNewWeave(boundedName(import->draft->title.empty() ? name : foreignText(import->draft->title)), *weave);
            show(m_weaveDock);
            return;
        }
        m_host.fileTasks().runTask(
            Textile::tr("Reading %1").arg(name), this,
            [import]() -> Status {
                Result<WifDesign> design = designOf(*import->draft);
                if (!design)
                    return design.error();
                design.value().state.extensions[kTextileExtension] = writeTextileData(design.value().data);
                import->design = std::move(design).value().state;
                return okStatus();
            },
            [this, import, name](const Status& status) {
                if (status)
                    m_host.addDocument(std::move(*import->design), name);
                else
                    m_host.showError(Textile::tr("The draft could not be made a design."), engineText(status.error().message));
            });
    }

    FeatureHost& m_host;
    TextileWorkspace* m_workspace = nullptr;
    WeavePanel* m_weaves = nullptr;
    JacquardPanel* m_jacquard = nullptr;
    QDockWidget* m_weaveDock = nullptr;
    QDockWidget* m_jacquardDock = nullptr;
    QPointer<JacquardPreviewWindow> m_preview;
    QAction* m_stripes = nullptr;
    std::vector<QPointer<EdgeStripes>> m_strips;
    std::function<void()> m_pending; ///< waits for the plan
    std::string m_format = "lift.png"; ///< the one used last
};

} // namespace

void installTextileFeature(FeatureHost& host) { new TextileController(host); }

} // namespace loom::ui
