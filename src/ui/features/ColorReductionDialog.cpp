#include "ui/features/ColorReductionDialog.h"

#include "color_operations/ColorReduction.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/features/ColorReductionView.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kPresets[] = {2, 4, 8, 16, 32, 64, 128};
enum TableColumn { ColorColumn, ShareColumn, LockColumn, ColumnCount };

Rgba8 opaque(Rgba8 color) { return {color.r, color.g, color.b, 255}; }

} // namespace

ColorReductionDialog::ColorReductionDialog(FeatureHost& host, const DocumentState& state, QWidget* parent)
    : QDialog(parent)
    , m_host(host)
    , m_state(std::make_shared<const DocumentState>(state))
    , m_beforeView(new ColorReductionView(host.editor().viewStyle()))
    , m_afterView(new ColorReductionView(host.editor().viewStyle()))
    , m_beforeTitle(new QLabel(tr("Before")))
    , m_afterTitle(new QLabel(tr("After")))
    , m_problem(new QLabel)
    , m_task(this)
{
    setWindowTitle(tr("Reduce Colours"));
    setObjectName(u"colorReduction"_s);
    m_beforeView->setObjectName(u"before"_s);
    m_afterView->setObjectName(u"after"_s);
    m_beforeView->setState(m_state);
    m_afterView->setState(m_state);
    connect(m_beforeView, &ColorReductionView::viewMoved, this, [this] { m_afterView->follow(*m_beforeView); });
    connect(m_afterView, &ColorReductionView::viewMoved, this, [this] { m_beforeView->follow(*m_afterView); });
    m_problem->setObjectName(u"problem"_s);
    m_problem->setWordWrap(true);

    auto* zoomRow = new QHBoxLayout;
    const auto addZoomButton = [&](const QString& text, const QString& tip, auto action) {
        auto* button = new QToolButton;
        button->setText(text);
        button->setToolTip(tip);
        connect(button, &QToolButton::clicked, this, action);
        zoomRow->addWidget(button);
    };
    addZoomButton(u"−"_s, tr("Zoom out"),
                  [this] { m_beforeView->setZoom(ViewTransform::previousZoomStep(m_beforeView->view().zoom())); });
    addZoomButton(u"+"_s, tr("Zoom in"),
                  [this] { m_beforeView->setZoom(ViewTransform::nextZoomStep(m_beforeView->view().zoom())); });
    addZoomButton(tr("Fit"), tr("Show the whole design"), [this] { m_beforeView->fit(); });
    addZoomButton(tr("100 %"), tr("One design pixel per screen pixel"), [this] { m_beforeView->setZoom(1.0); });
    auto* hint = new QLabel(tr("Wheel: zoom. Drag: move both views."));
    hint->setEnabled(false);
    zoomRow->addWidget(hint);
    zoomRow->addStretch();

    auto* views = new QGridLayout;
    views->addWidget(m_beforeTitle, 0, 0);
    views->addWidget(m_afterTitle, 0, 1);
    views->addWidget(m_beforeView, 1, 0);
    views->addWidget(m_afterView, 1, 1);
    views->addLayout(zoomRow, 2, 0, 1, 2);
    views->setColumnStretch(0, 1);
    views->setColumnStretch(1, 1);
    views->setRowStretch(1, 1);

    auto* side = new QVBoxLayout;
    side->addWidget(createOptions());
    side->addWidget(createPalette(), 1);
    auto* content = new QHBoxLayout;
    content->addLayout(views, 1);
    content->addLayout(side);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_apply = buttons->button(QDialogButtonBox::Ok);
    m_apply->setText(tr("Apply"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(content, 1);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);
    resize(1080, 680);

    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, &ColorReductionDialog::calculate);
    scheduleGenerate();
}

ColorReductionDialog::~ColorReductionDialog() = default;

QWidget* ColorReductionDialog::createOptions()
{
    m_method = new QComboBox;
    m_method->setObjectName(u"method"_s);
    // The first one is meant for what this program is for: designs made of yarns.
    m_method->addItem(tr("Clearly different colours, for yarns"), u"distinct"_s);
    m_method->addItem(tr("Smallest visible difference"), u"kMeans"_s);
    m_method->addItem(tr("Even spread of colours"), u"medianCut"_s);
    m_method->addItem(tr("Palette of the design"), u"palette"_s);
    m_method->setItemData(m_method->findData(u"kMeans"_s), tr("k-means clustering in Lab"), Qt::ToolTipRole);
    m_method->setItemData(m_method->findData(u"distinct"_s), tr("Large areas with noise stay one colour; small areas of another colour keep theirs"), Qt::ToolTipRole);
    m_method->setItemData(m_method->findData(u"medianCut"_s), tr("Median cut: keeps rare but distinct colours better"), Qt::ToolTipRole);
    m_preset = new QComboBox;
    m_preset->setObjectName(u"preset"_s);
    for (const int preset : kPresets)
        m_preset->addItem(QString::number(preset), preset);
    m_preset->addItem(tr("Custom"), 0);
    m_count = new QSpinBox;
    m_count->setObjectName(u"count"_s);
    m_count->setRange(2, 256);
    m_count->setValue(16);
    m_preset->setCurrentIndex(m_preset->findData(16));
    m_existing = new QCheckBox(tr("Use only colours that occur in the design"));
    m_existing->setObjectName(u"existing"_s);
    m_existing->setChecked(true);
    m_dithering = new QComboBox;
    m_dithering->setObjectName(u"dithering"_s);
    m_dithering->addItem(tr("None"), u"none"_s);
    m_dithering->addItem(tr("Floyd-Steinberg"), u"floydSteinberg"_s);
    m_dithering->addItem(tr("Ordered"), u"ordered"_s);
    m_dithering->setToolTip(tr("Mixes palette colours pixel by pixel. Leave it off to keep edges clean."));
    m_stray = new QCheckBox(tr("Remove single stray pixels"));
    m_stray->setObjectName(u"stray"_s);
    m_hardTransparency = new QCheckBox(tr("Make partly transparent pixels opaque or clear"));
    m_layers = new QComboBox;
    m_layers->setObjectName(u"layers"_s);
    m_layers->addItem(tr("Current layer"), u"active"_s);
    m_layers->addItem(tr("All visible layers that are not locked"), u"all"_s);
    if (m_state->layers.size() == 1)
        m_layers->setEnabled(false);
    m_updatePalette = new QCheckBox(tr("Use the result as the design's palette"));
    m_updatePalette->setObjectName(u"updatePalette"_s);
    m_updatePalette->setChecked(true);

    auto* countRow = new QHBoxLayout;
    countRow->addWidget(m_preset, 1);
    countRow->addWidget(m_count, 1);
    auto* box = new QWidget;
    auto* form = new QFormLayout(box);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Method:"), m_method);
    form->addRow(tr("Colours:"), countRow);
    form->addRow(m_existing);
    form->addRow(tr("Dithering:"), m_dithering);
    form->addRow(m_stray);
    form->addRow(m_hardTransparency);
    form->addRow(tr("Change:"), m_layers);
    form->addRow(m_updatePalette);

    connect(m_method, &QComboBox::currentIndexChanged, this, [this] {
        const bool given = m_method->currentData().toString() == u"palette";
        for (QWidget* widget : std::initializer_list<QWidget*>{m_preset, m_count, m_existing})
            widget->setEnabled(!given);
        scheduleGenerate();
    });
    connect(m_preset, &QComboBox::activated, this, [this] {
        if (const int preset = m_preset->currentData().toInt(); preset > 0)
            m_count->setValue(preset);
        else
            m_count->setFocus();
    });
    connect(m_count, &QSpinBox::valueChanged, this, [this](int count) {
        const int preset = m_preset->findData(count);
        m_preset->setCurrentIndex(preset >= 0 ? preset : m_preset->findData(0));
        scheduleGenerate();
    });
    connect(m_existing, &QCheckBox::toggled, this, &ColorReductionDialog::scheduleGenerate);
    connect(m_layers, &QComboBox::currentIndexChanged, this, [this] {
        m_counts.reset();
        scheduleGenerate();
    });
    connect(m_dithering, &QComboBox::currentIndexChanged, this, [this] {
        m_stray->setEnabled(m_dithering->currentIndex() == 0);
        scheduleApply();
    });
    connect(m_stray, &QCheckBox::toggled, this, &ColorReductionDialog::scheduleApply);
    connect(m_hardTransparency, &QCheckBox::toggled, this, &ColorReductionDialog::scheduleApply);
    return box;
}

QWidget* ColorReductionDialog::createPalette()
{
    m_table = new QTableWidget(0, ColumnCount);
    m_table->setObjectName(u"palette"_s);
    m_table->setHorizontalHeaderLabels({tr("Colour"), tr("Share"), tr("Lock")});
    m_table->horizontalHeaderItem(LockColumn)->setToolTip(tr("Locked colours stay when the palette is calculated again."));
    m_table->horizontalHeader()->setSectionResizeMode(ColorColumn, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 8);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setShowGrid(false);
    m_table->setMinimumWidth(300);
    m_change = new QPushButton(tr("Change…"));
    m_change->setObjectName(u"change"_s);
    m_change->setAutoDefault(false);
    m_change->setToolTip(tr("Writes another colour in place of the selected one"));
    m_merge = new QPushButton(tr("Merge"));
    m_merge->setObjectName(u"merge"_s);
    m_merge->setAutoDefault(false);
    m_merge->setToolTip(tr("Turns the selected colours into the one that covers most"));
    auto* again = new QPushButton(tr("Calculate Again"));
    again->setObjectName(u"again"_s);
    again->setAutoDefault(false);
    again->setToolTip(tr("Discards your changes except for locked colours"));

    auto* row = new QHBoxLayout;
    row->addWidget(m_change);
    row->addWidget(m_merge);
    row->addStretch();
    row->addWidget(again);
    auto* box = new QWidget;
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_table, 1);
    layout->addLayout(row);

    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ColorReductionDialog::updateButtons);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int column) {
        if (column != LockColumn)
            changeSelected();
    });
    connect(m_table, &QTableWidget::itemChanged, this, [this](const QTableWidgetItem* item) {
        if (item->column() == LockColumn)
            setLocked(static_cast<std::size_t>(item->row()), item->checkState() == Qt::Checked);
    });
    connect(m_change, &QPushButton::clicked, this, &ColorReductionDialog::changeSelected);
    connect(m_merge, &QPushButton::clicked, this, &ColorReductionDialog::mergeSelected);
    connect(again, &QPushButton::clicked, this, &ColorReductionDialog::scheduleGenerate);
    return box;
}

void ColorReductionDialog::scheduleGenerate()
{
    m_generate = true;
    scheduleApply();
}

void ColorReductionDialog::scheduleApply()
{
    m_ready = false;
    m_task.cancel();
    m_delay.start();
    updateButtons();
}

ParamSet ColorReductionDialog::parameters() const
{
    std::vector<Rgba8> palette;
    std::vector<Rgba8> output;
    for (const Entry& entry : m_entries) {
        palette.push_back(entry.match);
        output.push_back(entry.output);
    }
    ParamSet p;
    p.set("method", "palette");
    p.setColors("palette", palette);
    if (output != palette)
        p.setColors("output", output);
    p.set("dithering", ParamValue(m_dithering->currentData().toString().toStdString()));
    p.set("removeStrayPixels", ParamValue(m_stray->isChecked() && m_dithering->currentIndex() == 0));
    p.set("hardTransparency", ParamValue(m_hardTransparency->isChecked()));
    p.set("updatePalette", ParamValue(m_updatePalette->isChecked()));
    p.set("layers", ParamValue(m_layers->currentData().toString().toStdString()));
    return p;
}

void ColorReductionDialog::calculate()
{
    const Operation* operation = m_host.operations().registry().find("colors.reduce");
    const bool allLayers = m_layers->currentData().toString() == u"all";
    std::vector<Entry> entries = m_entries;
    if (m_generate)
        std::erase_if(entries, [](const Entry& entry) { return !entry.locked; });
    QuantizeRequest request;
    const QString method = m_method->currentData().toString();
    const bool given = method == u"palette";
    request.method = method == u"medianCut" ? QuantizeMethod::MedianCut
        : method == u"distinct"             ? QuantizeMethod::Distinct
                                            : QuantizeMethod::KMeans;
    request.count = static_cast<std::size_t>(m_count->value());
    request.existingColorsOnly = m_existing->isChecked();

    m_afterTitle->setText(tr("After: calculating…"));
    m_problem->clear();
    m_task.start<Outcome>(
        [state = m_state, original = m_counts, operation, allLayers, given, generate = m_generate, request, entries,
         options = parameters()](const OperationContext& context) mutable -> Result<Outcome> {
            const Result<std::vector<LayerId>> layers = layersToRecolor(*state, allLayers);
            if (!layers)
                return layers.error();
            if (!original) {
                Result<ColorCounts> counts = countLayerColors(*state, layers.value(), true, context);
                if (!counts)
                    return counts.error();
                original = std::make_shared<const ColorCounts>(std::move(counts).value());
            }
            if (original->colors.empty())
                return Error{ErrorCode::InvalidArgument, "There are only transparent pixels."};
            if (generate) {
                std::vector<Rgba8> colors;
                if (given) {
                    for (const PaletteEntry& entry : state->palette.entries)
                        colors.push_back(opaque(entry.color));
                    if (colors.empty())
                        return Error{ErrorCode::InvalidArgument, "The design's palette is empty."};
                } else {
                    for (const Entry& entry : entries)
                        request.locked.push_back(entry.match);
                    request.count = std::max(request.count, request.locked.size());
                    request.cancelled = context.cancelled;
                    colors = quantize(original->colors, request);
                    if (context.isCancelled())
                        return cancelledError();
                }
                for (const Rgba8 color : colors) {
                    if (std::none_of(entries.begin(), entries.end(), [&](const Entry& e) { return e.match == color; }))
                        entries.push_back({color, color, false, 0});
                }
            }

            std::vector<Rgba8> palette;
            std::vector<Rgba8> output;
            for (const Entry& entry : entries) {
                palette.push_back(entry.match);
                output.push_back(entry.output);
            }
            options.setColors("palette", palette);
            options.setColors("output", output);
            Result<ParamSet> valid = validate(operation->parameters, options);
            if (!valid)
                return valid.error();
            Result<DocumentState> reduced = operation->run(*state, valid.value(), context);
            if (!reduced)
                return reduced.error();
            const Result<ColorCounts> counts = countLayerColors(reduced.value(), layers.value(), true, context);
            if (!counts)
                return counts.error();
            std::map<std::string, std::uint64_t> pixels;
            for (const ColorCount& entry : counts.value().colors)
                pixels[toHex(entry.color)] = entry.pixels;
            for (Entry& entry : entries) {
                const auto found = pixels.find(toHex(opaque(entry.output)));
                entry.pixels = found == pixels.end() ? 0 : found->second;
            }
            return Outcome{original, std::move(entries),
                           std::make_shared<const DocumentState>(std::move(reduced).value()),
                           counts.value().colors.size()};
        },
        [this](Result<Outcome> result) {
            if (result) {
                show(std::move(result).value());
                return;
            }
            m_problem->setText(engineText(result.error().message));
            m_afterTitle->setText(tr("After"));
            m_afterView->setState(m_state);
            m_entries.clear();
            showEntries();
        });
}

void ColorReductionDialog::show(Outcome outcome)
{
    m_generate = false;
    m_ready = true;
    m_counts = outcome.original;
    // Locks may have been set while this was being calculated.
    for (const Entry& shown : m_entries) {
        const auto same = std::ranges::find(outcome.entries, shown.match, &Entry::match);
        if (same != outcome.entries.end())
            same->locked = shown.locked;
    }
    m_entries = std::move(outcome.entries);
    m_afterView->setState(outcome.state);
    const QLocale locale;
    m_beforeTitle->setText(tr("Before: %1 colours").arg(locale.toString(static_cast<qulonglong>(m_counts->colors.size()))));
    m_afterTitle->setText(tr("After: %1 colours").arg(locale.toString(static_cast<qulonglong>(outcome.colors))));
    showEntries();
}

void ColorReductionDialog::showEntries()
{
    const std::vector<std::size_t> selected = selectedRows();
    const QSignalBlocker block(m_table);
    m_table->clearSelection();
    m_table->setRowCount(static_cast<int>(m_entries.size()));
    const QLocale locale;
    const double total = m_counts ? double(std::max<std::uint64_t>(1, m_counts->colored)) : 1.0;
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
        const Entry& entry = m_entries[i];
        const int row = static_cast<int>(i);
        const QString hex = QString::fromStdString(toHex(opaque(entry.output)));
        auto* color = new QTableWidgetItem(hex);
        color->setData(Qt::DecorationRole, toQColor(opaque(entry.output)));
        if (entry.output != entry.match) {
            const QString before = QString::fromStdString(toHex(entry.match));
            color->setText(tr("%1 (was %2)").arg(hex, before));
        }
        auto* share = new QTableWidgetItem(locale.toString(100.0 * double(entry.pixels) / total, 'f', 2) + u" %"_s);
        share->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto* lock = new QTableWidgetItem;
        lock->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        lock->setBackground(QWidget::palette().window()); // an empty box would hardly show on the dark base
        lock->setCheckState(entry.locked ? Qt::Checked : Qt::Unchecked);
        m_table->setItem(row, ColorColumn, color);
        m_table->setItem(row, ShareColumn, share);
        m_table->setItem(row, LockColumn, lock);
    }
    m_table->resizeColumnToContents(ShareColumn);
    m_table->resizeColumnToContents(LockColumn);
    // Still selected after an edit, but not when it is another palette.
    for (const std::size_t row : selected) {
        if (row < m_entries.size())
            m_table->selectionModel()->select(m_table->model()->index(static_cast<int>(row), 0),
                                              QItemSelectionModel::Select | QItemSelectionModel::Rows);
    }
    updateButtons();
}

void ColorReductionDialog::updateButtons()
{
    const std::size_t selected = selectedRows().size();
    // Not while a new palette is on its way, which would replace the edit.
    m_change->setEnabled(selected == 1 && !m_generate);
    m_merge->setEnabled(selected >= 2 && !m_generate);
    if (m_apply)
        m_apply->setEnabled(m_ready && !m_entries.empty());
}

std::vector<std::size_t> ColorReductionDialog::selectedRows() const
{
    std::vector<std::size_t> rows;
    for (const QModelIndex& index : m_table->selectionModel()->selectedRows())
        rows.push_back(static_cast<std::size_t>(index.row()));
    std::sort(rows.begin(), rows.end());
    return rows;
}

void ColorReductionDialog::changeSelected()
{
    const std::vector<std::size_t> rows = selectedRows();
    if (rows.size() != 1 || rows[0] >= m_entries.size() || m_generate)
        return;
    const Rgba8 match = m_entries[rows[0]].match;
    const QColor chosen = QColorDialog::getColor(toQColor(m_entries[rows[0]].output), this, tr("Change Colour"));
    // A calculation may have finished while the dialog was open.
    const auto entry = std::find_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.match == match; });
    if (!chosen.isValid() || entry == m_entries.end())
        return;
    entry->output = opaque(fromQColor(chosen));
    showEntries();
    scheduleApply();
}

void ColorReductionDialog::mergeSelected()
{
    const std::vector<std::size_t> rows = selectedRows();
    if (rows.size() < 2 || rows.back() >= m_entries.size())
        return;
    const std::size_t largest = *std::max_element(
        rows.begin(), rows.end(), [this](std::size_t x, std::size_t y) { return m_entries[x].pixels < m_entries[y].pixels; });
    for (const std::size_t row : rows)
        m_entries[row].output = m_entries[largest].output;
    showEntries();
    scheduleApply();
}

void ColorReductionDialog::setLocked(std::size_t row, bool locked)
{
    if (row < m_entries.size())
        m_entries[row].locked = locked;
}

} // namespace loom::ui
