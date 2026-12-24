#include "ui/features/FloatRepairDialog.h"

#include "color_operations/ColorCounting.h"
#include "textile/ClothView.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/GeneratedNames.h"
#include "ui/features/JacquardPreview.h"
#include "ui/features/TextileWorkspace.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr std::size_t kMaxColors = 64;

} // namespace

FloatRepairDialog::FloatRepairDialog(TextileWorkspace& workspace, DocumentState design, JobPtr job, QWidget* parent)
    : QDialog(parent), m_workspace(workspace), m_design(std::move(design)), m_before(std::move(job)),
      m_all(new QCheckBox(tr("Repair all of them"))), m_floats(new QTreeWidget), m_colors(new QListWidget),
      m_selection(new QCheckBox(tr("Only inside the selection"))), m_view(new PlanView),
      m_original(new QPushButton(tr("Hold to See the Original"))), m_note(new QLabel), m_count(this), m_task(this)
{
    setObjectName(u"floatRepair"_s);
    setWindowTitle(tr("Repair Long Floats"));
    const FloatLimits start = floatLimits(m_before->data.machine);
    const int values[] = {start.warpFace, start.warpBack, start.weftFace, start.weftBack};
    const QString names[] = {tr("Warp on the face:"), tr("Warp on the back:"), tr("Weft on the face:"), tr("Weft on the back:")};
    auto* limitBox = new QGroupBox(tr("Longest floats allowed"));
    auto* limitForm = new QFormLayout(limitBox);
    for (int i = 0; i < 4; ++i) {
        m_limits[i] = new QSpinBox;
        m_limits[i]->setObjectName(u"repairLimit%1"_s.arg(i));
        m_limits[i]->setRange(0, LiftPlan::kMaxThreads);
        m_limits[i]->setSpecialValueText(tr("not checked"));
        m_limits[i]->setKeyboardTracking(false);
        m_limits[i]->setValue(values[i]);
        limitForm->addRow(names[i], m_limits[i]);
        connect(m_limits[i], &QSpinBox::valueChanged, this, [this] { changed(); });
    }
    m_all->setObjectName(u"repairAll"_s);
    m_all->setChecked(true);
    m_floats->setObjectName(u"repairFloats"_s);
    m_floats->setHeaderHidden(true);
    m_floats->setRootIsDecorated(false);
    m_floats->setMinimumHeight(70);
    m_floats->setToolTip(tr("Click a float to see its place. Without the check mark above, only the floats that are ticked are repaired."));
    auto* floatBox = new QGroupBox(tr("Floats that are too long"));
    auto* floatLayout = new QVBoxLayout(floatBox);
    floatLayout->addWidget(m_all);
    floatLayout->addWidget(m_floats);
    m_colors->setObjectName(u"repairColors"_s);
    m_colors->setMinimumHeight(50);
    m_selection->setObjectName(u"repairSelection"_s);
    m_selection->setEnabled(m_design.selection != nullptr);
    auto* keepBox = new QGroupBox(tr("Colours that are to stay as they are"));
    auto* keepLayout = new QVBoxLayout(keepBox);
    keepLayout->addWidget(m_colors);
    keepLayout->addWidget(m_selection);

    auto* look = new QComboBox;
    look->setObjectName(u"repairLook"_s);
    look->addItem(tr("Face of the cloth"), static_cast<int>(PlanLook::Cloth));
    look->addItem(tr("Back of the cloth"), static_cast<int>(PlanLook::Back));
    look->addItem(tr("Lift plan (black: warp up)"), static_cast<int>(PlanLook::Lift));
    m_original->setObjectName(u"repairOriginal"_s);
    m_original->setAutoDefault(false);
    const auto button = [this](const QString& text, const QString& help, auto handler) {
        auto* created = new QToolButton;
        created->setText(text);
        created->setToolTip(help);
        connect(created, &QToolButton::clicked, this, handler);
        return created;
    };
    auto* bar = new QHBoxLayout;
    bar->addWidget(look);
    bar->addWidget(button(u"−"_s, tr("Zoom out"), [this] { m_view->setScale(m_view->scale().smaller()); }));
    bar->addWidget(button(u"+"_s, tr("Zoom in"), [this] { m_view->setScale(m_view->scale().larger()); }));
    bar->addWidget(button(tr("Fit"), tr("Show the whole repeat"), [this] { m_view->fit(); }));
    bar->addStretch();
    bar->addWidget(m_original);
    m_note->setObjectName(u"repairNote"_s);
    m_note->setWordWrap(true);

    auto* left = new QVBoxLayout;
    left->addWidget(limitBox);
    left->addWidget(floatBox, 1);
    left->addWidget(keepBox);
    auto* right = new QVBoxLayout;
    right->addLayout(bar);
    right->addWidget(m_view, 1);
    right->addWidget(m_note);
    auto* columns = new QHBoxLayout;
    columns->addLayout(left, 2);
    columns->addLayout(right, 3);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setEnabled(false);
    if (!m_before->data.bindings.empty()) {
        QPushButton* remove = buttons->addButton(tr("Remove All Added Points"), QDialogButtonBox::ResetRole);
        remove->setObjectName(u"repairRemove"_s);
        remove->setToolTip(tr("Takes out the points of earlier repairs and those set by hand"));
        connect(remove, &QPushButton::clicked, this, [this] {
            m_removeAll = true;
            accept();
        });
    }
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(columns, 1);
    layout->addWidget(buttons);
    resize(980, 680);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(look, &QComboBox::currentIndexChanged, this, [this, look] { m_view->setLook(static_cast<PlanLook>(look->currentData().toInt())); });
    connect(m_original, &QPushButton::pressed, this, &FloatRepairDialog::showSide);
    connect(m_original, &QPushButton::released, this, &FloatRepairDialog::showSide);
    connect(m_all, &QCheckBox::toggled, this, [this] { changed(); });
    connect(m_selection, &QCheckBox::toggled, this, [this] { changed(); });
    connect(m_colors, &QListWidget::itemChanged, this, [this] { changed(); });
    connect(m_floats, &QTreeWidget::itemChanged, this, [this] {
        if (!m_loading && !m_all->isChecked())
            changed();
    });
    connect(m_floats, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        const auto row = static_cast<std::size_t>(m_floats->indexOfTopLevelItem(item));
        if (row < m_listed.size())
            m_view->showPlace({m_listed[row].end, m_listed[row].pick, 1, 1});
    });
    m_delay.setSingleShot(true);
    m_delay.setInterval(200);
    connect(&m_delay, &QTimer::timeout, this, &FloatRepairDialog::calculate);
    m_view->setJob(m_before);
    listColors();
    calculate();
}

FloatLimits FloatRepairDialog::limits() const
{
    return {m_limits[0]->value(), m_limits[1]->value(), m_limits[2]->value(), m_limits[3]->value()};
}

void FloatRepairDialog::listColors()
{
    m_count.start<ColorCounts>(
        [design = m_design](const OperationContext& context) { return loom::countColors(design, CountedPixels::Design, context); },
        [this](Result<ColorCounts> counts) {
            if (!counts)
                return;
            const QSignalBlocker blocker(m_colors);
            for (const ColorCount& entry : counts.value().colors) {
                if (entry.color.a == 0 || static_cast<std::size_t>(m_colors->count()) >= kMaxColors)
                    continue;
                QPixmap pixmap(16, 16);
                pixmap.fill(toQColor(entry.color));
                auto* item = new QListWidgetItem(pixmap, colorLabel(m_design.palette, entry.color), m_colors);
                item->setData(Qt::UserRole, QString::fromStdString(toHex(entry.color)));
                item->setCheckState(Qt::Unchecked);
            }
        });
}

void FloatRepairDialog::changed()
{
    m_ok->setEnabled(false); // what has been calculated is not what is wanted any more
    m_task.cancel();
    m_delay.start();
}

std::vector<Float> FloatRepairDialog::chosen() const
{
    std::vector<Float> list;
    for (int row = 0; row < m_floats->topLevelItemCount(); ++row) {
        if (m_floats->topLevelItem(row)->checkState(0) == Qt::Checked)
            list.push_back(m_listed[static_cast<std::size_t>(row)]);
    }
    return list;
}

void FloatRepairDialog::calculate()
{
    m_delay.stop();
    m_ok->setEnabled(false);
    m_note->setText(tr("Calculating…"));
    RepairOptions options;
    options.limits = limits();
    options.selectionOnly = m_selection->isChecked();
    for (int i = 0; i < m_colors->count(); ++i) {
        if (m_colors->item(i)->checkState() == Qt::Checked)
            options.keepColors.push_back(*colorFromHex(m_colors->item(i)->data(Qt::UserRole).toString().toStdString()));
    }
    if (!m_all->isChecked())
        options.only = chosen();
    m_used = options.only;
    m_task.start<Outcome>(
        [design = m_design, before = m_before, options](const OperationContext& context) -> Result<Outcome> {
            Outcome outcome;
            Result<PlanFloats> found = before->data.isLayered() ? analyseLayeredFloats(before->plan, before->data, options.limits, context)
                                                                : analyseFloats(before->plan, options.limits, context);
            if (!found)
                return found.error();
            outcome.found = std::move(found).value();
            Result<Repair> repair = repairFloats(design, before->data, before->plan, options, context);
            if (!repair)
                return repair.error();
            outcome.repair = std::move(repair).value();
            TextileData data = before->data;
            addBindings(data, outcome.repair.points, {before->plan.ends(), before->plan.picks()});
            Result<JacquardJob> after = prepareJacquard(design, data, context);
            if (!after)
                return after.error();
            outcome.after = std::make_shared<const JacquardJob>(std::move(after).value());
            return outcome;
        },
        [this](Result<Outcome> outcome) {
            if (outcome)
                showOutcome(std::move(outcome).value());
            else
                m_note->setText(engineText(outcome.error().message));
        });
}

void FloatRepairDialog::showOutcome(Outcome outcome)
{
    m_after = outcome.after;
    m_points = outcome.repair.points;
    std::vector<Float> listed = outcome.found.warp;
    listed.insert(listed.end(), outcome.found.weft.begin(), outcome.found.weft.end());
    if (listed != m_listed) {
        m_loading = true;
        // Whoever was not wanted before is not wanted now either.
        std::vector<Float> refused;
        for (int row = 0; row < m_floats->topLevelItemCount(); ++row) {
            if (m_floats->topLevelItem(row)->checkState(0) != Qt::Checked)
                refused.push_back(m_listed[static_cast<std::size_t>(row)]);
        }
        const auto isRefused = [&](const Float& item) {
            return std::any_of(refused.begin(), refused.end(), [&](const Float& old) {
                return old.warp == item.warp && old.face == item.face && old.end == item.end && old.pick == item.pick;
            });
        };
        m_listed = std::move(listed);
        m_floats->clear();
        for (const Float& item : m_listed) {
            const QString place = tr("end %1, pick %2").arg(item.end + 1).arg(item.pick + 1);
            const bool loose = item.length == (item.warp ? m_before->plan.picks() : m_before->plan.ends());
            const QString what = loose ? (item.warp ? tr("End is never bound") : tr("Pick is never bound"))
                : item.warp            ? (item.face ? tr("Warp over %1 on the face") : tr("Warp over %1 on the back")).arg(item.length)
                                       : (item.face ? tr("Weft over %1 on the face") : tr("Weft over %1 on the back")).arg(item.length);
            auto* entry = new QTreeWidgetItem(m_floats, {u"%1 – %2"_s.arg(what, place)});
            entry->setCheckState(0, isRefused(item) ? Qt::Unchecked : Qt::Checked);
        }
        m_loading = false;
    }
    if (m_used && *m_used != chosen()) {
        changed(); // the list has become another one
        return;
    }
    const std::uint64_t found = outcome.found.warpCount + outcome.found.weftCount;
    const std::uint64_t left = outcome.repair.remaining.warpCount + outcome.repair.remaining.weftCount;
    QString text;
    if (found == 0) {
        text = tr("No float is longer than allowed.");
    } else {
        text = tr("%1 floats are too long. %2 binding points repair them.").arg(found).arg(m_points.size());
        if (found > m_listed.size())
            text += u' ' + tr("The list shows the longest ones.");
        if (left > 0)
            text += u' '
                + tr("%1 stay too long: they were not chosen, lie on a colour that is kept or outside the selection, or a point would make "
                     "another float too long. The check lists them.")
                      .arg(left);
    }
    m_note->setText(text);
    m_ok->setEnabled(!m_points.empty());
    showSide();
}

void FloatRepairDialog::showSide()
{
    const bool original = m_original->isDown() || !m_after;
    m_view->setJob(original ? m_before : m_after);
    std::vector<Point> marks;
    if (!original) {
        for (const BindingPoint& point : m_points)
            marks.push_back({point.end, point.pick});
    }
    m_view->setMarks(std::move(marks));
}

} // namespace loom::ui
