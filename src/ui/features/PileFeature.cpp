// Pile carpets with frames: the dialog and the files for the creel.

#include "production/PileStorage.h"
#include "textile/PileFiles.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"
#include "ui/features/PileDialog.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>

#include <optional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Pile {
    Q_DECLARE_TR_FUNCTIONS(Pile)
};

class PileController final : public QObject {
public:
    explicit PileController(FeatureHost& host) : QObject(host.window()), m_host(host)
    {
        host.menu(MenuId::Textile)->addSeparator();
        host.addAction(MenuId::Textile, u"textile.pile"_s, Pile::tr("Pile Carpet with &Frames…"), [this] { edit(); });
        host.addAction(MenuId::Textile, u"textile.pileExport"_s, Pile::tr("Export Frames and Creel &List…"), [this] { exportFrames(); });
    }

private:
    void finishStroke()
    {
        if (CanvasViewport* viewport = m_host.currentViewport())
            viewport->finishInteraction();
    }

    /// The carpet of the open design; says why if there is none to work with.
    std::optional<PileCarpet> current(const DocumentSession& session, const QString& title)
    {
        Result<PileCarpet> carpet = production::pileCarpet(session.document().state());
        if (carpet)
            return std::move(carpet).value();
        if (carpet.error().code == ErrorCode::UnsupportedVersion) {
            m_host.showError(title, engineText(carpet.error().message));
            return std::nullopt;
        }
        const auto answer = QMessageBox::question(m_host.window(), title,
                                                  engineText(carpet.error().message) + u'\n' + Pile::tr("Start again without frames?"));
        return answer == QMessageBox::Yes ? std::optional<PileCarpet>(PileCarpet{}) : std::nullopt;
    }

    void edit()
    {
        finishStroke();
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session)
            return;
        const QString title = Pile::tr("Pile Carpet");
        const QPointer<QObject> guard(this);
        const std::optional<PileCarpet> carpet = current(*session, title);
        if (!carpet || !guard || !session)
            return;
        PileDialog dialog(session->document().snapshot(), *carpet, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !guard || !session || session != m_host.currentSession())
            return;
        if (session->isBusy()) {
            m_host.showStatus(Pile::tr("Wait until the running operation has finished."));
            return;
        }
        if (const Status valid = checkPileCarpet(dialog.carpet()); !valid) {
            m_host.showError(title, engineText(valid.error().message));
            return;
        }
        DocumentState state = session->document().snapshot();
        const auto before = state.extensions;
        production::setPileCarpet(state, dialog.carpet());
        if (state.extensions != before)
            session->document().apply(std::move(state), "Change Pile Carpet");
    }

    void exportFrames()
    {
        finishStroke();
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session)
            return;
        const QString title = Pile::tr("Export Frames and Creel List");
        const QPointer<QObject> guard(this);
        const std::optional<PileCarpet> carpet = current(*session, title);
        if (!carpet || !guard || !session)
            return;
        if (carpet->frames.empty()) {
            QMessageBox::information(m_host.window(), title, Pile::tr("The design has no frames yet. Set them up with “Pile Carpet with Frames” first."));
            return;
        }
        const QString map = Pile::tr("Frame of every tuft, as indexed picture") + u" (*.png)"_s;
        const QString list = Pile::tr("Creel list, as table") + u" (*.csv)"_s;
        const QString base = QFileInfo(session->displayName()).completeBaseName();
        QString filter = map;
        QString path = QFileDialog::getSaveFileName(m_host.window(), title, QDir(m_host.lastDirectory()).filePath(base + u"-frames.png"_s),
                                                    map + u";;"_s + list, &filter);
        if (path.isEmpty() || !guard || !session)
            return;
        // A name with a known ending says what is meant, whatever the list shows.
        const bool isList = path.endsWith(u".csv"_s, Qt::CaseInsensitive) || (filter == list && !path.endsWith(u".png"_s, Qt::CaseInsensitive));
        if (const QString suffix = isList ? u".csv"_s : u".png"_s; !path.endsWith(suffix, Qt::CaseInsensitive)) {
            path += suffix;
            if (QFileInfo::exists(path)
                && QMessageBox::question(m_host.window(), title, Pile::tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                    != QMessageBox::Yes)
                return;
            if (!guard || !session)
                return;
        }
        m_host.rememberDirectory(path);
        const QString name = QFileInfo(path).fileName();
        m_host.fileTasks().runTask(
            Pile::tr("Exporting %1").arg(name), this,
            [design = session->document().snapshot(), carpet = *carpet, path, isList] {
                return isList ? writeCreelList(design, carpet, path) : writeFrameMap(design, carpet, path);
            },
            [this, name](const Status& status) {
                if (status)
                    m_host.showStatus(Pile::tr("Exported %1").arg(name));
                else
                    m_host.showError(Pile::tr("“%1” could not be exported.").arg(name), engineText(status.error().message));
            });
    }

    FeatureHost& m_host;
};

} // namespace

void installPileFeature(FeatureHost& host) { new PileController(host); }

} // namespace loom::ui
