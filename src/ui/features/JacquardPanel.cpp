#include "ui/features/JacquardPanel.h"

#include "textile/PlanCheck.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/GeneratedNames.h"
#include "ui/FeatureHost.h"
#include "ui/features/CompoundDialog.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/ThreadSystemsEdit.h"

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kColorRole = Qt::UserRole; ///< hex value; empty for the ground
constexpr int kWeaveRole = Qt::UserRole + 1;
constexpr std::size_t kMaxListedColors = 256;

QString hexOf(Rgba8 color) { return QString::fromStdString(toHex(color)); }

QIcon swatch(Rgba8 color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(toQColor(color));
    return pixmap;
}

/// Narrow enough for a panel, however long its entries are.
QComboBox* panelBox(const QString& name)
{
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(12);
    return box;
}

QLabel* note(const QString& name)
{
    auto* label = new QLabel;
    label->setObjectName(name);
    label->setWordWrap(true);
    return label;
}

} // namespace

// --------------------------------------------------------- ThreadSequenceEdit

ThreadSequenceEdit::ThreadSequenceEdit(EditorState& editor, const QString& purpose, QWidget* parent)
    : QWidget(parent), m_editor(editor), m_list(new QListWidget), m_count(new QSpinBox),
      m_remove(new QPushButton(tr("Remove")))
{
    m_list->setAccessibleName(purpose);
    m_list->setFixedHeight(76);
    m_count->setRange(1, kMaxCanvasDimension);
    m_count->setKeyboardTracking(false);
    m_count->setToolTip(tr("Neighbouring threads of the selected colour"));
    auto* add = new QPushButton(tr("Add"));
    add->setObjectName(u"add"_s);
    add->setToolTip(tr("Add a thread in the drawing colour"));
    auto* recolor = new QPushButton(tr("Set Colour"));
    recolor->setObjectName(u"recolor"_s);
    recolor->setToolTip(tr("Give the selected threads the drawing colour"));
    m_remove->setObjectName(u"remove"_s);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_count);
    buttons->addWidget(recolor);
    buttons->addWidget(add);
    buttons->addWidget(m_remove);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_list);
    layout->addLayout(buttons);

    const auto drawingColor = [this] {
        Rgba8 color = m_editor.color();
        color.a = 255; // yarn is not transparent
        return color;
    };
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        const QSignalBlocker blocker(m_count);
        if (row >= 0)
            m_count->setValue(m_sequence[static_cast<std::size_t>(row)].count);
    });
    connect(m_count, &QSpinBox::valueChanged, this, [this](int value) {
        const int row = m_list->currentRow();
        if (row < 0)
            return;
        std::vector<ThreadGroup> next = m_sequence;
        next[static_cast<std::size_t>(row)].count = value;
        edit(std::move(next), row);
    });
    connect(recolor, &QPushButton::clicked, this, [this, drawingColor] {
        const int row = m_list->currentRow();
        if (row < 0)
            return;
        std::vector<ThreadGroup> next = m_sequence;
        next[static_cast<std::size_t>(row)].color = drawingColor();
        edit(std::move(next), row);
    });
    connect(add, &QPushButton::clicked, this, [this, drawingColor] {
        std::vector<ThreadGroup> next = m_sequence;
        const int row = m_list->currentRow() + 1;
        next.insert(next.begin() + row, ThreadGroup{drawingColor(), 1});
        edit(std::move(next), row);
    });
    connect(m_remove, &QPushButton::clicked, this, [this] {
        const int row = m_list->currentRow();
        if (row < 0 || m_sequence.size() < 2)
            return;
        std::vector<ThreadGroup> next = m_sequence;
        next.erase(next.begin() + row);
        const int selected = std::min(row, static_cast<int>(next.size()) - 1); // before `next` is moved away
        edit(std::move(next), selected);
    });
}

void ThreadSequenceEdit::edit(std::vector<ThreadGroup> sequence, int row)
{
    m_sequence = std::move(sequence);
    showSequence(row);
    Q_EMIT changed();
}

void ThreadSequenceEdit::setSequence(const std::vector<ThreadGroup>& sequence)
{
    if (sequence == m_sequence)
        return;
    m_sequence = sequence;
    showSequence(std::clamp(m_list->currentRow(), 0, static_cast<int>(sequence.size()) - 1));
}

void ThreadSequenceEdit::showSequence(int row)
{
    const QSignalBlocker listBlocker(m_list);
    const QSignalBlocker countBlocker(m_count);
    m_list->clear();
    // A sequence taken from a design can be as long as the design.
    constexpr std::size_t kMaxListed = 500;
    for (std::size_t i = 0; i < std::min(m_sequence.size(), kMaxListed); ++i) {
        const ThreadGroup& group = m_sequence[i];
        new QListWidgetItem(swatch(group.color), tr("%1 × %2").arg(group.count).arg(hexOf(group.color)), m_list);
    }
    if (m_sequence.size() > kMaxListed) {
        auto* more = new QListWidgetItem(tr("… and %1 more groups").arg(m_sequence.size() - kMaxListed), m_list);
        more->setFlags(Qt::NoItemFlags);
    }
    row = std::min(row, static_cast<int>(kMaxListed) - 1);
    m_list->setCurrentRow(row);
    m_count->setValue(m_sequence[static_cast<std::size_t>(row)].count);
    m_remove->setEnabled(m_sequence.size() > 1);
}

// -------------------------------------------------------------- JacquardPanel

JacquardPanel::JacquardPanel(TextileWorkspace& workspace, QWidget* parent)
    : QWidget(parent), m_workspace(workspace), m_problem(note(u"jacquardProblem"_s)),
      m_reset(new QPushButton(tr("Reset Weaving Data"))), m_pages(new QTabWidget), m_count(this)
{
    m_reset->setObjectName(u"jacquardReset"_s);
    m_reset->setToolTip(tr("Removes the data that cannot be read from the design. This can be undone."));
    m_pages->setObjectName(u"jacquardPages"_s);
    m_pages->setUsesScrollButtons(true);
    m_pages->addTab(createClothPage(), tr("Cloth"));
    m_pages->addTab(createWeavesPage(), tr("Weaves"));
    m_pages->addTab(createMachinePage(), tr("Machine"));
    m_pages->addTab(createCheckPage(), tr("Check"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_problem);
    layout->addWidget(m_reset);
    layout->addWidget(m_pages, 1);

    connect(m_reset, &QPushButton::clicked, &workspace, &TextileWorkspace::reset);
    connect(&workspace, &TextileWorkspace::dataChanged, this, &JacquardPanel::showData);
    connect(&workspace, &TextileWorkspace::libraryChanged, this, [this] {
        showMachines();
        fillWeaveBox(*m_weave, m_workspace);
        showColors();
    });
    connect(&workspace, &TextileWorkspace::jobChanged, this, &JacquardPanel::showJob);

    // Drawing goes on in quick strokes; count when there is a pause.
    m_countDelay.setSingleShot(true);
    m_countDelay.setInterval(250);
    connect(&m_countDelay, &QTimer::timeout, this, &JacquardPanel::countColors);
    connect(m_pages, &QTabWidget::currentChanged, this, &JacquardPanel::countColors);
    workspace.host().onSessionChanged(this, [this](DocumentSession*) {
        m_count.cancel();
        m_counts = {};
        m_countStale = true;
        showData();
        countColors();
    });
    workspace.host().onDocumentChanged(this, [this](DocumentSession&, const DocumentChange& change) {
        if (!change.pixels.isEmpty() || change.canvasSize || change.layers)
            m_countStale = true;
        if (m_countStale) // also at the end of a stroke, which stopped an earlier attempt
            m_countDelay.start();
        if (change.canvasSize)
            showData();
    });
    showMachines();
    showJob();
}

void JacquardPanel::showPage(Page page) { m_pages->setCurrentIndex(page); }

void JacquardPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    countColors();
}

void JacquardPanel::bindInteger(QSpinBox* box, const char* undoName, std::function<int&(TextileData&)> field)
{
    box->setKeyboardTracking(false); // one undo step per entered value
    connect(box, &QSpinBox::valueChanged, this, [this, undoName, field](int value) {
        if (!m_loading)
            m_workspace.change(undoName, [&](TextileData& data) { field(data) = value; });
    });
    m_loaders.push_back([box, field](TextileData& data) { box->setValue(field(data)); });
}

void JacquardPanel::bindReal(QDoubleSpinBox* box, const char* undoName, std::function<double&(TextileData&)> field)
{
    box->setKeyboardTracking(false);
    connect(box, &QDoubleSpinBox::valueChanged, this, [this, undoName, field](double value) {
        if (!m_loading)
            m_workspace.change(undoName, [&](TextileData& data) { field(data) = value; });
    });
    m_loaders.push_back([box, field](TextileData& data) { box->setValue(field(data)); });
}

QWidget* JacquardPanel::createClothPage()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout;
    const auto density = [&](const QString& name, const QString& label, double TextileData::*field) {
        auto* box = new QDoubleSpinBox;
        box->setObjectName(name);
        box->setDecimals(2);
        box->setRange(0.01, TextileData::kMaxDensity);
        bindReal(box, "Change Density", [field](TextileData& data) -> double& { return data.*field; });
        form->addRow(label, box);
    };
    const auto integer = [&](const QString& name, int minimum, int maximum, const char* undoName, int TextileData::*field) {
        auto* box = new QSpinBox;
        box->setObjectName(name);
        box->setRange(minimum, maximum);
        bindInteger(box, undoName, [field](TextileData& data) -> int& { return data.*field; });
        return box;
    };
    density(u"jacquardEndsPerCm"_s, tr("Ends per cm:"), &TextileData::endsPerCm);
    density(u"jacquardPicksPerCm"_s, tr("Picks per cm:"), &TextileData::picksPerCm);
    QSpinBox* endsPerPixel
        = integer(u"jacquardEndsPerPixel"_s, 1, TextileData::kMaxFactor, "Change Threads per Pixel", &TextileData::endsPerPixel);
    QSpinBox* picksPerPixel
        = integer(u"jacquardPicksPerPixel"_s, 1, TextileData::kMaxFactor, "Change Threads per Pixel", &TextileData::picksPerPixel);
    const QString rounds = tr("With several systems: how often their order repeats within one pixel");
    endsPerPixel->setToolTip(rounds);
    picksPerPixel->setToolTip(rounds);
    form->addRow(tr("Ends per pixel:"), endsPerPixel);
    form->addRow(tr("Picks per pixel:"), picksPerPixel);
    QSpinBox* hooks = integer(u"jacquardHooks"_s, 0, TextileData::kMaxHooks, "Change Hooks", &TextileData::hooks);
    hooks->setSpecialValueText(tr("one per end"));
    hooks->setToolTip(tr("Hooks that the harness uses for one repeat of the design"));
    form->addRow(tr("Hooks per repeat:"), hooks);
    form->addRow(tr("Repeats across:"),
                 integer(u"jacquardRepeatsAcross"_s, 1, TextileData::kMaxRepeatsAcross, "Change Repeats", &TextileData::repeatsAcross));

    m_repeat = note(u"jacquardRepeat"_s);
    m_warp = new ThreadSystemsEdit(m_workspace, true);
    m_weft = new ThreadSystemsEdit(m_workspace, false);
    auto* layout = new QVBoxLayout(page);
    layout->addLayout(form);
    layout->addWidget(m_repeat);
    layout->addWidget(m_warp);
    layout->addWidget(m_weft);
    layout->addStretch();
    return page;
}

QWidget* JacquardPanel::createWeavesPage()
{
    auto* page = new QWidget;
    m_origin = panelBox(u"jacquardOrigin"_s);
    m_origin->addItem(tr("Runs on over the cloth"), static_cast<int>(WeaveOrigin::Cloth));
    m_origin->addItem(tr("Begins anew in every area"), static_cast<int>(WeaveOrigin::Area));
    m_origin->setToolTip(tr("Running on keeps equal weaves in step between areas. Beginning anew gives every area of one "
                            "colour the same corner."));
    connect(m_origin, &QComboBox::activated, this, [this] {
        const auto origin = static_cast<WeaveOrigin>(m_origin->currentData().toInt());
        m_workspace.change("Change Weave Origin", [origin](TextileData& data) { data.origin = origin; });
    });
    m_colors = new QTreeWidget;
    m_colors->setObjectName(u"jacquardColors"_s);
    m_colors->setHeaderLabels({tr("Colour"), tr("Share"), tr("Weave")});
    m_colors->setRootIsDecorated(false);
    m_colors->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_colors->setMinimumHeight(160);
    m_colors->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_colors->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_colorNote = note(u"jacquardColorNote"_s);
    m_weave = panelBox(u"jacquardWeave"_s);
    m_weave->setToolTip(tr("Gives the selected colours this weave"));
    auto* clear = new QPushButton(tr("Use Ground Weave"));
    clear->setObjectName(u"jacquardClear"_s);
    clear->setToolTip(tr("Removes the weave of the selected colours. They are woven like the ground."));
    auto* edit = new QPushButton(tr("Edit Weave"));
    edit->setObjectName(u"jacquardEditWeave"_s);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(clear);
    buttons->addWidget(edit);
    auto* compound = new QToolButton;
    compound->setObjectName(u"compoundMenu"_s);
    compound->setText(tr("Compound Weave"));
    compound->setToolTip(tr("Weaves for a cloth with several warp or weft systems"));
    compound->setPopupMode(QToolButton::InstantPopup);
    compound->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* menu = new QMenu(compound);
    const auto command = [&](const QString& name, const QString& text, auto handler) {
        QAction* action = menu->addAction(text, this, handler);
        action->setObjectName(name);
        return action;
    };
    command(u"compoundNew"_s, tr("New…"), [this] { newCompound(); });
    QAction* split = command(u"compoundSplit"_s, tr("From the Selected Weave…"), [this] { splitWeave(); });
    split->setToolTip(tr("Takes a draft of all threads apart into base weaves"));
    QAction* change = command(u"compoundEdit"_s, tr("Edit…"), [this] { editWeave(selectedWeave()); });
    QAction* remove = command(u"compoundDelete"_s, tr("Delete"), [this] { deleteCompound(); });
    connect(menu, &QMenu::aboutToShow, this, [this, split, change, remove] {
        const TextileData& data = m_workspace.data();
        const std::string id = selectedWeave();
        split->setEnabled(data.isLayered() && data.findWeave(id));
        change->setEnabled(data.findCompound(id));
        remove->setEnabled(data.findCompound(id));
    });
    compound->setMenu(menu);
    auto* form = new QFormLayout;
    form->addRow(tr("The weave:"), m_origin);
    auto* assign = new QFormLayout;
    assign->addRow(tr("Weave of the selection:"), m_weave);
    auto* layout = new QVBoxLayout(page);
    layout->addLayout(form);
    layout->addWidget(m_colors, 1);
    layout->addWidget(m_colorNote);
    layout->addLayout(assign);
    layout->addLayout(buttons);
    layout->addWidget(compound);

    const auto selectionChanged = [this, clear, edit] {
        const QList<QTreeWidgetItem*> items = m_colors->selectedItems();
        m_weave->setEnabled(!items.isEmpty());
        edit->setEnabled(items.size() == 1);
        clear->setEnabled(std::any_of(items.begin(), items.end(), [](const QTreeWidgetItem* item) {
            return !item->data(0, kColorRole).toString().isEmpty() && !item->data(0, kWeaveRole).toString().isEmpty();
        }));
        QString shown = items.isEmpty() ? QString() : items.front()->data(0, kWeaveRole).toString();
        for (const QTreeWidgetItem* item : items) {
            if (item->data(0, kWeaveRole).toString() != shown)
                shown.clear();
        }
        selectWeave(*m_weave, shown.toStdString());
    };
    connect(m_colors, &QTreeWidget::itemSelectionChanged, this, selectionChanged);
    selectionChanged();
    connect(m_weave, &QComboBox::activated, this, &JacquardPanel::assignSelected);
    connect(clear, &QPushButton::clicked, this, [this] {
        m_workspace.change("Remove Weave from Colour", [this](TextileData& data) {
            for (const QTreeWidgetItem* item : m_colors->selectedItems()) {
                if (const auto color = colorFromHex(item->data(0, kColorRole).toString().toStdString()))
                    data.assign(*color, {});
            }
        });
    });
    const auto editSelected = [this] {
        if (!m_colors->selectedItems().isEmpty())
            editWeave(selectedWeave());
    };
    connect(edit, &QPushButton::clicked, this, editSelected);
    connect(m_colors, &QTreeWidget::itemDoubleClicked, this, editSelected);
    return page;
}

QWidget* JacquardPanel::createMachinePage()
{
    auto* page = new QWidget;
    m_machines = panelBox(u"machineList"_s);
    m_machineName = new QLineEdit;
    m_machineName->setObjectName(u"machineName"_s);
    m_machineName->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    m_machineName->setPlaceholderText(tr("Name of the machine"));
    m_saveMachine = new QPushButton(tr("Save Profile"));
    m_saveMachine->setObjectName(u"machineSave"_s);
    m_deleteMachine = new QPushButton(tr("Delete Profile"));
    m_deleteMachine->setObjectName(u"machineDelete"_s);
    connect(m_machineName, &QLineEdit::editingFinished, this, [this] {
        const std::string name = boundedName(m_machineName->text()).toStdString();
        m_workspace.change("Change Machine Profile", [&](TextileData& data) { data.machine.name = name; });
    });
    connect(m_machines, &QComboBox::activated, this, [this](int index) {
        // The first entry only asks to choose.
        const auto& machines = m_workspace.libraryMachines();
        if (index >= 1 && index <= machines.size())
            m_workspace.change("Choose Machine Profile",
                               [&](TextileData& data) { data.machine = machines[index - 1].profile; });
    });
    connect(m_saveMachine, &QPushButton::clicked, this, &JacquardPanel::saveMachine);
    connect(m_deleteMachine, &QPushButton::clicked, this, &JacquardPanel::deleteMachine);

    auto* form = new QFormLayout;
    form->addRow(tr("Saved profiles:"), m_machines);
    form->addRow(tr("Name:"), m_machineName);
    const auto integer = [&](const QString& name, const QString& label, int MachineProfile::*field) {
        auto* box = new QSpinBox;
        box->setObjectName(name);
        box->setRange(0, TextileData::kMaxHooks);
        box->setSpecialValueText(tr("not checked"));
        if (field == &MachineProfile::maxWarpFloatBack || field == &MachineProfile::maxWeftFloatBack)
            box->setSpecialValueText(tr("as on the face"));
        bindInteger(box, "Change Machine Profile", [field](TextileData& data) -> int& { return data.machine.*field; });
        form->addRow(label, box);
    };
    const auto real = [&](const QString& name, const QString& label, double MachineProfile::*field, double maximum) {
        auto* box = new QDoubleSpinBox;
        box->setObjectName(name);
        box->setDecimals(2);
        box->setRange(0.0, maximum);
        box->setSpecialValueText(tr("not checked"));
        bindReal(box, "Change Machine Profile", [field](TextileData& data) -> double& { return data.machine.*field; });
        form->addRow(label, box);
    };
    integer(u"machineHooks"_s, tr("Hooks:"), &MachineProfile::hooks);
    integer(u"machineRepeats"_s, tr("Repeats across:"), &MachineProfile::repeatsAcross);
    real(u"machineWidth"_s, tr("Working width in cm:"), &MachineProfile::workingWidthCm, 10000.0);
    integer(u"machineWarpFloat"_s, tr("Longest warp float:"), &MachineProfile::maxWarpFloat);
    integer(u"machineWeftFloat"_s, tr("Longest weft float:"), &MachineProfile::maxWeftFloat);
    integer(u"machineWarpFloatBack"_s, tr("Longest warp float on the back:"), &MachineProfile::maxWarpFloatBack);
    integer(u"machineWeftFloatBack"_s, tr("Longest weft float on the back:"), &MachineProfile::maxWeftFloatBack);
    integer(u"machineWarpColors"_s, tr("Warp colours:"), &MachineProfile::maxWarpColors);
    integer(u"machineWeftColors"_s, tr("Weft colours (selectors):"), &MachineProfile::maxWeftColors);
    real(u"machineMinEnds"_s, tr("Fewest ends per cm:"), &MachineProfile::minEndsPerCm, TextileData::kMaxDensity);
    real(u"machineMaxEnds"_s, tr("Most ends per cm:"), &MachineProfile::maxEndsPerCm, TextileData::kMaxDensity);
    real(u"machineMinPicks"_s, tr("Fewest picks per cm:"), &MachineProfile::minPicksPerCm, TextileData::kMaxDensity);
    real(u"machineMaxPicks"_s, tr("Most picks per cm:"), &MachineProfile::maxPicksPerCm, TextileData::kMaxDensity);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_saveMachine);
    buttons->addWidget(m_deleteMachine);
    auto* explanation = new QLabel(tr("Enter the limits of your own machine. LoomPixel knows no machine by itself."));
    explanation->setWordWrap(true);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(explanation);
    layout->addLayout(form);
    layout->addLayout(buttons);
    layout->addStretch();
    return page;
}

QWidget* JacquardPanel::createCheckPage()
{
    auto* page = new QWidget;
    m_checkButtons = new QWidget;
    auto* buttons = new QGridLayout(m_checkButtons);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(3);
    m_checkNote = note(u"jacquardCheckNote"_s);
    m_findings = new QTreeWidget;
    m_findings->setObjectName(u"jacquardFindings"_s);
    m_findings->setHeaderHidden(true);
    m_findings->setRootIsDecorated(false);
    m_findings->header()->setStretchLastSection(false); // long texts can be scrolled
    m_findings->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_findings->setMinimumHeight(120);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(m_checkButtons);
    layout->addWidget(m_checkNote);
    layout->addWidget(m_findings, 1);
    const auto activate = [this](QTreeWidgetItem* item) {
        const int row = item && m_shown ? m_findings->indexOfTopLevelItem(item) : -1;
        if (row < 0)
            return;
        if (const std::optional<Rect> place = m_shown->findings[static_cast<std::size_t>(row)].place)
            Q_EMIT findingActivated(*place);
    };
    connect(m_findings, &QTreeWidget::itemClicked, this, activate);
    connect(m_findings, &QTreeWidget::itemActivated, this, activate);
    return page;
}

void JacquardPanel::addCheckAction(QAction* action)
{
    auto* button = new QToolButton;
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // Two in a row leave more room for the findings; long names keep their size.
    auto* grid = static_cast<QGridLayout*>(m_checkButtons->layout());
    grid->addWidget(button, grid->count() / 2, grid->count() % 2);
}

// ----------------------------------------------------------------------- data

void JacquardPanel::showData()
{
    const QString problem = m_workspace.problem();
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_reset->setVisible(!problem.isEmpty());
    m_pages->setEnabled(m_workspace.isUsable());

    TextileData data = m_workspace.data();
    m_loading = true;
    for (const auto& load : m_loaders)
        load(data);
    m_loading = false;
    m_warp->showData();
    m_weft->showData();
    m_origin->setCurrentIndex(m_origin->findData(static_cast<int>(data.origin)));
    m_machineName->setText(QString::fromStdString(data.machine.name));
    m_saveMachine->setEnabled(!data.machine.name.empty());
    m_repeat->clear();
    if (const DocumentSession* session = m_workspace.session()) {
        const int ends = session->document().size().width * data.threadsPerPixelX();
        const int picks = session->document().size().height * data.threadsPerPixelY();
        const QLocale locale;
        m_repeat->setText(tr("One repeat: %1 ends × %2 picks, %3 × %4 cm.")
                              .arg(ends)
                              .arg(picks)
                              .arg(locale.toString(ends / data.endsPerCm, 'f', 2), locale.toString(picks / data.picksPerCm, 'f', 2)));
    }
    fillWeaveBox(*m_weave, m_workspace);
    showColors();
}

void JacquardPanel::showMachines()
{
    const QSignalBlocker blocker(m_machines);
    m_machines->clear();
    m_machines->addItem(m_workspace.libraryMachines().isEmpty() ? tr("None saved yet") : tr("Choose…"));
    for (const LibraryMachine& item : m_workspace.libraryMachines())
        m_machines->addItem(QString::fromStdString(item.profile.name), item.file);
    m_deleteMachine->setEnabled(!m_workspace.libraryMachines().isEmpty());
}

void JacquardPanel::saveMachine()
{
    LibraryMachine entry{{}, m_workspace.data().machine};
    if (entry.profile.name.empty())
        return;
    for (const LibraryMachine& item : m_workspace.libraryMachines()) {
        if (item.profile.name == entry.profile.name)
            entry.file = item.file;
    }
    const QPointer<JacquardPanel> guard(this);
    if (!entry.file.isEmpty()
        && QMessageBox::question(this, tr("Save Machine Profile"),
                                 tr("“%1” already exists. Replace it?").arg(QString::fromStdString(entry.profile.name)))
            != QMessageBox::Yes)
        return;
    if (guard)
        m_workspace.saveMachine(entry);
}

void JacquardPanel::deleteMachine()
{
    // The chosen entry, or the profile with the name shown.
    QString file = m_machines->currentData().toString();
    for (const LibraryMachine& item : m_workspace.libraryMachines()) {
        if (file.isEmpty() && item.profile.name == m_workspace.data().machine.name)
            file = item.file;
    }
    const auto& machines = m_workspace.libraryMachines();
    const auto entry = std::find_if(machines.begin(), machines.end(), [&](const LibraryMachine& m) { return m.file == file; });
    if (entry == machines.end()) {
        m_workspace.host().showStatus(tr("Choose a saved profile first."));
        return;
    }
    const QPointer<JacquardPanel> guard(this);
    if (QMessageBox::question(this, tr("Delete Machine Profile"),
                              tr("Delete “%1” from the library? This cannot be undone. Designs keep their copy.")
                                  .arg(QString::fromStdString(entry->profile.name)))
            == QMessageBox::Yes
        && guard)
        m_workspace.deleteMachine(file);
}

// --------------------------------------------------------------------- weaves

void JacquardPanel::countColors()
{
    DocumentSession* session = m_workspace.session();
    if (!session || !m_countStale || !isVisible() || m_pages->currentIndex() != WeavesPage
        || session->document().isEditing())
        return; // comes back when shown, or when the stroke ends
    m_countStale = false;
    m_count.start<ColorCounts>(
        [state = session->document().snapshot()](const OperationContext& context) {
            return loom::countColors(state, CountedPixels::Design, context);
        },
        [this](Result<ColorCounts> counts) {
            m_counts = counts ? std::move(counts).value() : ColorCounts{};
            showColors();
            if (!counts)
                m_colorNote->setText(engineText(counts.error().message));
        });
}

void JacquardPanel::showColors()
{
    QStringList selected;
    for (const QTreeWidgetItem* item : m_colors->selectedItems())
        selected << item->data(0, kColorRole).toString() + u'.'; // the ground has no colour
    const TextileData& data = m_workspace.data();
    {
        const QSignalBlocker blocker(m_colors);
        m_colors->clear();
        const QLocale locale;
        const double total = static_cast<double>(std::max<std::uint64_t>(1, m_counts.total()));
        const auto add = [&](const QString& label, const QString& key, const QString& share, const std::string& weave) {
            auto* item = new QTreeWidgetItem(m_colors);
            item->setText(0, label);
            item->setData(0, kColorRole, key);
            item->setText(1, share);
            item->setData(0, kWeaveRole, QString::fromStdString(weave));
            if (const std::optional<Weave> draft = data.draftOf(weave)) {
                item->setIcon(2, weaveIcon(*draft, 16));
                item->setText(2, engineText(data.weaveName(weave)));
            } else {
                item->setText(2, weave.empty() ? tr("as the ground") : tr("missing: %1").arg(QString::fromStdString(weave)));
            }
            item->setToolTip(2, item->text(2));
            item->setSelected(selected.contains(key + u'.'));
            return item;
        };
        const Palette palette = m_workspace.session() ? m_workspace.session()->document().state().palette : Palette{};
        const auto named = [&palette](Rgba8 color) { return colorLabel(palette, color); };
        if (m_workspace.session())
            add(tr("Ground"), {}, {}, data.groundWeave);
        std::size_t listed = 0;
        for (const ColorCount& entry : m_counts.colors) {
            const WeaveAssignment* assignment = data.findAssignment(entry.color);
            if (listed++ >= kMaxListedColors && !assignment)
                continue;
            const double share = 100.0 * static_cast<double>(entry.pixels) / total;
            add(named(entry.color), hexOf(entry.color), locale.toString(share, 'f', share < 0.1 ? 3 : 1) + u" %"_s,
                assignment ? assignment->weave : std::string())
                ->setIcon(0, swatch(entry.color));
        }
        for (const WeaveAssignment& entry : data.assignments) {
            const bool occurs = std::any_of(m_counts.colors.begin(), m_counts.colors.end(),
                                            [&](const ColorCount& count) { return count.color == entry.color; });
            if (!occurs)
                add(named(entry.color), hexOf(entry.color), tr("not used"), entry.weave)->setIcon(0, swatch(entry.color));
        }
        m_colorNote->setText(m_counts.colors.size() > kMaxListedColors
                                 ? tr("The design has %1 colours; only the most frequent ones are listed. Reduce the colours "
                                      "first (Colours menu).")
                                       .arg(m_counts.colors.size())
                                 : tr("The ground is woven where the design is transparent or a colour has no weave of its own."));
    }
    Q_EMIT m_colors->itemSelectionChanged(); // blocked while the list was filled
}

std::string JacquardPanel::selectedWeave() const
{
    const QList<QTreeWidgetItem*> items = m_colors->selectedItems();
    const std::string own = items.isEmpty() ? std::string() : items.front()->data(0, kWeaveRole).toString().toStdString();
    return own.empty() ? m_workspace.data().groundWeave : own;
}

void JacquardPanel::editWeave(const std::string& id)
{
    if (const CompoundWeave* compound = m_workspace.data().findCompound(id))
        editCompound(*compound, false);
    else
        Q_EMIT weaveEditRequested(id);
}

void JacquardPanel::newCompound()
{
    const TextileData& data = m_workspace.data();
    if (!m_workspace.isUsable())
        return;
    // Plain weave where the first systems cross; the other threads lie behind.
    CompoundWeave compound;
    compound.warps = data.warpSystems();
    compound.wefts = data.weftSystems();
    compound.crossings.assign(static_cast<std::size_t>(compound.warps) * static_cast<std::size_t>(compound.wefts), Crossing{});
    for (int weft = 1; weft < compound.wefts; ++weft)
        compound.at(0, weft).kind = Crossing::Kind::WarpAbove;
    compound.at(0, 0) = {Crossing::Kind::Weave, "plain", 0, 0, false};
    if (compound.warps > 1 && compound.wefts > 1)
        compound.crossings = doubleCloth({}, compound.warps, compound.wefts).crossings;
    compound.id = newWeaveId().toStdString();
    compound.name = tr("Compound weave %1").arg(data.compounds.size() + 1).toStdString();
    editCompound(std::move(compound), true);
}

void JacquardPanel::splitWeave()
{
    const TextileData& data = m_workspace.data();
    const std::string id = selectedWeave();
    const Weave* draft = data.findWeave(id);
    if (!draft || !data.isLayered())
        return;
    const Result<std::vector<Weave>> parts = decomposeWeave(*draft, data.warpOrder, data.weftOrder);
    if (!parts) {
        m_workspace.host().showStatus(engineText(parts.error().message));
        return;
    }
    TextileData next = data;
    CompoundWeave compound;
    compound.id = newWeaveId().toStdString();
    compound.name = boundedName(tr("%1, taken apart").arg(engineText(data.weaveName(id)))).toStdString();
    compound.warps = data.warpSystems();
    compound.wefts = data.weftSystems();
    compound.crossings.clear();
    for (std::size_t i = 0; i < parts.value().size(); ++i) {
        const Weave& part = parts.value()[i];
        Crossing crossing;
        if (part.ends() == 1 && part.picks() == 1) {
            crossing.kind = part.isWarpUp(0, 0) ? Crossing::Kind::WarpAbove : Crossing::Kind::WarpBelow;
        } else {
            crossing.kind = Crossing::Kind::Weave;
            crossing.weave = weaveIdFor(part, next,
                                        tr("Part %1 of %2").arg(i + 1).arg(engineText(data.weaveName(id))));
        }
        compound.crossings.push_back(std::move(crossing));
    }
    editCompound(std::move(compound), true, next.weaves);
}

void JacquardPanel::editCompound(CompoundWeave compound, bool assign, std::optional<std::vector<DesignWeave>> weaves)
{
    const QPointer<JacquardPanel> guard(this);
    const QPointer<DocumentSession> session = m_workspace.session();
    const std::string id = compound.id;
    CompoundDialog dialog(m_workspace, std::move(compound), window(), std::move(weaves));
    if (dialog.exec() != QDialog::Accepted || !guard || session != m_workspace.session())
        return;
    m_workspace.change(assign ? "Create Compound Weave" : "Change Compound Weave", [&](TextileData& data) {
        data.weaves = dialog.data().weaves;
        data.compounds = dialog.data().compounds;
        if (!assign)
            return;
        // A new one goes to the colours that are selected.
        for (const QTreeWidgetItem* item : m_colors->selectedItems()) {
            const QString key = item->data(0, kColorRole).toString();
            if (key.isEmpty())
                data.groundWeave = id;
            else if (const auto color = colorFromHex(key.toStdString()))
                data.assign(*color, id);
        }
    });
}

void JacquardPanel::deleteCompound()
{
    const std::string id = selectedWeave();
    m_workspace.change("Delete Compound Weave", [&](TextileData& data) {
        std::erase_if(data.compounds, [&](const CompoundWeave& item) { return item.id == id; });
        std::erase_if(data.assignments, [&](const WeaveAssignment& item) { return item.weave == id; });
        if (data.groundWeave == id)
            data.groundWeave = TextileData{}.groundWeave;
    });
}

void JacquardPanel::assignSelected()
{
    m_workspace.change("Assign Weave", [this](TextileData& data) {
        const std::string weave = chosenWeave(*m_weave, m_workspace, data);
        if (weave.empty())
            return;
        for (const QTreeWidgetItem* item : m_colors->selectedItems()) {
            const QString key = item->data(0, kColorRole).toString();
            if (key.isEmpty())
                data.groundWeave = weave;
            else if (const auto color = colorFromHex(key.toStdString()))
                data.assign(*color, weave);
        }
    });
}

// ---------------------------------------------------------------------- check

void JacquardPanel::showJob()
{
    const TextileWorkspace::JobPtr job = m_workspace.job();
    if (job != m_shown)
        m_findings->clear();
    const std::vector<Finding> added = job && job != m_shown ? job->findings : std::vector<Finding>{};
    m_shown = job;
    for (const Finding& finding : added) {
        auto* item = new QTreeWidgetItem(m_findings);
        const QString text = findingText(finding, m_workspace.session() ? &m_workspace.session()->document().state().palette : nullptr);
        item->setText(0, text);
        item->setToolTip(0, finding.place ? text + u'\n' + tr("Click to see the place.") : text);
        item->setIcon(0, style()->standardIcon(finding.severity == Severity::Error ? QStyle::SP_MessageBoxCritical
                                                   : finding.severity == Severity::Warning
                                                   ? QStyle::SP_MessageBoxWarning
                                                   : QStyle::SP_MessageBoxInformation));
    }
    if (m_workspace.isPreparing())
        m_checkNote->setText(tr("Checking…"));
    else if (!job)
        m_checkNote->setText(tr("The design has not been checked yet."));
    else if (!m_workspace.isJobCurrent())
        m_checkNote->setText(tr("The design has changed since this check."));
    else if (job->findings.empty())
        m_checkNote->setText(tr("Nothing speaks against weaving this design. Only what the machine profile states was checked."));
    else
        m_checkNote->setText(tr("Click an entry to see its place in the design."));
}

} // namespace loom::ui
