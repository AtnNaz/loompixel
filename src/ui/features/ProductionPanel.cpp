#include "ui/features/ProductionPanel.h"

#include "files/SaveFile.h"
#include "production/PileStorage.h"
#include "reports/ReportContent.h"
#include "reports/ReportText.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/ProductionWidgets.h"

#include <QAction>
#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using namespace loom::production;

enum YarnColumn { YarnName, YarnCount, YarnUnit, YarnPrice, YarnColumns };
enum ColorColumn { ColorCode, ColorShare, ColorYarn, ColorColumns };
enum ResultColumn { ResultName, ResultValue, ResultSource, ResultColumns };
constexpr int kFormulaRole = Qt::UserRole;
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kIdRole = Qt::UserRole + 2;

QIcon colorIcon(Rgba8 color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(toQColor(color));
    return pixmap;
}

QString yarnTitle(const Yarn& yarn)
{
    const QString name = QString::fromStdString(yarn.name).simplified();
    return name.isEmpty() ? ProductionPanel::tr("Yarn %1").arg(yarn.id) : name;
}

template <typename E>
void addChoice(QComboBox& box, const QString& text, E value)
{
    box.addItem(text, static_cast<int>(value));
}
template <typename E>
E chosen(const QComboBox& box)
{
    return static_cast<E>(box.currentData().toInt());
}
template <typename E>
void choose(QComboBox& box, E value)
{
    box.setCurrentIndex(box.findData(static_cast<int>(value)));
}

/// Keeps cells of a table readable and its rows compact.
void prepareTable(QTableWidget& table, const QStringList& titles)
{
    table.setColumnCount(static_cast<int>(titles.size()));
    table.setHorizontalHeaderLabels(titles);
    table.verticalHeader()->hide();
    table.verticalHeader()->setDefaultSectionSize(table.fontMetrics().height() + 10);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setWordWrap(false);
}

/// The frames of a pile carpet as they are stored, or nothing.
std::string storedPile(const DocumentState& state)
{
    const auto found = state.extensions.find(kPileExtension);
    return found == state.extensions.end() ? std::string() : found->second.str();
}

} // namespace

ProductionPanel::ProductionPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent), m_host(host), m_count(this), m_files(this)
{
    m_profileButton = new QToolButton;
    m_profileButton->setObjectName(u"production.profiles"_s);
    m_profileButton->setText(tr("Profiles"));
    m_profileButton->setToolTip(tr("Saved sets of construction, yarns and parameters"));
    m_profileButton->setPopupMode(QToolButton::InstantPopup);
    m_profileMenu = new QMenu(this);
    m_profileButton->setMenu(m_profileMenu);
    m_export = new QToolButton;
    m_export->setObjectName(u"production.export"_s);
    m_export->setText(tr("Export CSV…"));
    m_problem = new QLabel;
    m_problem->setObjectName(u"production.problem"_s);
    m_problem->setWordWrap(true);
    m_problem->hide();

    m_pages = new QTabWidget;
    m_pages->setObjectName(u"production.pages"_s);
    m_pages->addTab(createYarnPage(), tr("Yarns"));
    m_pages->addTab(createConstructionPage(), tr("Construction"));
    m_pages->addTab(createResultPage(), tr("Results"));

    auto* top = new QHBoxLayout;
    top->addWidget(m_profileButton);
    top->addStretch();
    top->addWidget(m_export);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_problem);
    layout->addWidget(m_pages, 1);

    m_refreshSoon.setSingleShot(true);
    m_refreshSoon.setInterval(0);
    connect(&m_refreshSoon, &QTimer::timeout, this, &ProductionPanel::refresh);
    // Drawing goes on in quick strokes; count when there is a pause.
    m_countSoon.setSingleShot(true);
    m_countSoon.setInterval(300);
    connect(&m_countSoon, &QTimer::timeout, this, &ProductionPanel::count);
    connect(m_export, &QToolButton::clicked, this, &ProductionPanel::askForCsvFile);
    rebuildProfileMenu();

    m_host.onSessionChanged(this, [this](DocumentSession* session) { setSession(session); });
    m_host.onDocumentChanged(this, [this](DocumentSession&, const DocumentChange& change) {
        if (!change.pixels.isEmpty() || change.canvasSize || change.layers || change.palette)
            m_stale = true;
        if (change.extensions && m_session && storedPile(m_session->document().state()) != m_countedPile) {
            m_stale = true; // the frames decide about tufts and dead yarn
            m_countSoon.start();
        }
        if (m_stale && (!change.pixels.isEmpty() || change.canvasSize || change.layers || change.palette || change.history))
            m_countSoon.start();
        if (change.extensions || change.properties)
            m_refreshSoon.start();
    });
}

// ------------------------------------------------------------------- pages

QWidget* ProductionPanel::createYarnPage()
{
    m_yarns = new QTableWidget;
    m_yarns->setObjectName(u"production.yarns"_s);
    prepareTable(*m_yarns, {tr("Yarn"), tr("Count"), tr("Unit"), tr("Price/kg")});
    m_yarns->horizontalHeader()->setSectionResizeMode(YarnName, QHeaderView::Stretch);
    // The panel is often no wider than this table's titles.
    const QFontMetrics metrics = m_yarns->fontMetrics();
    m_yarns->horizontalHeader()->setMinimumSectionSize(metrics.horizontalAdvance(u"00000"_s));
    m_yarns->setColumnWidth(YarnCount, metrics.horizontalAdvance(u"0000000"_s));
    m_yarns->setColumnWidth(YarnPrice, metrics.horizontalAdvance(u"0000000"_s));
    m_yarns->horizontalHeaderItem(YarnPrice)->setToolTip(tr("Price per kilogram, in the currency below"));
    m_yarns->horizontalHeaderItem(YarnCount)->setToolTip(tr("For plied yarn enter the resulting count: Nm 28/2 is Nm 14."));
    m_yarns->setMinimumHeight(110);
    auto* add = new QToolButton;
    add->setObjectName(u"production.addYarn"_s);
    add->setText(tr("Add Yarn"));
    m_removeYarn = new QToolButton;
    m_removeYarn->setObjectName(u"production.removeYarn"_s);
    m_removeYarn->setText(tr("Remove"));
    m_removeYarn->setEnabled(false);
    m_currency = new QLineEdit;
    m_currency->setObjectName(u"production.currency"_s);
    m_currency->setMaxLength(8);
    m_currency->setMaximumWidth(80);
    m_currency->setPlaceholderText(tr("Currency"));
    m_currency->setToolTip(tr("Currency of the prices, for example EUR"));

    m_colors = new QTableWidget;
    m_colors->setObjectName(u"production.colors"_s);
    prepareTable(*m_colors, {tr("Colour"), tr("Share"), tr("Yarn")});
    m_colors->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_colors->horizontalHeader()->setSectionResizeMode(ColorYarn, QHeaderView::Stretch);
    m_colors->setMinimumHeight(140);
    m_colorHint = new QLabel(tr("With several colours selected, a choice applies to all of them."));
    m_colorHint->setWordWrap(true);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(m_removeYarn);
    buttons->addStretch();
    buttons->addWidget(m_currency);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(m_yarns, 2);
    layout->addLayout(buttons);
    layout->addWidget(m_colors, 3);
    layout->addWidget(m_colorHint);

    connect(add, &QToolButton::clicked, this, &ProductionPanel::addYarn);
    connect(m_removeYarn, &QToolButton::clicked, this, &ProductionPanel::removeYarn);
    connect(m_yarns, &QTableWidget::cellChanged, this, &ProductionPanel::yarnCellEdited);
    connect(m_yarns, &QTableWidget::itemSelectionChanged, this,
            [this] { m_removeYarn->setEnabled(!m_yarns->selectionModel()->selectedRows().isEmpty()); });
    connect(m_currency, &QLineEdit::editingFinished, this, [this] {
        const std::string currency = limited(m_currency->text().simplified().toStdString(), 16);
        edit("Currency", [&](ProductionData& data) { data.currency = currency; });
    });
    return page;
}

NumberEdit* ProductionPanel::createNumber(const char* key)
{
    const NumberField& field = numberField(key);
    auto* box = new NumberEdit;
    box->setObjectName(u"production."_s + QString::fromLatin1(key));
    box->setLimits(field.minimum, field.maximum, field.whole);
    box->setToolTip(engineText(field.help));
    connect(box, &NumberEdit::valueEdited, this, [this, box, member = field.member, label = std::string(field.label)] {
        edit(label, [&](ProductionData& data) { data.*member = box->value(); });
    });
    m_numbers[key] = box;
    return box;
}

void ProductionPanel::addNumber(QFormLayout& form, const char* key)
{
    const NumberField& field = numberField(key);
    const QString unit = engineText(field.unit);
    form.addRow(engineText(field.label) + (unit.isEmpty() ? QString() : u" ("_s + unit + u')') + u':', createNumber(key));
}

QComboBox* ProductionPanel::addYarnChoice(QFormLayout& form, const QString& label, YarnId ProductionData::*member,
                                          const char* undoName)
{
    auto* box = new QComboBox;
    form.addRow(label, box);
    connect(box, &QComboBox::activated, this, [this, box, member, undoName] {
        edit(undoName, [&](ProductionData& data) { data.*member = box->currentData().toUInt(); });
    });
    return box;
}

QWidget* ProductionPanel::createConstructionPage()
{
    auto* page = new QWidget;
    m_form = new QFormLayout(page);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_form->setRowWrapPolicy(QFormLayout::WrapLongRows);

    const auto addCombo = [this](const QString& label, const QString& name) {
        auto* box = new QComboBox;
        box->setObjectName(name);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(12);
        if (!label.isEmpty())
            m_form->addRow(label, box);
        return box;
    };
    m_construction = addCombo(tr("Construction:"), u"production.construction"_s);
    addChoice(*m_construction, tr("Not entered"), Construction::Unspecified);
    addChoice(*m_construction, tr("Pile carpet"), Construction::PileCarpet);
    addChoice(*m_construction, tr("Tufted"), Construction::Tufted);
    addChoice(*m_construction, tr("Flat woven"), Construction::FlatWoven);
    addChoice(*m_construction, tr("Other"), Construction::Other);

    m_tuftSource = addCombo(tr("Tufts or knots:"), u"production.tuftSource"_s);
    addChoice(*m_tuftSource, tr("Enter the density"), TuftSource::Entered);
    addChoice(*m_tuftSource, tr("One per pixel"), TuftSource::Pixels);
    m_tuftUnit = addCombo({}, u"production.tuftUnit"_s);
    addChoice(*m_tuftUnit, tr("per m²"), AreaDensityUnit::PerSquareMetre);
    addChoice(*m_tuftUnit, tr("per dm²"), AreaDensityUnit::PerSquareDecimetre);
    addChoice(*m_tuftUnit, tr("per cm²"), AreaDensityUnit::PerSquareCentimetre);
    addChoice(*m_tuftUnit, tr("per in²"), AreaDensityUnit::PerSquareInch);
    m_tuftRow = new QWidget;
    auto* density = new QHBoxLayout(m_tuftRow);
    density->setContentsMargins(0, 0, 0, 0);
    density->addWidget(createNumber("tuftDensity"), 1);
    density->addWidget(m_tuftUnit);
    m_form->addRow(tr("Density:"), m_tuftRow);

    m_lengthMethod = addCombo(tr("Yarn length:"), u"production.lengthMethod"_s);
    addChoice(*m_lengthMethod, tr("From the pile height"), LengthMethod::PileGeometry);
    addChoice(*m_lengthMethod, tr("Entered per tuft"), LengthMethod::PerTuft);
    addChoice(*m_lengthMethod, tr("Entered per area"), LengthMethod::PerArea);
    for (const char* key : {"pileHeight", "backLength", "lengthPerTuft", "lengthPerArea", "warpDensity", "warpCrimp"})
        addNumber(*m_form, key);
    m_warpYarn = addYarnChoice(*m_form, tr("Warp yarn:"), &ProductionData::warpYarn, "Warp Yarn");
    m_warpYarn->setObjectName(u"production.warpYarn"_s);
    addNumber(*m_form, "weftDensity");
    addNumber(*m_form, "weftCrimp");
    m_weftYarn = addYarnChoice(*m_form, tr("Weft yarn:"), &ProductionData::weftYarn, "Weft Yarn");
    m_weftYarn->setObjectName(u"production.weftYarn"_s);
    addNumber(*m_form, "pieces");
    addNumber(*m_form, "waste");
    m_notes = new QPlainTextEdit;
    m_notes->setObjectName(u"production.notes"_s);
    m_notes->setTabChangesFocus(true);
    m_notes->setFixedHeight(m_notes->fontMetrics().height() * 5);
    m_notes->installEventFilter(this);
    m_form->addRow(tr("Production notes:"), m_notes);

    connect(m_construction, &QComboBox::activated, this, [this] {
        edit("Construction", [&](ProductionData& data) { data.construction = chosen<Construction>(*m_construction); });
    });
    connect(m_tuftSource, &QComboBox::activated, this, [this] {
        edit("Tufts or Knots", [&](ProductionData& data) { data.tuftSource = chosen<TuftSource>(*m_tuftSource); });
    });
    connect(m_tuftUnit, &QComboBox::activated, this, [this] {
        edit("Tufts or Knots", [&](ProductionData& data) { data.tuftUnit = chosen<AreaDensityUnit>(*m_tuftUnit); });
    });
    connect(m_lengthMethod, &QComboBox::activated, this, [this] {
        edit("Yarn Length", [&](ProductionData& data) { data.lengthMethod = chosen<LengthMethod>(*m_lengthMethod); });
    });
    for (QComboBox* box : page->findChildren<QComboBox*>())
        box->installEventFilter(this);
    return page;
}

QWidget* ProductionPanel::createResultPage()
{
    m_results = new QTreeWidget;
    m_results->setObjectName(u"production.results"_s);
    m_results->setHeaderLabels({tr("Quantity"), tr("Value"), tr("Source")});
    m_results->setMinimumHeight(200);
    m_results->setUniformRowHeights(true);
    m_results->setIndentation(12);
    m_results->header()->setStretchLastSection(false);
    m_results->header()->setSectionResizeMode(ResultName, QHeaderView::Stretch);
    m_results->header()->setSectionResizeMode(ResultValue, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(ResultSource, QHeaderView::ResizeToContents);
    m_results->installEventFilter(this);
    m_formula = new QLabel(tr("Select a value to see its formula."));
    m_formula->setObjectName(u"production.formula"_s);
    m_formula->setWordWrap(true);
    m_formula->setTextFormat(Qt::PlainText);
    m_formula->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_warnings = new QLabel;
    m_warnings->setObjectName(u"production.warnings"_s);
    m_warnings->setWordWrap(true);
    m_warnings->setTextFormat(Qt::PlainText);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(m_results, 1);
    layout->addWidget(m_formula);
    layout->addWidget(m_warnings);
    connect(m_results, &QTreeWidget::currentItemChanged, this, &ProductionPanel::showFormula);
    connect(m_results, &QTreeWidget::itemExpanded, this,
            [this](QTreeWidgetItem* item) { m_expanded.insert(item->data(0, kPathRole).toString()); });
    connect(m_results, &QTreeWidget::itemCollapsed, this,
            [this](QTreeWidgetItem* item) { m_expanded.remove(item->data(0, kPathRole).toString()); });
    m_expanded = {u"design"_s, u"construction"_s, u"yarns"_s, u"totals"_s};
    return page;
}

// -------------------------------------------------------------- document

void ProductionPanel::setSession(DocumentSession* session)
{
    if (session == m_session)
        return;
    if (isAncestorOf(focusWidget()) && m_session)
        commitFocusedEditor(); // still belongs to the previous design
    m_count.cancel();
    m_countSoon.stop();
    m_session = session;
    m_measurement.reset();
    m_stale = true;
    for (const auto& [key, box] : m_numbers)
        box->reset();
    refresh();
    count();
}

void ProductionPanel::edit(const std::string& undoName, const std::function<void(ProductionData&)>& change)
{
    if (m_loading || !m_session)
        return;
    if (m_session->isBusy()) {
        m_host.showStatus(tr("Wait until the running operation has finished."));
        m_refreshSoon.start();
        return;
    }
    m_session->prepareForEdit();
    Document& document = m_session->document();
    const Result<ProductionData> before = productionData(document.state());
    if (!before)
        return;
    ProductionData after = before.value();
    change(after);
    if (after != before.value()) {
        DocumentState next = document.snapshot();
        setProductionData(next, after);
        if (!document.apply(std::move(next), undoName))
            m_host.showStatus(tr("The design cannot be changed while it is being drawn on."));
    }
    m_refreshSoon.start(); // also shows the old value again if the new one was not accepted
}

void ProductionPanel::refresh()
{
    m_refreshSoon.stop();
    QString problem;
    m_data = {};
    if (m_session) {
        if (Result<ProductionData> data = productionData(m_session->document().state()))
            m_data = std::move(data).value();
        else
            problem = engineText(data.error().message);
    }
    m_problem->setText(problem);
    m_problem->setVisible(!problem.isEmpty());
    m_pages->setEnabled(m_session && problem.isEmpty());
    m_profileButton->setEnabled(m_session && problem.isEmpty() && !m_files.isRunning());

    m_loading = true;
    showInputs();
    showYarns();
    showColors();
    m_loading = false;
    showResults();
}

void ProductionPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    count();
    if (!m_files.isRunning())
        runOnProfiles([] { return okStatus(); }, {});
}

void ProductionPanel::count()
{
    if (!m_session || !isVisible() || !m_stale || m_session->document().isEditing())
        return; // comes back when shown, or when the stroke ends
    m_countSoon.stop();
    m_stale = false;
    m_countedPile = storedPile(m_session->document().state());
    m_count.start<Measurement>(
        [state = m_session->document().snapshot()](const OperationContext& context) { return measureDesign(state, context); },
        [this](Result<Measurement> result) {
            m_measurement.reset();
            if (result)
                m_measurement = std::move(result).value();
            else
                m_host.showStatus(engineText(result.error().message));
            refresh();
        });
    showResults();
}

bool ProductionPanel::isUpToDate() const
{
    return m_measurement && !m_stale && !m_count.isRunning() && !m_refreshSoon.isActive();
}

bool ProductionPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_notes && event->type() == QEvent::FocusOut) {
        const std::string notes = limited(m_notes->toPlainText().toStdString(), kMaxNotes);
        edit("Production Notes", [&](ProductionData& data) { data.notes = notes; });
    }
    // In a narrow panel the source is named with the formula below instead.
    if (watched == m_results && event->type() == QEvent::Resize)
        m_results->setColumnHidden(ResultSource, m_results->width() < m_results->fontMetrics().averageCharWidth() * 60);
    // Scrolling the panel must not change what the pointer happens to pass.
    if (event->type() == QEvent::Wheel && qobject_cast<QComboBox*>(watched)) {
        event->ignore();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

// ------------------------------------------------------------------ inputs

void ProductionPanel::fillYarnChoice(QComboBox& box, const QString& none) const
{
    const QSignalBlocker block(box);
    const QVariant before = box.currentData();
    box.clear();
    box.addItem(none, kNoChoice);
    for (const Yarn& yarn : m_data.yarns)
        box.addItem(yarnTitle(yarn), yarn.id);
    box.setCurrentIndex(std::max(0, box.findData(before)));
}

void ProductionPanel::showInputs()
{
    choose(*m_construction, m_data.construction);
    choose(*m_tuftSource, m_data.tuftSource);
    choose(*m_tuftUnit, m_data.tuftUnit);
    choose(*m_lengthMethod, m_data.lengthMethod);
    for (const NumberField& field : numberFields()) {
        if (const auto it = m_numbers.find(field.key); it != m_numbers.end())
            it->second->setValue(m_data.*field.member);
    }
    for (const auto& [box, yarn] : {std::pair{m_warpYarn, m_data.warpYarn}, std::pair{m_weftYarn, m_data.weftYarn}}) {
        fillYarnChoice(*box, tr("Not chosen"));
        box->setCurrentIndex(std::max(0, box->findData(yarn)));
    }
    if (const QString notes = QString::fromStdString(m_data.notes); !m_notes->hasFocus() && notes != m_notes->toPlainText())
        m_notes->setPlainText(notes);
    if (!m_currency->isModified() || !m_currency->hasFocus())
        m_currency->setText(QString::fromStdString(m_data.currency));

    const bool pile = m_data.construction != Construction::FlatWoven;
    // With frames the tufts follow from the design.
    const bool framed = pile && m_measurement && m_measurement->pile;
    m_form->setRowVisible(m_tuftSource, pile && !framed);
    m_form->setRowVisible(m_tuftRow, pile && !framed && m_data.tuftSource == TuftSource::Entered);
    m_form->setRowVisible(m_numbers["pileHeight"], pile && m_data.lengthMethod == LengthMethod::PileGeometry);
    m_form->setRowVisible(m_numbers["backLength"], pile && m_data.lengthMethod == LengthMethod::PileGeometry);
    m_form->setRowVisible(m_numbers["lengthPerTuft"], pile && m_data.lengthMethod == LengthMethod::PerTuft);
    m_form->setRowVisible(m_numbers["lengthPerArea"], m_data.lengthMethod == LengthMethod::PerArea);
}

void ProductionPanel::showYarns()
{
    if (m_data.yarns == m_shownYarns && m_yarns->rowCount() == static_cast<int>(m_shownYarns.size()))
        return;
    m_shownYarns = m_data.yarns;
    const int current = m_yarns->currentRow();
    m_yarns->setRowCount(0);
    m_yarns->setRowCount(static_cast<int>(m_data.yarns.size()));
    int row = 0;
    for (const Yarn& yarn : m_data.yarns) {
        const auto number = [](std::optional<double> value) {
            auto* item = new QTableWidgetItem(value ? plainNumber(*value) : QString());
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            return item;
        };
        auto* name = new QTableWidgetItem(QString::fromStdString(yarn.name));
        name->setData(kIdRole, yarn.id);
        m_yarns->setItem(row, YarnName, name);
        m_yarns->setItem(row, YarnCount, number(yarn.density));
        m_yarns->setItem(row, YarnPrice, number(yarn.pricePerKg));
        auto* unit = new QComboBox;
        addChoice(*unit, tr("tex"), DensityUnit::Tex);
        addChoice(*unit, tr("dtex"), DensityUnit::Dtex);
        addChoice(*unit, tr("denier"), DensityUnit::Denier);
        addChoice(*unit, tr("Nm"), DensityUnit::Nm);
        addChoice(*unit, tr("Ne"), DensityUnit::Ne);
        choose(*unit, yarn.unit);
        unit->installEventFilter(this);
        connect(unit, &QComboBox::activated, this, [this, unit, id = yarn.id] {
            edit("Yarn Count", [&](ProductionData& data) {
                for (Yarn& entry : data.yarns) {
                    if (entry.id == id)
                        entry.unit = chosen<DensityUnit>(*unit);
                }
            });
        });
        m_yarns->setCellWidget(row, YarnUnit, unit);
        ++row;
    }
    m_yarns->resizeColumnToContents(YarnUnit);
    if (current >= 0 && row > 0)
        m_yarns->selectRow(std::min(current, row - 1));
    m_shownColors.clear(); // their choices list the yarns
    m_colors->setRowCount(0);
}

void ProductionPanel::yarnCellEdited(int row, int column)
{
    if (m_loading)
        return;
    const QTableWidgetItem* name = m_yarns->item(row, YarnName);
    const QTableWidgetItem* cell = m_yarns->item(row, column);
    if (!name || !cell)
        return;
    const YarnId id = name->data(kIdRole).toUInt();
    const QString text = cell->text().trimmed();
    std::optional<double> number;
    if (column != YarnName && !text.isEmpty()) {
        number = parseNumber(text);
        const bool valid = number && (column == YarnCount ? *number > 0.0 && *number <= kMaxYarnDensity
                                                          : *number >= 0.0 && *number <= kMaxPrice);
        if (!valid) {
            m_host.showStatus(tr("“%1” is not a valid number here.").arg(text));
            m_shownYarns.clear(); // shows the previous value again
            m_refreshSoon.start();
            return;
        }
    }
    edit(column == YarnName ? "Yarn Name" : column == YarnCount ? "Yarn Count" : "Yarn Price", [&](ProductionData& data) {
        for (Yarn& yarn : data.yarns) {
            if (yarn.id != id)
                continue;
            if (column == YarnName)
                yarn.name = limited(text.toStdString(), kMaxYarnName);
            else if (column == YarnCount)
                yarn.density = number;
            else
                yarn.pricePerKg = number;
        }
    });
}

void ProductionPanel::addYarn()
{
    if (m_data.yarns.size() >= kMaxYarns)
        return m_host.showStatus(tr("A design can have at most %1 yarns.").arg(kMaxYarns));
    edit("Add Yarn", [](ProductionData& data) {
        Yarn yarn;
        yarn.id = data.nextYarnId();
        yarn.name = tr("Yarn %1").arg(yarn.id).toStdString();
        data.yarns.push_back(std::move(yarn));
    });
    refresh();
    m_yarns->selectRow(m_yarns->rowCount() - 1);
}

void ProductionPanel::removeYarn()
{
    std::vector<YarnId> ids;
    for (const QModelIndex& index : m_yarns->selectionModel()->selectedRows())
        ids.push_back(m_yarns->item(index.row(), YarnName)->data(kIdRole).toUInt());
    if (ids.empty())
        return;
    edit("Remove Yarn", [&](ProductionData& data) {
        for (const YarnId id : ids)
            data.removeYarn(id);
    });
}

void ProductionPanel::showColors()
{
    const std::vector<MeasuredColor> colors = m_measurement ? m_measurement->colors : std::vector<MeasuredColor>();
    if (colors != m_shownColors || m_colors->rowCount() != static_cast<int>(colors.size())) {
        m_shownColors = colors;
        m_colors->setRowCount(0);
        m_colors->setRowCount(static_cast<int>(colors.size()));
        const double total = m_measurement ? double(m_measurement->totalPixels()) : 1.0;
        for (int row = 0; row < m_colors->rowCount(); ++row) {
            const MeasuredColor& color = colors[static_cast<std::size_t>(row)];
            const QString hex = QString::fromStdString(toHex(color.color));
            auto* code = new QTableWidgetItem(colorIcon(color.color),
                                              color.name.empty() ? hex : QString::fromStdString(color.name));
            code->setToolTip(hex);
            m_colors->setItem(row, ColorCode, code);
            auto* share = new QTableWidgetItem(QLocale().toString(100.0 * double(color.pixels) / total, 'f', 2) + u" %"_s);
            share->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_colors->setItem(row, ColorShare, share);
            auto* yarn = new QComboBox;
            yarn->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            yarn->installEventFilter(this);
            fillYarnChoice(*yarn, tr("Not assigned"));
            yarn->insertItem(1, tr("No yarn (ground shows)"), kNoYarn);
            connect(yarn, &QComboBox::activated, this,
                    [this, yarn, row] { assignYarn(row, yarn->currentData().toUInt()); });
            m_colors->setCellWidget(row, ColorYarn, yarn);
        }
        m_colors->resizeColumnToContents(ColorCode);
    }
    for (int row = 0; row < m_colors->rowCount(); ++row) {
        auto* box = qobject_cast<QComboBox*>(m_colors->cellWidget(row, ColorYarn));
        const YarnId yarn = m_data.yarnFor(colors[static_cast<std::size_t>(row)].color).value_or(kNoChoice);
        box->setCurrentIndex(std::max(0, box->findData(yarn)));
    }
    m_colorHint->setVisible(m_colors->rowCount() > 1);
}

void ProductionPanel::assignYarn(int row, YarnId yarn)
{
    std::vector<Rgba8> colors;
    const auto add = [&](int index) {
        if (index >= 0 && index < static_cast<int>(m_shownColors.size()))
            colors.push_back(m_shownColors[static_cast<std::size_t>(index)].color);
    };
    if (m_colors->selectionModel()->isRowSelected(row, {})) {
        for (const QModelIndex& index : m_colors->selectionModel()->selectedRows())
            add(index.row());
    } else {
        add(row);
    }
    edit("Assign Yarn", [&](ProductionData& data) {
        for (const Rgba8 color : colors)
            data.assign(color, yarn == kNoChoice ? std::nullopt : std::optional<YarnId>(yarn));
    });
}

// ----------------------------------------------------------------- results

void ProductionPanel::showResults()
{
    const QString current = m_results->currentItem() ? m_results->currentItem()->data(0, kPathRole).toString() : QString();
    const QSignalBlocker block(m_results);
    m_results->clear();
    m_result = {};
    m_export->setEnabled(m_session && m_problem->isHidden() && !m_exporting);
    if (!m_measurement || !m_session) {
        m_warnings->setText(m_session ? tr("Counting colours…") : QString());
        m_formula->clear();
        return;
    }
    m_measurement->properties = m_session->document().state().properties; // changes without a new count
    const QLocale locale;
    m_result = analyzeProduction(*m_measurement, m_data, locale.decimalPoint().toStdString());

    const auto group = [&](const QString& path, const QString& title) {
        auto* item = new QTreeWidgetItem(m_results, {title});
        item->setData(0, kPathRole, path);
        item->setFirstColumnSpanned(true);
        return item;
    };
    const auto add = [&](QTreeWidgetItem* parent, const QString& path, const QString& title, const Quantity& quantity) {
        auto* item = new QTreeWidgetItem(parent, {title, reports::quantityText(quantity, locale), engineText(kindLabel(quantity.kind))});
        QStringList note{reports::formulaText(quantity.formula)};
        for (const std::string& missing : quantity.missing)
            note << engineText(missing);
        note.removeAll(QString());
        const QString kind = engineText(kindLabel(quantity.kind));
        const QString text = note.isEmpty() ? kind : kind + u": "_s + note.join(u"; "_s);
        item->setData(0, kFormulaRole, text);
        item->setData(0, kPathRole, parent->data(0, kPathRole).toString() + u'/' + path);
        item->setTextAlignment(ResultValue, Qt::AlignRight | Qt::AlignVCenter);
        for (int column = 0; column < ResultColumns; ++column)
            item->setToolTip(column, text);
        return item;
    };
    const auto measured = [](double value, const std::string& unit = {}) {
        Quantity quantity;
        quantity.kind = ValueKind::Measured;
        quantity.value = value;
        quantity.unit = unit;
        return quantity;
    };

    const ProductionResult& r = m_result;
    QTreeWidgetItem* design = group(u"design"_s, tr("Design"));
    add(design, u"width"_s, tr("Width"), r.width);
    add(design, u"height"_s, tr("Height"), r.height);
    add(design, u"area"_s, tr("Area"), r.area);
    add(design, u"columns"_s, tr("Pixels across"), measured(m_measurement->size.width))
        ->setText(ResultValue, locale.toString(m_measurement->size.width));
    add(design, u"rows"_s, tr("Pixels down"), measured(m_measurement->size.height))
        ->setText(ResultValue, locale.toString(m_measurement->size.height));
    add(design, u"colors"_s, tr("Colours"), measured(double(m_measurement->distinctColors)))
        ->setText(ResultValue, locale.toString(static_cast<qulonglong>(m_measurement->distinctColors)));
    add(design, u"layers"_s, tr("Layers"), measured(double(m_measurement->layers)))
        ->setText(ResultValue, locale.toString(static_cast<qulonglong>(m_measurement->layers)));
    const double empty = 100.0 * double(m_measurement->transparent) / double(std::max<std::uint64_t>(1, m_measurement->totalPixels()));
    add(design, u"empty"_s, tr("Empty"), measured(empty, "%"))->setText(ResultValue, locale.toString(empty, 'f', 2) + u" %"_s);

    QTreeWidgetItem* construction = group(u"construction"_s, tr("Construction"));
    if (m_data.construction != Construction::FlatWoven) {
        add(construction, u"tuftsPerArea"_s, tr("Tufts per area"), r.tuftsPerArea);
        add(construction, u"tufts"_s, tr("Tufts per piece"), r.tufts);
        add(construction, u"perTuft"_s, tr("Yarn per tuft"), r.lengthPerTuft);
    }
    add(construction, u"perArea"_s, tr("Yarn per area"), r.lengthPerArea);
    add(construction, u"warp"_s, tr("Warp per piece"), r.warpLength);
    add(construction, u"weft"_s, tr("Weft per piece"), r.weftLength);

    QTreeWidgetItem* colors = group(u"colors"_s, tr("Colours"));
    for (const ColorResult& color : r.colors) {
        if (color.dead)
            continue; // below, on its own
        const QString hex = QString::fromStdString(toHex(color.color));
        Quantity share = measured(color.share * 100.0, "%");
        share.formula = color.area.formula;
        QTreeWidgetItem* item = add(colors, color.others ? u"others"_s : hex,
                                    color.others       ? tr("Other colours")
                                    : color.name.empty() ? hex
                                                         : QString::fromStdString(color.name),
                                    share);
        item->setText(ResultValue, locale.toString(color.share * 100.0, 'f', 2) + u" %"_s);
        if (!color.others)
            item->setIcon(0, colorIcon(color.color));
        add(item, u"area"_s, tr("Area"), color.area);
        add(item, u"length"_s, tr("Length per piece"), color.length);
        add(item, u"mass"_s, tr("Mass per piece"), color.mass);
    }

    if (std::any_of(r.colors.begin(), r.colors.end(), [](const ColorResult& color) { return color.dead; })) {
        QTreeWidgetItem* dead = group(u"dead"_s, tr("Dead yarn"));
        for (const ColorResult& color : r.colors) {
            if (!color.dead)
                continue;
            const QString hex = QString::fromStdString(toHex(color.color));
            QTreeWidgetItem* item = add(dead, hex, hex, color.length);
            item->setIcon(0, colorIcon(color.color));
            add(item, u"mass"_s, tr("Mass per piece"), color.mass);
        }
    }

    QTreeWidgetItem* yarns = group(u"yarns"_s, tr("Yarns"));
    for (const YarnResult& yarn : r.yarns) {
        QTreeWidgetItem* item = add(yarns, QString::number(yarn.yarn), yarnTitle(*m_data.findYarn(yarn.yarn)), yarn.orderMass);
        add(item, u"tex"_s, tr("Linear density"), yarn.tex);
        add(item, u"length"_s, tr("Length per piece"), yarn.length);
        add(item, u"mass"_s, tr("Mass per piece"), yarn.mass);
        add(item, u"orderLength"_s, tr("Length to order"), yarn.orderLength);
        add(item, u"orderMass"_s, tr("Mass to order"), yarn.orderMass);
        add(item, u"cost"_s, tr("Cost"), yarn.cost);
    }

    QTreeWidgetItem* totals = group(u"totals"_s, tr("Totals"));
    add(totals, u"face"_s, tr("Face yarn per piece"), r.faceMass);
    add(totals, u"mass"_s, tr("All yarn per piece"), r.mass);
    add(totals, u"perArea"_s, tr("All yarn per area"), r.massPerArea);
    add(totals, u"orderMass"_s, tr("Mass to order"), r.orderMass);
    add(totals, u"cost"_s, tr("Cost"), r.cost);

    const std::function<void(QTreeWidgetItem*)> restore = [&](QTreeWidgetItem* item) {
        const QString path = item->data(0, kPathRole).toString();
        item->setExpanded(m_expanded.contains(path));
        if (path == current)
            m_results->setCurrentItem(item);
        for (int i = 0; i < item->childCount(); ++i)
            restore(item->child(i));
    };
    for (int i = 0; i < m_results->topLevelItemCount(); ++i)
        restore(m_results->topLevelItem(i));
    showFormula();

    QStringList warnings;
    if (m_stale || m_count.isRunning())
        warnings << tr("Counting colours…");
    constexpr std::size_t kMostWarnings = 8;
    for (std::size_t i = 0; i < std::min(r.warnings.size(), kMostWarnings); ++i) {
        const QString text = engineText(r.warnings[i].text);
        warnings << u"• "_s + (r.warnings[i].argument.empty() ? text : text.arg(QString::fromStdString(r.warnings[i].argument)));
    }
    if (r.warnings.size() > kMostWarnings)
        warnings << tr("…and %1 more").arg(r.warnings.size() - kMostWarnings);
    m_warnings->setText(warnings.join(u'\n'));
}

void ProductionPanel::showFormula()
{
    const QTreeWidgetItem* item = m_results->currentItem();
    const QString text = item ? item->data(0, kFormulaRole).toString() : QString();
    m_formula->setText(text.isEmpty() ? tr("Select a value to see its formula.") : text);
}

void ProductionPanel::askForCsvFile()
{
    commitFocusedEditor();
    if (!m_session)
        return;
    QString path = QFileDialog::getSaveFileName(window(), tr("Export Production Data"),
                                                m_host.lastDirectory() + u"/production.csv"_s,
                                                tr("Comma-separated values (*.csv)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += u".csv"_s;
    m_host.rememberDirectory(path);
    exportCsv(path);
}

void ProductionPanel::exportCsv(const QString& path)
{
    if (!m_session || m_exporting)
        return;
    m_exporting = true;
    // Counts again: the panel may be hidden and its results out of date. A file
    // task, because quitting waits for those.
    m_host.fileTasks().runTask(
        tr("Exporting %1").arg(QFileInfo(path).fileName()), this,
        [state = m_session->document().snapshot(), path]() -> Status {
            const Result<ProductionData> data = productionData(state);
            if (!data)
                return data.error();
            const Result<Measurement> design = measureDesign(state, {});
            if (!design)
                return design.error();
            const std::string csv = productionCsv(design.value(), data.value(), analyzeProduction(design.value(), data.value()));
            SaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(csv.data(), static_cast<qint64>(csv.size())) < 0 || !file.commit())
                return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
            return okStatus();
        },
        [this, path](const Status& status) {
            m_exporting = false;
            m_export->setEnabled(m_session && m_problem->isHidden());
            const QString name = QFileInfo(path).fileName();
            if (status)
                m_host.showStatus(tr("Exported %1").arg(name));
            else
                m_host.showError(tr("“%1” could not be written.").arg(name), engineText(status.error().message));
        });
    m_export->setEnabled(false);
}

// ---------------------------------------------------------------- profiles

void ProductionPanel::runOnProfiles(std::function<Status()> work, const QString& done)
{
    if (m_files.isRunning())
        return;
    // Whether the work succeeded comes back beside the new list.
    struct Outcome {
        Status status = okStatus();
        QList<ProductionProfile> profiles;
    };
    m_files.start<Outcome>(
        [work = std::move(work)](const OperationContext&) -> Result<Outcome> {
            Outcome outcome;
            outcome.status = work();
            outcome.profiles = loadProfiles(profileDirectory());
            return outcome;
        },
        [this, done](Result<Outcome> result) {
            m_profileButton->setEnabled(m_session && m_problem->isHidden());
            if (!result)
                return m_host.showError(tr("The profiles could not be used."), engineText(result.error().message));
            m_profiles = result.value().profiles;
            rebuildProfileMenu();
            if (!result.value().status)
                m_host.showError(tr("The profile could not be changed."), engineText(result.value().status.error().message));
            else if (!done.isEmpty())
                m_host.showStatus(done);
        });
    m_profileButton->setEnabled(false);
}

void ProductionPanel::rebuildProfileMenu()
{
    m_profileMenu->clear();
    for (const ProductionProfile& profile : std::as_const(m_profiles)) {
        QString label = profile.name;
        QAction* action = m_profileMenu->addAction(label.replace(u'&', u"&&"_s));
        action->setObjectName(u"production.loadProfile"_s);
        connect(action, &QAction::triggered, this, [this, profile] {
            edit("Load Production Profile", [&](ProductionData& data) { data = withProfile(data, profile.data); });
            m_host.showStatus(tr("Loaded the profile “%1”").arg(profile.name));
        });
    }
    if (m_profiles.isEmpty())
        m_profileMenu->addAction(tr("No profiles yet"))->setEnabled(false);
    m_profileMenu->addSeparator();
    QAction* save = m_profileMenu->addAction(tr("Save as Profile…"));
    save->setObjectName(u"production.saveProfile"_s);
    connect(save, &QAction::triggered, this, &ProductionPanel::saveAsProfile);
    QMenu* remove = m_profileMenu->addMenu(tr("Delete Profile"));
    remove->setEnabled(!m_profiles.isEmpty());
    for (const ProductionProfile& profile : std::as_const(m_profiles)) {
        QString label = profile.name;
        QAction* action = remove->addAction(label.replace(u'&', u"&&"_s));
        action->setObjectName(u"production.deleteProfile"_s);
        connect(action, &QAction::triggered, this, [this, profile] {
            if (QMessageBox::question(window(), tr("Delete Profile"), tr("Delete the profile “%1”? This cannot be undone.").arg(profile.name))
                != QMessageBox::Yes)
                return;
            runOnProfiles(
                [path = profile.file]() -> Status {
                    QFile file(path);
                    if (file.exists() && !file.remove())
                        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
                    return okStatus();
                },
                tr("Deleted the profile “%1”").arg(profile.name));
        });
    }
}

void ProductionPanel::saveAsProfile()
{
    commitFocusedEditor();
    refresh(); // takes in what was just applied
    if (!m_session)
        return;
    bool accepted = false;
    const QString name = QInputDialog::getText(window(), tr("Save as Profile"),
                                               tr("Name of the profile. Pieces and notes are not part of it:"),
                                               QLineEdit::Normal, {}, &accepted)
                             .simplified();
    if (!accepted || name.isEmpty())
        return;
    const bool exists = std::any_of(m_profiles.cbegin(), m_profiles.cend(), [&name](const ProductionProfile& profile) {
        return profile.name.compare(name, Qt::CaseInsensitive) == 0;
    });
    if (exists
        && QMessageBox::question(window(), tr("Save as Profile"), tr("Replace the profile “%1”?").arg(name)) != QMessageBox::Yes)
        return;
    runOnProfiles([name, data = m_data] { return saveProfile(profileDirectory(), name, data); },
                  tr("Saved the profile “%1”").arg(name));
}

} // namespace loom::ui
