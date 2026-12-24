#include "ui/features/HarnessDialog.h"

#include "textile/HarnessLift.h"
#include "textile/WeaveTools.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/TextileWorkspace.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using Kind = HarnessSection::Kind;
using Content = ReservedHooks::Content;

enum SectionColumn { KindColumn, FirstColumn, HooksColumn, RepeatsColumn, ReversedColumn, DetailColumn, SectionColumns };
enum ReservedColumn { NameColumn, ContentColumn, ReservedFirstColumn, ReservedHooksColumn, ReservedDetailColumn, ReservedColumns };

QSpinBox* hookBox(int minimum, int maximum, int value, bool enabled)
{
    auto* box = new QSpinBox;
    box->setRange(minimum, maximum);
    box->setValue(value);
    box->setEnabled(enabled);
    return box;
}

QTableWidget* table(const QString& name, const QStringList& titles)
{
    auto* created = new QTableWidget(0, static_cast<int>(titles.size()));
    created->setObjectName(name);
    created->setHorizontalHeaderLabels(titles);
    created->setSelectionBehavior(QAbstractItemView::SelectRows);
    created->setSelectionMode(QAbstractItemView::SingleSelection);
    created->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    created->horizontalHeader()->setStretchLastSection(true);
    created->setMinimumHeight(80);
    return created;
}

/// Buttons that change the order and number of rows of a table. The list is the
/// truth; `show` fills the table from it.
template <typename Item>
QWidget* rowButtons(QDialog* owner, QTableWidget* rows, std::vector<Item>& list, const QString& prefix, std::function<Item()> create,
                    std::function<void()> show)
{
    auto* bar = new QWidget;
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    const auto button = [&](const QString& name, const QString& text, auto handler) {
        auto* created = new QPushButton(text);
        created->setObjectName(prefix + name);
        created->setAutoDefault(false);
        layout->addWidget(created);
        QObject::connect(created, &QPushButton::clicked, owner, [rows, show, handler] {
            const int row = handler(rows->currentRow());
            show();
            if (row >= 0 && row < rows->rowCount())
                rows->selectRow(row);
        });
    };
    button(u"Add"_s, HarnessDialog::tr("Add"), [&list, create](int row) {
        if (list.size() >= HarnessPlan::kMaxSections)
            return row;
        const int at = row < 0 ? static_cast<int>(list.size()) : row + 1;
        list.insert(list.begin() + at, create());
        return at;
    });
    button(u"Remove"_s, HarnessDialog::tr("Remove"), [&list](int row) {
        if (row >= 0)
            list.erase(list.begin() + row);
        return std::min(row, static_cast<int>(list.size()) - 1);
    });
    const auto move = [&list](int row, int by) {
        const int to = row + by;
        if (row < 0 || to < 0 || to >= static_cast<int>(list.size()))
            return row;
        std::swap(list[static_cast<std::size_t>(row)], list[static_cast<std::size_t>(to)]);
        return to;
    };
    button(u"Up"_s, HarnessDialog::tr("Up"), [move](int row) { return move(row, -1); });
    button(u"Down"_s, HarnessDialog::tr("Down"), [move](int row) { return move(row, 1); });
    layout->addStretch();
    return bar;
}

} // namespace

// ---------------------------------------------------------------- HarnessView

HarnessView::HarnessView(QWidget* parent) : QWidget(parent)
{
    setObjectName(u"harnessView"_s);
    setMinimumHeight(60);
    setCursor(Qt::CrossCursor);
    setToolTip(tr("Ends of the cloth from left to right, hooks from bottom to top. Click an end to look it up."));
}

void HarnessView::setPlan(const HarnessPlan& plan)
{
    m_map = HarnessMap(plan);
    m_kinds.clear();
    for (const HarnessSection& section : plan.sections)
        m_kinds.push_back(section.kind);
    m_marked.reset();
    update();
}

void HarnessView::setMarkedHook(std::optional<int> hook)
{
    m_marked = hook;
    update();
}

void HarnessView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    if (m_map.ends() == 0 || m_map.hooks() == 0)
        return;
    const double perEnd = (width() - 2.0) / m_map.ends();
    const double perHook = (height() - 2.0) / m_map.hooks();
    const QColor design = palette().color(QPalette::Highlight);
    const QColor selvedge(205, 152, 62);
    // More ends than pixels: one of them stands for its neighbours.
    const int step = std::max(1, static_cast<int>(1.0 / perEnd));
    for (int end = 0; end < m_map.ends(); end += step) {
        const int hook = m_map.hookOf(end);
        if (hook < 0)
            continue;
        const bool isSelvedge = m_kinds[static_cast<std::size_t>(m_map.sectionOf(end))] == Kind::Selvedge;
        painter.fillRect(QRectF(1.0 + end * perEnd, height() - 1.0 - (hook + 1) * perHook, std::max(1.5, perEnd), std::max(1.5, perHook)),
                         isSelvedge ? selvedge : design);
    }
    if (m_marked) {
        painter.setPen(QPen(QColor(220, 40, 40), 1.5));
        const double y = height() - 1.0 - (*m_marked + 0.5) * perHook;
        painter.drawLine(QPointF(0, y), QPointF(width(), y));
        for (const int end : m_map.endsOf(*m_marked))
            painter.drawEllipse(QPointF(1.0 + (end + 0.5) * perEnd, y), 4, 4);
    }
}

void HarnessView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_map.ends() > 0)
        Q_EMIT endClicked(std::clamp(static_cast<int>((event->position().x() - 1.0) * m_map.ends() / (width() - 2.0)), 0, m_map.ends() - 1));
}

// -------------------------------------------------------------- HarnessDialog

HarnessDialog::HarnessDialog(TextileWorkspace& workspace, int designEnds, QWidget* parent)
    : QDialog(parent), m_workspace(workspace), m_designEnds(designEnds), m_library(new QComboBox), m_name(new QLineEdit),
      m_hooks(hookBox(0, HarnessPlan::kMaxHooks, 0, true)),
      m_sections(table(u"harnessSections"_s, {tr("Arrangement"), tr("First hook"), tr("Hooks"), tr("Repeats"), tr("Backwards"), tr("Details")})),
      m_reserved(table(u"harnessReserved"_s, {tr("Name"), tr("Lifted"), tr("First hook"), tr("Hooks"), tr("Details")})),
      m_view(new HarnessView), m_summary(new QLabel), m_findings(new QListWidget)
{
    setObjectName(u"harnessDialog"_s);
    setWindowTitle(tr("Harness Plan"));
    if (workspace.data().harness) {
        m_plan = *workspace.data().harness;
    } else {
        // What the numbers on the cloth page have meant so far.
        const TextileData& data = workspace.data();
        m_plan.hooks = data.machine.hooks;
        m_plan.sections.push_back({Kind::Straight, 0, std::min(designEnds, HarnessPlan::kMaxHooks),
                                   std::max(1, std::min(data.repeatsAcross, HarnessPlan::kMaxEnds / std::max(1, designEnds))), false, false, {}, "plain"});
    }
    m_library->setObjectName(u"harnessLibrary"_s);
    m_name->setObjectName(u"harnessName"_s);
    m_name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    m_name->setPlaceholderText(tr("Name of the harness"));
    m_hooks->setObjectName(u"harnessHooks"_s);
    m_hooks->setSpecialValueText(tr("as many as are used"));
    m_summary->setObjectName(u"harnessSummary"_s);
    m_summary->setWordWrap(true);
    m_findings->setObjectName(u"harnessFindings"_s);
    m_findings->setWordWrap(true);
    m_findings->setMinimumHeight(36);
    m_findings->setMaximumHeight(96);

    auto* save = new QPushButton(tr("Save to Library"));
    save->setObjectName(u"harnessSave"_s);
    auto* remove = new QPushButton(tr("Delete from Library"));
    remove->setObjectName(u"harnessDelete"_s);
    for (QPushButton* button : {save, remove})
        button->setAutoDefault(false);
    auto* library = new QHBoxLayout;
    library->addWidget(m_library, 1);
    library->addWidget(save);
    library->addWidget(remove);
    auto* form = new QFormLayout;
    form->addRow(tr("Saved plans:"), library);
    form->addRow(tr("Name:"), m_name);
    form->addRow(tr("Hooks of the machine:"), m_hooks);

    auto* pages = new QTabWidget;
    pages->addTab(createSections(), tr("Ends of the Cloth"));
    pages->addTab(createReserved(), tr("Reserved Hooks"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    QPushButton* without = buttons->addButton(tr("Without Harness Plan"), QDialogButtonBox::ResetRole);
    without->setObjectName(u"harnessNone"_s);
    without->setToolTip(tr("Removes the plan from the design. Every end then has a hook of its own."));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(pages, 1);
    layout->addWidget(m_view);
    layout->addWidget(createLookup());
    layout->addWidget(m_summary);
    layout->addWidget(m_findings);
    layout->addWidget(buttons);
    resize(780, 760);

    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, &HarnessDialog::refresh);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        refresh();
        if (!m_ok->isEnabled())
            return;
        m_result = m_plan;
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(without, &QPushButton::clicked, this, [this] {
        m_result.reset();
        accept();
    });
    connect(m_name, &QLineEdit::textChanged, this, [this] { m_plan.name = boundedName(m_name->text()).toStdString(); });
    connect(m_hooks, &QSpinBox::valueChanged, this, [this](int value) {
        m_plan.hooks = value;
        m_delay.start();
    });
    connect(save, &QPushButton::clicked, this, &HarnessDialog::saveToLibrary);
    connect(remove, &QPushButton::clicked, this, &HarnessDialog::deleteFromLibrary);
    connect(m_library, &QComboBox::activated, this, [this](int index) {
        const auto& harnesses = m_workspace.libraryHarnesses();
        if (index < 1 || index > harnesses.size())
            return; // the first entry only asks to choose
        m_plan = harnesses[index - 1].plan;
        const QSignalBlocker blocker(m_hooks);
        m_name->setText(QString::fromStdString(m_plan.name));
        m_hooks->setValue(m_plan.hooks);
        showSections();
        showReserved();
        refresh();
    });
    connect(&workspace, &TextileWorkspace::libraryChanged, this, &HarnessDialog::showLibrary);
    connect(m_view, &HarnessView::endClicked, this, [this](int end) {
        m_end->setValue(end + 1);
        lookUpEnd();
    });
    const QSignalBlocker blocker(m_hooks);
    m_name->setText(QString::fromStdString(m_plan.name));
    m_hooks->setValue(m_plan.hooks);
    showLibrary();
    showSections();
    showReserved();
    refresh();
}

QWidget* HarnessDialog::createSections()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(new QLabel(tr("From the left edge of the cloth to the right one:")));
    layout->addWidget(m_sections, 1);
    layout->addWidget(rowButtons<HarnessSection>(
        this, m_sections, m_plan.sections, u"section"_s,
        [this] {
            // Goes on where the hooks used so far end.
            int next = 0;
            for (const HarnessSection& section : m_plan.sections) {
                if (section.kind != Kind::Manual)
                    next = std::max(next, section.firstHook + section.hooks);
            }
            return HarnessSection{Kind::Straight, std::min(next, HarnessPlan::kMaxHooks - 1), 1, 1, false, false, {}, "plain"};
        },
        [this] {
            showSections();
            refresh();
        }));
    return page;
}

void HarnessDialog::showSections()
{
    const int row = m_sections->currentRow();
    m_sections->setRowCount(0);
    m_sections->setRowCount(static_cast<int>(m_plan.sections.size()));
    for (std::size_t i = 0; i < m_plan.sections.size(); ++i) {
        const int at = static_cast<int>(i);
        const HarnessSection& section = m_plan.sections[i];
        const bool counted = section.kind != Kind::Manual;
        auto* kind = new QComboBox;
        kind->addItems({tr("Straight"), tr("Pointed (mirrored)"), tr("By hand"), tr("Selvedge")});
        kind->setCurrentIndex(static_cast<int>(section.kind));
        kind->setObjectName(u"sectionKind%1"_s.arg(at));
        connect(kind, &QComboBox::activated, this, [this, i](int index) {
            m_plan.sections[i].kind = static_cast<Kind>(index);
            QMetaObject::invokeMethod(this, [this] { // not while the box is in use
                showSections();
                refresh();
            }, Qt::QueuedConnection);
        });
        const auto number = [&](int column, const QString& name, int minimum, int maximum, int value, auto store) {
            QSpinBox* box = hookBox(minimum, maximum, value, counted);
            box->setObjectName(name.arg(at));
            connect(box, &QSpinBox::valueChanged, this, [this, i, store](int changed) {
                store(m_plan.sections[i], changed);
                m_delay.start();
            });
            m_sections->setCellWidget(at, column, box);
        };
        m_sections->setCellWidget(at, KindColumn, kind);
        number(FirstColumn, u"sectionFirst%1"_s, 1, HarnessPlan::kMaxHooks, section.firstHook + 1, [](HarnessSection& s, int v) { s.firstHook = v - 1; });
        number(HooksColumn, u"sectionHooks%1"_s, 1, HarnessPlan::kMaxHooks, section.hooks, [](HarnessSection& s, int v) { s.hooks = v; });
        number(RepeatsColumn, u"sectionRepeats%1"_s, 1, HarnessPlan::kMaxEnds, section.repeats, [](HarnessSection& s, int v) { s.repeats = v; });
        auto* reversed = new QCheckBox;
        reversed->setChecked(section.reversed);
        reversed->setEnabled(counted);
        reversed->setToolTip(tr("Begins with the last hook"));
        connect(reversed, &QCheckBox::toggled, this, [this, i](bool on) {
            m_plan.sections[i].reversed = on;
            m_delay.start();
        });
        m_sections->setCellWidget(at, ReversedColumn, reversed);
        if (section.kind == Kind::Pointed) {
            auto* doubled = new QCheckBox(tr("Turning hooks lift two neighbouring ends"));
            doubled->setObjectName(u"sectionDouble%1"_s.arg(at));
            doubled->setChecked(section.doublePoints);
            connect(doubled, &QCheckBox::toggled, this, [this, i](bool on) {
                m_plan.sections[i].doublePoints = on;
                m_delay.start();
            });
            m_sections->setCellWidget(at, DetailColumn, doubled);
        } else if (section.kind == Kind::Manual) {
            auto* order = new QLineEdit(QString::fromStdString(section.order));
            order->setObjectName(u"sectionOrder%1"_s.arg(at));
            order->setMaxLength(static_cast<int>(HarnessPlan::kMaxOrderLength));
            order->setPlaceholderText(u"1-400 399-2 5 5"_s);
            order->setToolTip(tr("Numbers of the hooks and ranges from left to right. 1-8x3 repeats a range three times; 0 is an end "
                                 "without a hook."));
            connect(order, &QLineEdit::textChanged, this, [this, i](const QString& text) {
                m_plan.sections[i].order = text.toStdString();
                m_delay.start();
            });
            m_sections->setCellWidget(at, DetailColumn, order);
        } else if (section.kind == Kind::Selvedge) {
            auto* weave = new QComboBox;
            weave->setObjectName(u"sectionWeave%1"_s.arg(at));
            fillWeaveBox(*weave, m_workspace);
            selectWeave(*weave, section.weave);
            connect(weave, &QComboBox::activated, this, [this, i, weave] {
                // A weave of the library first has to be saved in the design.
                TextileData data = m_workspace.data();
                const std::string id = chosenWeave(*weave, m_workspace, data);
                const bool isKnown = m_workspace.data().hasWeave(id);
                if (isKnown)
                    m_plan.sections[i].weave = id;
                selectWeave(*weave, m_plan.sections[i].weave);
                if (isKnown)
                    m_delay.start();
                else
                    m_summary->setText(tr("Save the weave in the design first."));
            });
            m_sections->setCellWidget(at, DetailColumn, weave);
        }
    }
    if (row >= 0 && row < m_sections->rowCount())
        m_sections->selectRow(row);
}

QWidget* HarnessDialog::createReserved()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel(tr("Hooks without ends: empty ones, and those with a function of their own, such as weft selectors. "
                               "What a function needs is written in the manual of your machine."));
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addWidget(m_reserved, 1);
    layout->addWidget(rowButtons<ReservedHooks>(
        this, m_reserved, m_plan.reserved, u"reserved"_s,
        [this] { return ReservedHooks{{}, Content::Empty, std::min(HarnessMap(m_plan).hooks(), HarnessPlan::kMaxHooks - 1), 1, "plain", kBlack}; },
        [this] {
            showReserved();
            refresh();
        }));
    return page;
}

void HarnessDialog::showReserved()
{
    const int row = m_reserved->currentRow();
    m_reserved->setRowCount(0);
    m_reserved->setRowCount(static_cast<int>(m_plan.reserved.size()));
    for (std::size_t i = 0; i < m_plan.reserved.size(); ++i) {
        const int at = static_cast<int>(i);
        const ReservedHooks& entry = m_plan.reserved[i];
        auto* name = new QLineEdit(QString::fromStdString(entry.name));
        name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
        connect(name, &QLineEdit::textChanged, this, [this, i](const QString& text) { m_plan.reserved[i].name = boundedName(text).toStdString(); });
        m_reserved->setCellWidget(at, NameColumn, name);
        auto* content = new QComboBox;
        content->setObjectName(u"reservedContent%1"_s.arg(at));
        content->addItems({tr("Empty hook"), tr("Never"), tr("Always"), tr("As a weave"), tr("At picks of a colour")});
        content->setCurrentIndex(static_cast<int>(entry.content));
        connect(content, &QComboBox::activated, this, [this, i](int index) {
            m_plan.reserved[i].content = static_cast<Content>(index);
            QMetaObject::invokeMethod(this, [this] {
                showReserved();
                refresh();
            }, Qt::QueuedConnection);
        });
        m_reserved->setCellWidget(at, ContentColumn, content);
        QSpinBox* first = hookBox(1, HarnessPlan::kMaxHooks, entry.firstHook + 1, true);
        QSpinBox* hooks = hookBox(1, HarnessPlan::kMaxHooks, entry.hooks, true);
        connect(first, &QSpinBox::valueChanged, this, [this, i](int value) {
            m_plan.reserved[i].firstHook = value - 1;
            m_delay.start();
        });
        connect(hooks, &QSpinBox::valueChanged, this, [this, i](int value) {
            m_plan.reserved[i].hooks = value;
            m_delay.start();
        });
        m_reserved->setCellWidget(at, ReservedFirstColumn, first);
        m_reserved->setCellWidget(at, ReservedHooksColumn, hooks);
        if (entry.content == Content::Weave) {
            auto* weave = new QComboBox;
            fillWeaveBox(*weave, m_workspace);
            selectWeave(*weave, entry.weave);
            connect(weave, &QComboBox::activated, this, [this, i, weave] {
                TextileData data = m_workspace.data();
                const std::string id = chosenWeave(*weave, m_workspace, data);
                const bool isKnown = m_workspace.data().hasWeave(id);
                if (isKnown)
                    m_plan.reserved[i].weave = id;
                selectWeave(*weave, m_plan.reserved[i].weave);
                if (isKnown)
                    m_delay.start();
                else
                    m_summary->setText(tr("Save the weave in the design first."));
            });
            m_reserved->setCellWidget(at, ReservedDetailColumn, weave);
        } else if (entry.content == Content::WeftColor) {
            // The colours that the wefts of this design have.
            auto* color = new QComboBox;
            color->setObjectName(u"reservedColor%1"_s.arg(at));
            std::vector<Rgba8> colors{entry.color};
            for (int system = 0; system < m_workspace.data().weftSystems(); ++system) {
                for (const ThreadGroup& group : m_workspace.data().weftSystem(system).colors) {
                    if (std::find(colors.begin(), colors.end(), group.color) == colors.end())
                        colors.push_back(group.color);
                }
            }
            for (const Rgba8 item : colors) {
                QPixmap pixmap(16, 16);
                pixmap.fill(toQColor(item));
                color->addItem(pixmap, QString::fromStdString(toHex(item)));
            }
            connect(color, &QComboBox::activated, this, [this, i, colors](int index) {
                m_plan.reserved[i].color = colors[static_cast<std::size_t>(index)];
                m_delay.start();
            });
            m_reserved->setCellWidget(at, ReservedDetailColumn, color);
        }
    }
    if (row >= 0 && row < m_reserved->rowCount())
        m_reserved->selectRow(row);
}

QWidget* HarnessDialog::createLookup()
{
    auto* box = new QWidget;
    m_end = hookBox(1, HarnessPlan::kMaxEnds, 1, true);
    m_end->setObjectName(u"lookupEnd"_s);
    m_hook = hookBox(1, HarnessPlan::kMaxHooks, 1, true);
    m_hook->setObjectName(u"lookupHook"_s);
    m_found = new QLabel;
    m_found->setObjectName(u"lookupResult"_s);
    m_found->setWordWrap(true);
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new QLabel(tr("Look up end:")));
    layout->addWidget(m_end);
    layout->addWidget(new QLabel(tr("or hook:")));
    layout->addWidget(m_hook);
    layout->addWidget(m_found, 1);
    connect(m_end, &QSpinBox::valueChanged, this, &HarnessDialog::lookUpEnd);
    connect(m_hook, &QSpinBox::valueChanged, this, &HarnessDialog::lookUpHook);
    return box;
}

void HarnessDialog::lookUpEnd()
{
    if (!checkHarnessValues(m_plan))
        return;
    const HarnessMap map(m_plan);
    const int end = m_end->value() - 1;
    if (end >= map.ends()) {
        m_found->setText(tr("The cloth has only %1 ends.").arg(map.ends()));
        m_view->setMarkedHook(std::nullopt);
        return;
    }
    const int hook = map.hookOf(end);
    if (hook < 0) {
        m_found->setText(tr("End %1 has no hook.").arg(end + 1));
        m_view->setMarkedHook(std::nullopt);
        return;
    }
    const QSignalBlocker blocker(m_hook);
    m_hook->setValue(hook + 1);
    lookUpHook();
}

void HarnessDialog::lookUpHook()
{
    if (!checkHarnessValues(m_plan))
        return;
    const HarnessMap map(m_plan);
    const int hook = m_hook->value() - 1;
    if (hook >= map.hooks()) {
        m_found->setText(tr("The harness has only %1 hooks.").arg(map.hooks()));
        m_view->setMarkedHook(std::nullopt);
        return;
    }
    m_view->setMarkedHook(hook);
    const std::vector<int> ends = map.endsOf(hook);
    QStringList numbers;
    constexpr std::size_t kMaxListed = 12;
    for (std::size_t i = 0; i < std::min(ends.size(), kMaxListed); ++i)
        numbers << QString::number(ends[i] + 1);
    if (ends.size() > kMaxListed)
        numbers << u"…"_s;
    QString text = ends.empty() ? tr("Hook %1 lifts no end.").arg(hook + 1)
                                : tr("Hook %1 lifts the ends %2.").arg(hook + 1).arg(numbers.join(u", "_s));
    if (const int design = map.designEndOf(hook); design >= 0)
        text += u' ' + tr("It follows end %1 of the design.").arg(design + 1);
    m_found->setText(text);
}

void HarnessDialog::showLibrary()
{
    const QSignalBlocker blocker(m_library);
    m_library->clear();
    m_library->addItem(m_workspace.libraryHarnesses().isEmpty() ? tr("None saved yet") : tr("Choose…"));
    for (const LibraryHarness& item : m_workspace.libraryHarnesses())
        m_library->addItem(QString::fromStdString(item.plan.name), item.file);
}

void HarnessDialog::refresh()
{
    m_delay.stop();
    m_findings->clear();
    const Status valid = checkHarnessValues(m_plan);
    m_ok->setEnabled(valid.ok());
    if (!valid) {
        m_summary->setText(engineText(valid.error().message));
        m_view->setPlan({});
        return;
    }
    const HarnessMap map(m_plan);
    m_view->setPlan(m_plan);
    m_summary->setText(tr("%1 ends across the cloth, %2 cm. %3 hooks follow the design, which has %4 ends.")
                           .arg(map.ends())
                           .arg(QLocale().toString(map.ends() / m_workspace.data().endsPerCm, 'f', 1))
                           .arg(map.designHooks().size())
                           .arg(m_designEnds));
    for (const Finding& finding : checkHarness(m_plan, m_workspace.data(), m_designEnds)) {
        const QStyle::StandardPixmap icon = finding.severity == Severity::Error ? QStyle::SP_MessageBoxCritical
            : finding.severity == Severity::Warning                             ? QStyle::SP_MessageBoxWarning
                                                                                : QStyle::SP_MessageBoxInformation;
        new QListWidgetItem(style()->standardIcon(icon), findingText(finding), m_findings);
    }
    m_found->clear();
}

void HarnessDialog::saveToLibrary()
{
    refresh();
    if (!m_ok->isEnabled())
        return;
    if (m_plan.name.empty()) {
        m_summary->setText(tr("Give the plan a name first."));
        m_name->setFocus();
        return;
    }
    LibraryHarness entry{{}, m_plan};
    // Weaves are part of a design, so a plan for others can only name presets.
    for (HarnessSection& section : entry.plan.sections) {
        if (section.kind == Kind::Selvedge && !findWeavePreset(section.weave))
            section.weave = "plain";
    }
    for (ReservedHooks& reserved : entry.plan.reserved) {
        if (reserved.content == Content::Weave && !findWeavePreset(reserved.weave))
            reserved.weave = "plain";
    }
    for (const LibraryHarness& item : m_workspace.libraryHarnesses()) {
        if (item.plan.name == entry.plan.name)
            entry.file = item.file;
    }
    const QPointer<HarnessDialog> guard(this);
    if (!entry.file.isEmpty()
        && QMessageBox::question(this, tr("Save Harness Plan"),
                                 tr("“%1” already exists. Replace it?").arg(QString::fromStdString(entry.plan.name)))
            != QMessageBox::Yes)
        return;
    if (!guard)
        return;
    m_workspace.saveHarness(entry);
    if (!(entry.plan == m_plan))
        m_summary->setText(tr("Saved. Weaves of this design were replaced by plain weave in the library, because other designs do not have them."));
}

void HarnessDialog::deleteFromLibrary()
{
    const QString file = m_library->currentData().toString();
    if (file.isEmpty()) {
        m_summary->setText(tr("Choose a saved plan first."));
        return;
    }
    const QPointer<HarnessDialog> guard(this);
    if (QMessageBox::question(this, tr("Delete Harness Plan"),
                              tr("Delete “%1” from the library? This cannot be undone. Designs keep their copy.").arg(m_library->currentText()))
            == QMessageBox::Yes
        && guard)
        m_workspace.deleteHarness(file);
}

} // namespace loom::ui
