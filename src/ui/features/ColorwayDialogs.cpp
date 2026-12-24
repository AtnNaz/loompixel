#include "ui/features/ColorwayDialogs.h"

#include "ui/EngineText.h"
#include "ui/features/ColorwaySwatches.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {

// --------------------------------------------------- ColorwayGenerateDialog

ColorwayGenerateDialog::ColorwayGenerateDialog(std::vector<ColorMapping> base, const QString& baseName,
                                               std::vector<Palette> palettes, QWidget* parent)
    : QDialog(parent)
    , m_base(std::move(base))
    , m_palettes(std::move(palettes))
    , m_form(new QFormLayout)
    , m_method(new QComboBox)
    , m_count(new QSpinBox)
    , m_strength(new QSpinBox)
    , m_palette(new QComboBox)
    , m_seed(new QSpinBox)
    , m_preview(new QListWidget)
    , m_problem(new QLabel)
{
    setWindowTitle(tr("Generate Colourways"));
    m_method->setObjectName(QStringLiteral("method"));
    m_method->addItem(tr("Turn the hues"), static_cast<int>(VariationMethod::RotateHue));
    m_method->addItem(tr("Change lightness and saturation"), static_cast<int>(VariationMethod::ChangeTone));
    m_method->addItem(tr("Exchange the colours with each other"), static_cast<int>(VariationMethod::Permute));
    if (!m_palettes.empty())
        m_method->addItem(tr("Use the colours of a palette"), static_cast<int>(VariationMethod::MatchLightness));
    m_count->setObjectName(QStringLiteral("count"));
    m_count->setRange(1, 24);
    m_count->setValue(4);
    m_strength->setRange(5, 100);
    m_strength->setValue(40);
    m_strength->setSuffix(tr("%"));
    m_palette->setObjectName(QStringLiteral("palette"));
    for (const Palette& palette : m_palettes)
        m_palette->addItem(QString::fromStdString(palette.name));
    m_palette->setToolTip(tr("Dark colours of the design get dark colours of the palette, light ones light ones."));
    m_seed->setObjectName(QStringLiteral("seed"));
    m_seed->setRange(1, 999999);
    m_seed->setToolTip(tr("The same number always gives the same colourways."));
    auto* next = new QToolButton;
    next->setText(tr("Try Another"));
    connect(next, &QToolButton::clicked, this, [this] { m_seed->setValue(m_seed->value() % m_seed->maximum() + 1); });
    auto* seedRow = new QHBoxLayout;
    seedRow->addWidget(m_seed, 1);
    seedRow->addWidget(next);
    m_problem->setWordWrap(true);
    m_preview->setSelectionMode(QAbstractItemView::NoSelection);
    m_preview->setIconSize({360, 22});
    m_preview->setMinimumSize(390, 170);

    auto* start = new QLabel(baseName);
    start->setWordWrap(true);
    m_form->addRow(tr("Start from:"), start);
    m_form->addRow(tr("Method:"), m_method);
    m_form->addRow(tr("Strength:"), m_strength);
    m_form->addRow(tr("Palette:"), m_palette);
    m_form->addRow(tr("Number of colourways:"), m_count);
    m_form->addRow(tr("Variation:"), seedRow);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_accept = buttons->button(QDialogButtonBox::Ok);
    m_accept->setText(tr("Create"));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(m_form);
    layout->addWidget(m_preview, 1);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);

    connect(m_method, &QComboBox::currentIndexChanged, this, &ColorwayGenerateDialog::regenerate);
    connect(m_palette, &QComboBox::currentIndexChanged, this, &ColorwayGenerateDialog::regenerate);
    for (QSpinBox* box : {m_count, m_strength, m_seed})
        connect(box, &QSpinBox::valueChanged, this, &ColorwayGenerateDialog::regenerate);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    regenerate();
}

void ColorwayGenerateDialog::regenerate()
{
    VariationSettings settings;
    settings.method = static_cast<VariationMethod>(m_method->currentData().toInt());
    settings.count = m_count->value();
    settings.seed = static_cast<std::uint32_t>(m_seed->value());
    settings.strength = m_strength->value() / 100.0;
    if (const int index = m_palette->currentIndex(); index >= 0) {
        for (const PaletteEntry& entry : m_palettes[static_cast<std::size_t>(index)].entries)
            settings.source.push_back(entry.color);
    }
    m_form->setRowVisible(m_strength, settings.method == VariationMethod::ChangeTone);
    m_form->setRowVisible(m_palette, settings.method == VariationMethod::MatchLightness);

    Result<std::vector<std::vector<ColorMapping>>> generated = generateVariations(m_base, settings);
    m_results = generated ? std::move(generated).value() : std::vector<std::vector<ColorMapping>>();
    m_preview->clear();
    for (const std::vector<ColorMapping>& mappings : m_results) {
        std::vector<Rgba8> colors;
        for (const ColorMapping& mapping : mappings)
            colors.push_back(mapping.to);
        new QListWidgetItem(colorStrip(colors, m_preview->iconSize(), *this), QString(), m_preview);
    }
    if (!generated)
        m_problem->setText(engineText(generated.error().message));
    else if (static_cast<int>(m_results.size()) < settings.count)
        m_problem->setText(tr("There are no more than these %1 possibilities.").arg(m_results.size()));
    else
        m_problem->clear();
    m_accept->setEnabled(!m_results.empty());
}

// ----------------------------------------------------- ColorwayExportDialog

ColorwayExportDialog::ColorwayExportDialog(const DocumentState& state, const QString& baseName, const QString& directory,
                                           QWidget* parent)
    : QDialog(parent)
    , m_baseName(baseName)
    , m_colorways(state.colorways)
    , m_list(new QListWidget)
    , m_images(new QCheckBox(tr("A PNG image in full size for each")))
    , m_sheet(new QCheckBox(tr("One contact sheet with all of them")))
    , m_size(new QSpinBox)
    , m_directory(new QLineEdit(QDir::toNativeSeparators(directory)))
{
    setWindowTitle(tr("Export Colourways"));
    const auto add = [this](const QString& name) {
        auto* item = new QListWidgetItem(name, m_list);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
    };
    add(tr("Original"));
    for (const Colorway& colorway : m_colorways)
        add(QString::fromStdString(colorway.name));
    m_images->setObjectName(QStringLiteral("images"));
    m_images->setChecked(true);
    m_sheet->setObjectName(QStringLiteral("contactSheet"));
    m_sheet->setChecked(true);
    m_size->setRange(64, 2000);
    m_size->setValue(400);
    m_size->setSuffix(tr(" px"));
    m_directory->setObjectName(QStringLiteral("directory"));
    auto* browse = new QPushButton(tr("Browse…"));
    browse->setAutoDefault(false);
    auto* directoryRow = new QHBoxLayout;
    directoryRow->addWidget(m_directory, 1);
    directoryRow->addWidget(browse);
    auto* form = new QFormLayout;
    form->addRow(tr("Thumbnails in the contact sheet:"), m_size);
    form->addRow(tr("Folder:"), directoryRow);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_accept = buttons->button(QDialogButtonBox::Ok);
    m_accept->setText(tr("Export"));
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_images);
    layout->addWidget(m_sheet);
    layout->addLayout(form);
    layout->addWidget(buttons);
    setMinimumWidth(460);

    connect(browse, &QPushButton::clicked, this, [this] {
        const QString chosen = QFileDialog::getExistingDirectory(this, tr("Folder for the Pictures"), m_directory->text());
        if (!chosen.isEmpty())
            m_directory->setText(QDir::toNativeSeparators(chosen));
    });
    connect(m_list, &QListWidget::itemChanged, this, &ColorwayExportDialog::updateButtons);
    connect(m_images, &QCheckBox::toggled, this, &ColorwayExportDialog::updateButtons);
    connect(m_sheet, &QCheckBox::toggled, this, &ColorwayExportDialog::updateButtons);
    connect(m_directory, &QLineEdit::textChanged, this, &ColorwayExportDialog::updateButtons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    updateButtons();
}

void ColorwayExportDialog::updateButtons()
{
    const ColorwayExport chosen = request();
    m_size->setEnabled(chosen.contactSheet);
    m_accept->setEnabled((chosen.includeOriginal || !chosen.colorways.empty()) && (chosen.images || chosen.contactSheet)
                         && !chosen.directory.isEmpty());
}

ColorwayExport ColorwayExportDialog::request() const
{
    ColorwayExport result;
    result.includeOriginal = m_list->item(0)->checkState() == Qt::Checked;
    for (std::size_t i = 0; i < m_colorways.size(); ++i) {
        if (m_list->item(static_cast<int>(i) + 1)->checkState() == Qt::Checked)
            result.colorways.push_back(m_colorways[i].id);
    }
    result.originalName = tr("Original");
    result.contactSheetName = tr("contact sheet");
    result.baseName = m_baseName;
    result.directory = QDir::fromNativeSeparators(m_directory->text().trimmed());
    result.images = m_images->isChecked();
    result.contactSheet = m_sheet->isChecked();
    result.thumbnailSize = m_size->value();
    return result;
}

void ColorwayExportDialog::done(int result)
{
    if (result == Accepted) {
        ColorwayExport chosen = request();
        if (!QFileInfo(chosen.directory).isDir()) {
            QMessageBox::warning(this, windowTitle(), tr("The folder does not exist. Choose another one."));
            return;
        }
        chosen.state.colorways = m_colorways; // the file names depend on them
        const QStringList files = colorwayFiles(chosen);
        const auto existing = std::count_if(files.begin(), files.end(), [](const QString& f) { return QFileInfo::exists(f); });
        if (existing > 0
            && QMessageBox::question(this, windowTitle(),
                                     tr("%n file(s) in this folder have the same names. Replace them?", nullptr,
                                        static_cast<int>(existing)))
                != QMessageBox::Yes)
            return;
    }
    QDialog::done(result);
}

} // namespace loom::ui
