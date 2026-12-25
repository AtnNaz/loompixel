#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"

#include <QAbstractListModel>
#include <QGuiApplication>
#include <QListView>
#include <QPalette>
#include <QPointer>

#include <cstddef>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QString text(const char* source) { return QCoreApplication::translate("History", source); }

/// The steps of a document, oldest first, below the state before all of them. Reads the
/// document only for the rows that are shown: a design may have thousands of strokes.
class HistoryModel final : public QAbstractListModel {
public:
    using QAbstractListModel::QAbstractListModel;

    void setSession(DocumentSession* session)
    {
        beginResetModel();
        m_session = session;
        endResetModel();
    }
    [[nodiscard]] const UndoStack* history() const { return m_session ? &m_session->document().history() : nullptr; }

    int rowCount(const QModelIndex& parent = {}) const override
    {
        return parent.isValid() || !history() ? 0 : static_cast<int>(history()->count()) + 1;
    }
    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!history() || !index.isValid() || index.row() >= rowCount())
            return {};
        const auto position = static_cast<std::size_t>(index.row());
        const bool isSaved = !m_session->filePath().isEmpty() && history()->stateAt(position) == m_session->document().savedState();
        switch (role) {
        case Qt::DisplayRole: {
            const QString name = position == 0 ? text("Beginning") : engineText(history()->name(position - 1));
            return isSaved ? text("%1 (saved)").arg(name) : name;
        }
        case Qt::ForegroundRole: // undone, and lost with the next change
            return position > history()->position() ? QVariant(QGuiApplication::palette().brush(QPalette::Disabled, QPalette::Text)) : QVariant();
        default: return {};
        }
    }

private:
    QPointer<DocumentSession> m_session;
};

} // namespace

void installHistoryFeature(FeatureHost& host)
{
    auto* view = new QListView;
    view->setObjectName(u"historyList"_s);
    view->setUniformItemSizes(true);
    view->setToolTip(text("Click a step to go back or forward to it."));
    auto* model = new HistoryModel(view);
    view->setModel(model);
    const auto showPosition = [view, model] {
        if (!model->history())
            return;
        const QModelIndex now = model->index(static_cast<int>(model->history()->position()));
        view->setCurrentIndex(now);
        view->scrollTo(now);
    };
    host.onSessionChanged(view, [model, showPosition](DocumentSession* session) {
        model->setSession(session);
        showPosition();
    });
    host.onDocumentChanged(view, [model, showPosition](DocumentSession& session, const DocumentChange& change) {
        if (!change.history)
            return;
        model->setSession(&session);
        showPosition();
    });
    // Clicks and Return; the arrow keys only look around.
    const auto go = [&host, showPosition](const QModelIndex& index) {
        DocumentSession* session = host.currentSession();
        if (!session)
            return;
        Document& document = session->document();
        const UndoStack& history = document.history();
        const auto position = static_cast<std::size_t>(index.row());
        if (position > history.count())
            return;
        // What a tool has not finished yet becomes a step of its own. That may drop the
        // oldest steps, so the state is what counts and not its number. It would also
        // end all steps that can be redone, so on the way to one of them it is given up.
        const UndoStack::StateId wanted = history.stateAt(position);
        if (position > history.position())
            host.currentViewport()->cancelInteraction();
        else
            host.currentViewport()->finishInteraction();
        std::size_t target = 0;
        while (target <= history.count() && history.stateAt(target) != wanted)
            ++target;
        if (!document.goToStep(target))
            showPosition(); // refused while an operation is running
    };
    QObject::connect(view, &QListView::clicked, view, go);
    QObject::connect(view, &QListView::activated, view, go);
    host.addPanel(u"panel.history"_s, text("History"), view, false, u"design"_s);
}

} // namespace loom::ui
