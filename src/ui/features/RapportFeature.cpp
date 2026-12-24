// The Rapport menu and panel: arrangement of the repeats, and tools for seams.

#include "application/Background.h"
#include "ui/features/Features.h"

#include "pattern_fill/RapportOperations.h"
#include "pattern_fill/RepeatFinder.h"
#include "pattern_fill/SeamAnalysis.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Rapport {
    Q_DECLARE_TR_FUNCTIONS(Rapport)
};

struct Arrangement {
    RapportShift mode;
    const char* action;
    QString name;
    QString menuText;
};

QList<Arrangement> arrangements()
{
    return {{RapportShift::None, "rapport.straight", Rapport::tr("Straight"), Rapport::tr("&Straight Repeat")},
            {RapportShift::HalfDrop, "rapport.halfDrop", Rapport::tr("Half-drop"), Rapport::tr("&Half-Drop")},
            {RapportShift::Brick, "rapport.brick", Rapport::tr("Brick"), Rapport::tr("&Brick")},
            {RapportShift::Columns, "rapport.columnOffset", Rapport::tr("Column offset"), Rapport::tr("&Column Offset")},
            {RapportShift::Rows, "rapport.rowOffset", Rapport::tr("Row offset"), Rapport::tr("&Row Offset")}};
}

bool hasOwnShift(RapportShift mode) { return mode == RapportShift::Columns || mode == RapportShift::Rows; }

QString percent(double share) { return QLocale().toString(share * 100.0, 'f', 1) + u" %"_s; }

/// Shows the settings and reports what the user changes.
class RapportPanel final : public QWidget {
public:
    using Edit = std::function<void(RapportSettings&)>;

    explicit RapportPanel(std::function<void(const Edit&)> change) : m_change(std::move(change))
    {
        m_preview = addCheck(Rapport::tr("Show the repeat"), u"rapportPreview"_s, &RapportSettings::preview);
        m_boundaries = addCheck(Rapport::tr("Outline every repeat"), u"rapportBoundaries"_s,
                                &RapportSettings::showBoundaries);
        m_drawAcross = addCheck(Rapport::tr("Draw across the edges"), u"rapportDrawAcross"_s,
                                &RapportSettings::drawAcross);
        m_drawAcross->setToolTip(Rapport::tr("Strokes that leave the design continue on the opposite side."));
        m_mirrorX = addCheck(Rapport::tr("Mirror every other column"), u"rapportMirrorX"_s, &RapportSettings::mirrorX);
        m_mirrorY = addCheck(Rapport::tr("Mirror every other row"), u"rapportMirrorY"_s, &RapportSettings::mirrorY);
        m_repeatsX = addSpin(u"rapportRepeatsX"_s, &RapportSettings::repeatsX);
        m_repeatsY = addSpin(u"rapportRepeatsY"_s, &RapportSettings::repeatsY);
        m_shift = addSpin(u"rapportShift"_s, &RapportSettings::shift);
        for (QSpinBox* box : {m_repeatsX, m_repeatsY})
            box->setRange(1, RapportSettings::kMaxRepeats);
        m_shift->setSuffix(Rapport::tr(" px"));
        m_shift->setKeyboardTracking(false); // one undo step per entered value

        m_mode = new QComboBox;
        m_mode->setObjectName(u"rapportArrangement"_s);
        for (const Arrangement& item : arrangements())
            m_mode->addItem(item.name, static_cast<int>(item.mode));
        connect(m_mode, &QComboBox::activated, this, [this] {
            const auto mode = static_cast<RapportShift>(m_mode->currentData().toInt());
            m_change([mode](RapportSettings& settings) { settings.shiftMode = mode; });
        });

        auto* counts = new QHBoxLayout;
        counts->addWidget(m_repeatsX);
        counts->addWidget(new QLabel(u"×"_s));
        counts->addWidget(m_repeatsY);
        counts->addStretch();
        auto* form = new QFormLayout;
        form->addRow(Rapport::tr("Repeats shown:"), counts);
        form->addRow(Rapport::tr("Arrangement:"), m_mode);
        form->addRow(Rapport::tr("Offset:"), m_shift);
        m_buttons = new QHBoxLayout;
        auto* column = new QVBoxLayout(this);
        column->addWidget(m_preview);
        column->addLayout(form);
        for (QCheckBox* box : {m_mirrorX, m_mirrorY, m_boundaries, m_drawAcross})
            column->addWidget(box);
        column->addLayout(m_buttons);
        column->addStretch();
    }

    void addButton(QAction* action)
    {
        auto* button = new QToolButton;
        button->setDefaultAction(action);
        m_buttons->addWidget(button);
    }

    void showState(const DocumentState* state)
    {
        setEnabled(state != nullptr);
        const RapportSettings settings = state ? state->rapport : RapportSettings{};
        const auto check = [](QCheckBox* box, bool on) {
            const QSignalBlocker blocker(box);
            box->setChecked(on);
        };
        check(m_preview, settings.preview);
        check(m_boundaries, settings.showBoundaries);
        check(m_drawAcross, settings.drawAcross);
        check(m_mirrorX, settings.mirrorX);
        check(m_mirrorY, settings.mirrorY);
        m_mode->setCurrentIndex(m_mode->findData(static_cast<int>(settings.shiftMode)));
        const auto number = [](QSpinBox* box, int value) {
            const QSignalBlocker blocker(box);
            box->setValue(value);
        };
        number(m_repeatsX, settings.repeatsX);
        number(m_repeatsY, settings.repeatsY);
        {
            const QSignalBlocker blocker(m_shift);
            const int limit = !state ? 0
                : settings.shiftMode == RapportShift::Rows ? state->size.width
                                                           : state->size.height;
            // Offsets from files may be larger; they are shown as they are.
            m_shift->setRange(std::min(-limit, settings.shift), std::max(limit, settings.shift));
        }
        number(m_shift, settings.shift);
        m_shift->setEnabled(hasOwnShift(settings.shiftMode));
        for (QWidget* box : {static_cast<QWidget*>(m_repeatsX), static_cast<QWidget*>(m_repeatsY),
                             static_cast<QWidget*>(m_boundaries)})
            box->setEnabled(settings.preview);
    }

    void editShift()
    {
        m_shift->setFocus();
        m_shift->selectAll();
    }

private:
    QCheckBox* addCheck(const QString& text, const QString& name, bool RapportSettings::*field)
    {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        connect(box, &QCheckBox::toggled, this,
                [this, field](bool on) { m_change([field, on](RapportSettings& settings) { settings.*field = on; }); });
        return box;
    }
    QSpinBox* addSpin(const QString& name, int RapportSettings::*field)
    {
        auto* box = new QSpinBox;
        box->setObjectName(name);
        connect(box, &QSpinBox::valueChanged, this, [this, field](int value) {
            m_change([field, value](RapportSettings& settings) { settings.*field = value; });
        });
        return box;
    }

    std::function<void(const Edit&)> m_change;
    QCheckBox* m_preview = nullptr;
    QCheckBox* m_boundaries = nullptr;
    QCheckBox* m_drawAcross = nullptr;
    QCheckBox* m_mirrorX = nullptr;
    QCheckBox* m_mirrorY = nullptr;
    QSpinBox* m_repeatsX = nullptr;
    QSpinBox* m_repeatsY = nullptr;
    QSpinBox* m_shift = nullptr;
    QComboBox* m_mode = nullptr;
    QHBoxLayout* m_buttons = nullptr;
};

/// Lists the places found by checkSeams(). Stays open beside the design.
class SeamDialog final : public QDialog {
public:
    SeamDialog(QWidget* parent, std::function<void(const SeamPlace&)> show, std::function<void()> again)
        : QDialog(parent), m_summary(new QLabel), m_note(new QLabel), m_list(new QTreeWidget)
    {
        setObjectName(u"seamDialog"_s);
        setWindowTitle(Rapport::tr("Seams"));
        m_summary->setObjectName(u"seamSummary"_s);
        m_note->setObjectName(u"seamNote"_s);
        for (QLabel* label : {m_summary, m_note})
            label->setWordWrap(true);
        m_list->setHeaderLabels({Rapport::tr("Seam"), Rapport::tr("Pixels along the seam"), Rapport::tr("Difference")});
        m_list->setRootIsDecorated(false);
        m_list->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
        QPushButton* repeat = buttons->addButton(Rapport::tr("Check Again"), QDialogButtonBox::ActionRole);
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(m_summary);
        layout->addWidget(m_list, 1);
        layout->addWidget(m_note);
        layout->addWidget(buttons);
        resize(440, 360);

        const auto showItem = [this, show = std::move(show)](QTreeWidgetItem* item) {
            const int row = item ? m_list->indexOfTopLevelItem(item) : -1;
            if (row >= 0 && !m_filling)
                show(m_report.places[static_cast<std::size_t>(row)]);
        };
        connect(m_list, &QTreeWidget::itemClicked, this, showItem);
        connect(m_list, &QTreeWidget::itemActivated, this, showItem);
        connect(m_list, &QTreeWidget::currentItemChanged, this, showItem); // arrow keys
        connect(repeat, &QPushButton::clicked, this, again);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    }

    void setReport(SeamReport report)
    {
        m_filling = true; // the list picks a current entry by itself
        m_report = std::move(report);
        m_list->clear();
        for (const SeamPlace& place : m_report.places) {
            auto* item = new QTreeWidgetItem(m_list);
            item->setText(0, place.vertical ? Rapport::tr("Between columns") : Rapport::tr("Between rows"));
            item->setText(1, (place.vertical ? Rapport::tr("Y %1 to %2") : Rapport::tr("X %1 to %2"))
                                 .arg(place.start)
                                 .arg(place.start + place.length - 1));
            item->setText(2, percent(place.difference));
        }
        m_list->setCurrentItem(nullptr);
        m_filling = false;

        QString text = m_report.places.empty()
            ? Rapport::tr("No place on the seams differs more than the design itself.")
            : Rapport::tr("Places where the seams differ more than the design itself, worst first. Click one to see it.");
        text += u"<br><br>"_s
            + Rapport::tr("Average difference between columns: %1 (%2 inside the design)")
                  .arg(percent(m_report.vertical.seam), percent(m_report.vertical.inside))
            + u"<br>"_s
            + Rapport::tr("Average difference between rows: %1 (%2 inside the design)")
                  .arg(percent(m_report.horizontal.seam), percent(m_report.horizontal.inside));
        if (m_report.omitted > 0)
            text += u"<br>"_s + Rapport::tr("Further places not listed: %1").arg(m_report.omitted);
        m_summary->setText(text);
    }
    void setNote(const QString& text) { m_note->setText(text); }

private:
    SeamReport m_report;
    QLabel* m_summary;
    QLabel* m_note;
    QTreeWidget* m_list;
    bool m_filling = false;
};

/// Connects the panel, the menu and the current design. Owned by the window.
class RapportController final : public QObject {
public:
    explicit RapportController(FeatureHost& host) : QObject(host.window()), m_host(host)
    {
        registerRapportOperations(host.operations().registry());
        m_panel = new RapportPanel([this](const RapportPanel::Edit& edit) { change(edit); });
        createMenu();
        m_dock = host.addPanel(u"panel.rapport"_s, Rapport::tr("Rapport"), m_panel, true, u"design"_s);
        host.onSessionChanged(this, [this](DocumentSession*) {
            stopTask();
            delete m_seams;
            refresh();
        });
        host.onDocumentChanged(this, [this](DocumentSession& session, const DocumentChange& changes) {
            if (changes.rapport || changes.canvasSize)
                refresh();
            if (m_seams)
                m_seams->setNote(session.document().stateId() == m_checked
                                     ? QString()
                                     : Rapport::tr("The design has changed since the check."));
        });
    }
    ~RapportController() override { stopTask(); }

private:
    QAction* addToggle(const QString& id, const QString& text, bool RapportSettings::*field,
                       const QList<QKeySequence>& shortcuts = {}, const QString& icon = {})
    {
        QAction* action = m_host.addAction(MenuId::Rapport, id, text, [this, field] {
            change([field](RapportSettings& settings) { settings.*field = !(settings.*field); });
        }, shortcuts, icon);
        action->setCheckable(true);
        m_toggles.append({action, field});
        return action;
    }

    void createMenu()
    {
        QMenu* menu = m_host.menu(MenuId::Rapport);
        addToggle(u"rapport.preview"_s, Rapport::tr("Show &Repeat"), &RapportSettings::preview,
                  {QKeySequence(Qt::CTRL | Qt::Key_R)}, u"repeat"_s);
        addToggle(u"rapport.boundaries"_s, Rapport::tr("&Outline Every Repeat"), &RapportSettings::showBoundaries);
        addToggle(u"rapport.drawAcross"_s, Rapport::tr("&Draw Across the Edges"), &RapportSettings::drawAcross);
        menu->addSeparator();
        auto* group = new QActionGroup(this);
        for (const Arrangement& item : arrangements()) {
            QAction* action = m_host.addAction(MenuId::Rapport, QLatin1StringView(item.action), item.menuText,
                                               [this, mode = item.mode] {
                                                   change([mode](RapportSettings& s) { s.shiftMode = mode; });
                                                   if (hasOwnShift(mode)) {
                                                       m_dock->show();
                                                       m_dock->raise();
                                                       m_panel->editShift();
                                                   }
                                               });
            action->setCheckable(true);
            group->addAction(action);
            m_modes.append({action, item.mode});
        }
        menu->addSeparator();
        addToggle(u"rapport.mirrorColumns"_s, Rapport::tr("Mirror Every Other Column"), &RapportSettings::mirrorX);
        addToggle(u"rapport.mirrorRows"_s, Rapport::tr("Mirror Every Other Row"), &RapportSettings::mirrorY);
        menu->addSeparator();
        QAction* check
            = m_host.addAction(MenuId::Rapport, u"rapport.checkSeams"_s, Rapport::tr("Check Seams"), [this] { checkSeamsNow(); });
        QAction* centre = m_host.addOperationAction(MenuId::Rapport, kSeamsToCentreOperation);
        m_host.addOperationAction(MenuId::Rapport, kSeamsToEdgesOperation);
        m_host.addOperationAction(MenuId::Rapport, kOffsetOperation);
        m_host.addOperationAction(MenuId::Rapport, kMatchEdgesOperation);
        menu->addSeparator();
        m_host.addOperationAction(MenuId::Rapport, kTileDesignOperation);
        m_host.addAction(MenuId::Rapport, u"rapport.findRepeat"_s, Rapport::tr("Find Smallest Repeat"),
                         [this] { findRepeat(); });
        m_panel->addButton(check);
        m_panel->addButton(centre);
    }

    void change(const RapportPanel::Edit& edit)
    {
        DocumentSession* session = m_host.currentSession();
        if (!session)
            return;
        Document& document = session->document();
        RapportSettings settings = document.state().rapport;
        edit(settings);
        if (session->isBusy() && settings.withViewOf(document.state().rapport) != document.state().rapport) {
            // The running operation would lose its result.
            m_host.showStatus(Rapport::tr("Wait until the running operation has finished."));
        } else if (settings != document.state().rapport) {
            if (CanvasViewport* viewport = m_host.currentViewport())
                viewport->finishInteraction(); // an open stroke blocks every change
            document.setRapport(settings);
        }
        refresh(); // also puts back a refused value
    }

    void refresh()
    {
        const DocumentSession* session = m_host.currentSession();
        const DocumentState* state = session ? &session->document().state() : nullptr;
        const RapportSettings settings = state ? state->rapport : RapportSettings{};
        m_panel->showState(state);
        for (const auto& [action, field] : std::as_const(m_toggles))
            action->setChecked(state && settings.*field);
        for (const auto& [action, mode] : std::as_const(m_modes))
            action->setChecked(settings.shiftMode == mode);
    }

    void stopTask()
    {
        if (m_task)
            *m_task = true;
        m_task.reset();
    }

    /// Runs `work` on a snapshot of the design. `done` is called on this thread
    /// unless another task is started or another design is shown first.
    template <typename T>
    void start(Result<T> (*work)(const DocumentState&, const OperationContext&),
               std::function<void(DocumentSession&, UndoStack::StateId, T)> done)
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session)
            return;
        if (CanvasViewport* viewport = m_host.currentViewport())
            viewport->finishInteraction();
        stopTask();
        const auto cancelled = m_task = std::make_shared<std::atomic<bool>>(false);
        const UndoStack::StateId before = session->document().stateId();
        auto guarded = [work, cancelled, state = session->document().snapshot()]() -> Result<T> {
            OperationContext context;
            context.cancelled = [cancelled] { return cancelled->load(); };
            try {
                return work(state, context);
            } catch (const std::bad_alloc&) {
                return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
            }
        };
        runInBackground(QThreadPool::globalInstance(), this, std::move(guarded),
                        [this, cancelled, session, before, done = std::move(done)](Result<T> result) {
            if (*cancelled || !session)
                return;
            m_task.reset();
            if (result)
                done(*session, before, std::move(result).value());
            else
                m_host.showError(Rapport::tr("The repeat could not be examined."), engineText(result.error().message));
        });
    }

    void checkSeamsNow()
    {
        start<SeamReport>(&checkSeams, [this](DocumentSession& session, UndoStack::StateId checked, SeamReport report) {
            if (!m_seams) {
                m_seams = new SeamDialog(m_host.window(), [this](const SeamPlace& place) { showPlace(place); },
                                         [this] { checkSeamsNow(); });
                m_seams->setAttribute(Qt::WA_DeleteOnClose);
            }
            m_checked = checked;
            m_seams->setReport(std::move(report));
            m_seams->setNote(session.document().stateId() == checked
                                 ? QString()
                                 : Rapport::tr("The design has changed since the check."));
            m_seams->show();
            m_seams->raise();
        });
    }

    void showPlace(const SeamPlace& place)
    {
        // Both sides of the seam are visible only with the repeat around it.
        change([](RapportSettings& settings) {
            settings.preview = true;
            settings.repeatsX = std::max(settings.repeatsX, 3);
            settings.repeatsY = std::max(settings.repeatsY, 3);
        });
        if (CanvasViewport* viewport = m_host.currentViewport()) {
            if (viewport->view().zoom() < 1.0)
                viewport->setZoom(1.0);
            viewport->centreOn({place.worst.x + (place.vertical ? 0.0 : 0.5), place.worst.y + (place.vertical ? 0.5 : 0.0)});
        }
    }

    void findRepeat()
    {
        m_host.showStatus(Rapport::tr("Looking for a smaller repeat…"));
        start<SmallestRepeat>(&findSmallestRepeat, [this](DocumentSession& session, UndoStack::StateId, SmallestRepeat found) {
            if (found.size == session.document().size()) {
                m_host.showStatus(Rapport::tr("The design contains no smaller repeat."));
                return;
            }
            m_host.showStatus({});
            const QString size = Rapport::tr("%1 × %2 px").arg(found.size.width).arg(found.size.height);
            auto* box = new QMessageBox(QMessageBox::Question, Rapport::tr("Smallest Repeat"),
                                        found.arrangement == RapportShift::HalfDrop
                                            ? Rapport::tr("The design repeats every %1 in a half-drop.").arg(size)
                                            : Rapport::tr("The design repeats every %1.").arg(size),
                                        QMessageBox::NoButton, m_host.window());
            box->setInformativeText(
                found.keepsLook ? Rapport::tr("Cropping to one repeat does not change how the fabric looks.")
                                : Rapport::tr("Cropping changes how the fabric looks: the design does not end at a whole "
                                              "repeat, or its arrangement is mirrored or offset. The result is a "
                                              "straight repeat."));
            QPushButton* crop = box->addButton(Rapport::tr("Crop"), QMessageBox::AcceptRole);
            box->addButton(QMessageBox::Cancel);
            box->setDefaultButton(crop);
            box->setAttribute(Qt::WA_DeleteOnClose);
            connect(crop, &QPushButton::clicked, this, [this, target = QPointer(&session)] {
                if (target && target == m_host.currentSession())
                    m_host.runOperation(kCropToRepeatOperation, {});
            });
            box->open();
        });
    }

    FeatureHost& m_host;
    RapportPanel* m_panel = nullptr;
    QDockWidget* m_dock = nullptr;
    QList<std::pair<QAction*, bool RapportSettings::*>> m_toggles;
    QList<std::pair<QAction*, RapportShift>> m_modes;
    std::shared_ptr<std::atomic<bool>> m_task; ///< set to true to cancel
    QPointer<SeamDialog> m_seams;
    UndoStack::StateId m_checked = 0;
};

} // namespace

void installRapportFeature(FeatureHost& host) { new RapportController(host); }

} // namespace loom::ui
