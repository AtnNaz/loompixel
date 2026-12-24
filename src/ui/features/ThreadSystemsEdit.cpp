#include "ui/features/ThreadSystemsEdit.h"

#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/JacquardPanel.h"
#include "ui/features/TextileWorkspace.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {

using namespace Qt::StringLiterals;

QString systemLabel(const TextileData& data, bool warp, int index)
{
    const std::string name = (warp ? data.warpSystem(index) : data.weftSystem(index)).name;
    if (!name.empty())
        return u"%1: %2"_s.arg(index + 1).arg(QString::fromStdString(name));
    return (warp ? ThreadSystemsEdit::tr("Warp %1") : ThreadSystemsEdit::tr("Weft %1")).arg(index + 1);
}

ThreadSystemsEdit::ThreadSystemsEdit(TextileWorkspace& workspace, bool warp, QWidget* parent)
    : QWidget(parent), m_workspace(workspace), m_warp(warp), m_systems(new QComboBox), m_remove(new QToolButton),
      m_details(new QWidget), m_name(new QLineEdit), m_density(new QDoubleSpinBox), m_order(new QLineEdit),
      m_colors(new ThreadSequenceEdit(workspace.host().editor(), warp ? tr("Warp colours") : tr("Weft colours")))
{
    const QString prefix = warp ? u"warp"_s : u"weft"_s;
    m_systems->setObjectName(prefix + u"Systems"_s);
    m_systems->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_systems->setMinimumContentsLength(10);
    auto* add = new QToolButton;
    add->setObjectName(prefix + u"SystemAdd"_s);
    add->setText(u"+"_s);
    add->setToolTip(warp ? tr("Add a warp system, such as the warp of a second layer") : tr("Add a weft system, such as a pattern weft"));
    m_remove->setObjectName(prefix + u"SystemRemove"_s);
    m_remove->setText(u"−"_s);
    m_remove->setToolTip(tr("Remove this system. The compound weaves lose it, too."));
    m_name->setObjectName(prefix + u"SystemName"_s);
    m_name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    m_density->setObjectName(prefix + u"SystemDensity"_s);
    m_density->setDecimals(2);
    m_density->setRange(0.01, TextileData::kMaxDensity);
    m_density->setKeyboardTracking(false);
    m_density->setToolTip(tr("Of this system alone. The others follow, because the order fixes the ratio between them."));
    m_order->setObjectName(prefix + u"SystemOrder"_s);
    m_order->setToolTip(tr("Numbers of the systems in the order of their threads: 1 1 2 puts two threads of the first system "
                           "next to one of the second. One pixel of the design becomes a whole round."));
    m_colors->setObjectName(warp ? u"jacquardWarp"_s : u"jacquardWeft"_s);

    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(warp ? tr("Warp:") : tr("Weft:")));
    top->addWidget(m_systems, 1);
    top->addWidget(add);
    top->addWidget(m_remove);
    auto* form = new QFormLayout(m_details);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Name:"), m_name);
    form->addRow(warp ? tr("Its ends per cm:") : tr("Its picks per cm:"), m_density);
    form->addRow(tr("Order:"), m_order);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(m_details);
    layout->addWidget(new QLabel(warp ? tr("Warp colours, repeated from the left:") : tr("Weft colours, repeated from the top:")));
    layout->addWidget(m_colors);

    connect(m_systems, &QComboBox::activated, this, &ThreadSystemsEdit::showData);
    connect(add, &QToolButton::clicked, this, [this] {
        const int added = count();
        const bool done = m_workspace.change(m_warp ? "Add Warp System" : "Add Weft System", [this](TextileData& data) {
            ThreadSystem next = system(0);
            next.name.clear();
            if (m_warp)
                addWarpSystem(data, std::move(next));
            else
                addWeftSystem(data, std::move(next));
        });
        if (done) {
            m_systems->setCurrentIndex(added);
            showData();
        }
    });
    connect(m_remove, &QToolButton::clicked, this, [this] {
        m_workspace.change(m_warp ? "Remove Warp System" : "Remove Weft System", [this](TextileData& data) {
            if (m_warp)
                removeWarpSystem(data, current());
            else
                removeWeftSystem(data, current());
        });
    });
    connect(m_name, &QLineEdit::editingFinished, this, [this] {
        const std::string name = boundedName(m_name->text()).toStdString();
        edit("Rename Thread System", [&](std::string& target, std::vector<ThreadGroup>&) { target = name; });
    });
    connect(m_density, &QDoubleSpinBox::valueChanged, this, &ThreadSystemsEdit::applyDensity);
    connect(m_order, &QLineEdit::editingFinished, this, &ThreadSystemsEdit::applyOrder);
    connect(m_colors, &ThreadSequenceEdit::changed, this, [this] {
        edit(m_warp ? "Change Warp Colours" : "Change Weft Colours",
             [this](std::string&, std::vector<ThreadGroup>& colors) { colors = m_colors->sequence(); });
    });
}

int ThreadSystemsEdit::current() const { return std::clamp(m_systems->currentIndex(), 0, count() - 1); }
int ThreadSystemsEdit::count() const { return m_warp ? m_workspace.data().warpSystems() : m_workspace.data().weftSystems(); }
const SystemOrder& ThreadSystemsEdit::order() const { return m_warp ? m_workspace.data().warpOrder : m_workspace.data().weftOrder; }
ThreadSystem ThreadSystemsEdit::system(int index) const
{
    return m_warp ? m_workspace.data().warpSystem(index) : m_workspace.data().weftSystem(index);
}

void ThreadSystemsEdit::showData()
{
    const TextileData& data = m_workspace.data();
    m_loading = true;
    const int shown = current();
    {
        const QSignalBlocker blocker(m_systems);
        m_systems->clear();
        for (int i = 0; i < count(); ++i)
            m_systems->addItem(systemLabel(data, m_warp, i));
        m_systems->setCurrentIndex(shown);
    }
    m_remove->setEnabled(count() > 1);
    m_details->setVisible(count() > 1);
    const ThreadSystem entry = system(shown);
    m_name->setText(QString::fromStdString(entry.name));
    m_name->setPlaceholderText((m_warp ? tr("Warp %1") : tr("Weft %1")).arg(shown + 1));
    m_colors->setSequence(entry.colors);
    m_density->setValue((m_warp ? data.endsPerCm : data.picksPerCm) * threadsOfSystem(order(), shown) / static_cast<double>(order().size()));
    QStringList numbers;
    for (const int item : order())
        numbers << QString::number(item + 1);
    m_order->setText(numbers.join(u' '));
    m_loading = false;
}

void ThreadSystemsEdit::edit(const char* undoName,
                             const std::function<void(std::string& name, std::vector<ThreadGroup>& colors)>& change)
{
    if (m_loading)
        return;
    const int index = current();
    m_workspace.change(undoName, [&](TextileData& data) {
        if (index == 0) {
            change(m_warp ? data.warpName : data.weftName, m_warp ? data.warp : data.weft);
        } else {
            ThreadSystem& target = (m_warp ? data.extraWarps : data.extraWefts)[static_cast<std::size_t>(index) - 1];
            change(target.name, target.colors);
        }
    });
}

void ThreadSystemsEdit::applyDensity(double value)
{
    if (m_loading)
        return;
    const int own = threadsOfSystem(order(), current());
    const double all = value * static_cast<double>(order().size()) / std::max(1, own);
    m_workspace.change("Change Density", [&](TextileData& data) { (m_warp ? data.endsPerCm : data.picksPerCm) = all; });
}

void ThreadSystemsEdit::applyOrder()
{
    if (m_loading)
        return;
    static const QRegularExpression separators(u"[\\s,;:]+"_s);
    SystemOrder next;
    bool valid = true;
    for (const QString& part : m_order->text().split(separators, Qt::SkipEmptyParts)) {
        bool isNumber = false;
        const int number = part.toInt(&isNumber);
        valid = valid && isNumber;
        next.push_back(number - 1);
    }
    if (!valid || next.empty()) {
        m_workspace.host().showStatus(tr("The order consists of the numbers of the systems, such as 1 1 2."));
        showData();
        return;
    }
    if (next == order())
        return;
    m_workspace.change("Change Thread Order", [&](TextileData& data) {
        // An order that leaves a system out, or names an unknown one, is refused afterwards.
        if (m_warp)
            setWarpOrder(data, next);
        else
            setWeftOrder(data, next);
    });
}

} // namespace loom::ui
