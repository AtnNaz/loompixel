#include "ui/features/MacroBatchDialog.h"

#include "fileio/ImageFile.h"
#include "files/SaveFile.h"
#include "macros/MacroTemplates.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

enum Column { FileColumn, StatusColumn, OutputColumn, DetailsColumn, ColumnCount };

template <typename T>
QVariant dataOf(T value)
{
    return static_cast<int>(value);
}

void select(QComboBox& box, const QVariant& data) { box.setCurrentIndex(std::max(0, box.findData(data))); }

} // namespace

MacroBatchDialog::MacroBatchDialog(FeatureHost& host, const MacroLibrary& library, QWidget* parent)
    : QDialog(parent)
    , m_host(host)
    , m_library(library)
    , m_source(new QGroupBox(tr("Input")))
    , m_target(new QGroupBox(tr("Output")))
    , m_inputs(new QListWidget)
    , m_removeInput(new QPushButton(tr("&Remove")))
    , m_subfolders(new QCheckBox(tr("Include sub&folders")))
    , m_macro(new QComboBox)
    , m_output(new QLineEdit)
    , m_keepSubfolders(new QCheckBox(tr("Create the same subfolders")))
    , m_format(new QComboBox)
    , m_quality(new QSpinBox)
    , m_fileName(new QLineEdit)
    , m_example(new QLabel)
    , m_collisions(new QComboBox)
    , m_replaceInputs(new QCheckBox(tr("Input files may be replaced by their own result")))
    , m_table(new QTableWidget(0, ColumnCount))
    , m_progress(new QProgressBar)
    , m_message(new QLabel)
    , m_start(new QPushButton(tr("&Start")))
    , m_stop(new QPushButton(tr("S&top")))
    , m_log(new QPushButton(tr("Save &Log…")))
{
    setObjectName(u"batchDialog"_s);
    setWindowTitle(tr("Batch Processing"));
    m_inputs->setObjectName(u"batchInputs"_s);
    m_inputs->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_inputs->setTextElideMode(Qt::ElideMiddle);
    m_inputs->setMinimumHeight(70);
    m_subfolders->setObjectName(u"batchSubfolders"_s);
    m_macro->setObjectName(u"batchMacro"_s);
    m_output->setObjectName(u"batchOutput"_s);
    m_keepSubfolders->setObjectName(u"batchKeepSubfolders"_s);
    m_format->setObjectName(u"batchFormat"_s);
    m_quality->setObjectName(u"batchQuality"_s);
    m_fileName->setObjectName(u"batchFileName"_s);
    m_example->setObjectName(u"batchExample"_s);
    m_collisions->setObjectName(u"batchCollisions"_s);
    m_replaceInputs->setObjectName(u"batchReplaceInputs"_s);
    m_table->setObjectName(u"batchResults"_s);
    m_progress->setObjectName(u"batchProgress"_s);
    m_message->setObjectName(u"batchMessage"_s);
    m_start->setObjectName(u"batchStart"_s);
    m_stop->setObjectName(u"batchStop"_s);
    m_log->setObjectName(u"batchLog"_s);

    m_format->addItem(tr("PNG image"), dataOf(BatchFormat::Png));
    if (isImageFormatAvailable(ImageFormat::Tiff))
        m_format->addItem(tr("TIFF image"), dataOf(BatchFormat::Tiff));
    m_format->addItem(tr("JPEG image"), dataOf(BatchFormat::Jpeg));
    m_format->addItem(tr("BMP image"), dataOf(BatchFormat::Bmp));
    m_format->addItem(tr("LoomPixel project"), dataOf(BatchFormat::Project));
    m_quality->setRange(1, 100);
    m_quality->setPrefix(tr("Quality "));
    m_quality->setToolTip(tr("JPEG changes colours slightly and adds new ones. Use PNG or TIFF when exact colours matter."));
    m_fileName->setToolTip(tr("{name}: name of the input file\n{index}: number of the file, with leading zeros\n"
                              "{macro}: name of the macro\n{date}: today's date, such as 2026-12-31"));
    m_collisions->addItem(tr("Add a number to the new name"), dataOf(CollisionPolicy::Number));
    m_collisions->addItem(tr("Skip the file"), dataOf(CollisionPolicy::Skip));
    m_collisions->addItem(tr("Replace the existing file"), dataOf(CollisionPolicy::Overwrite));
    m_table->setHorizontalHeaderLabels({tr("File"), tr("Result"), tr("Written to"), tr("Details")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setMinimumHeight(140);
    m_message->setWordWrap(true);
    m_progress->setRange(0, 1000);
    m_progress->setTextVisible(false);

    auto* addFilesButton = new QPushButton(tr("&Add Files…"));
    auto* addFolderButton = new QPushButton(tr("Add F&older…"));
    auto* inputButtons = new QVBoxLayout;
    inputButtons->addWidget(addFilesButton);
    inputButtons->addWidget(addFolderButton);
    inputButtons->addWidget(m_removeInput);
    inputButtons->addStretch();
    auto* inputRow = new QHBoxLayout;
    inputRow->addWidget(m_inputs, 1);
    inputRow->addLayout(inputButtons);
    auto* source = new QVBoxLayout(m_source);
    source->addLayout(inputRow);
    source->addWidget(m_subfolders);

    auto* browse = new QPushButton(tr("&Browse…"));
    auto* outputRow = new QHBoxLayout;
    outputRow->addWidget(m_output, 1);
    outputRow->addWidget(browse);
    auto* formatRow = new QHBoxLayout;
    formatRow->addWidget(m_format, 1);
    formatRow->addWidget(m_quality);
    auto* target = new QFormLayout(m_target);
    target->addRow(tr("Macro:"), m_macro);
    target->addRow(tr("Folder:"), outputRow);
    target->addRow({}, m_keepSubfolders);
    target->addRow(tr("Format:"), formatRow);
    target->addRow(tr("File name:"), m_fileName);
    target->addRow({}, m_example);
    target->addRow(tr("If a file exists:"), m_collisions);
    target->addRow({}, m_replaceInputs);

    auto* close = new QPushButton(tr("&Close"));
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_log);
    bottom->addStretch();
    bottom->addWidget(m_start);
    bottom->addWidget(m_stop);
    bottom->addWidget(close);
    for (QPushButton* button : findChildren<QPushButton*>())
        button->setAutoDefault(false);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_source);
    layout->addWidget(m_target);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_progress);
    layout->addWidget(m_message);
    layout->addLayout(bottom);
    resize(720, 720);

    connect(addFilesButton, &QPushButton::clicked, this, &MacroBatchDialog::addFiles);
    connect(addFolderButton, &QPushButton::clicked, this, &MacroBatchDialog::addFolder);
    connect(m_removeInput, &QPushButton::clicked, this, [this] {
        qDeleteAll(m_inputs->selectedItems());
        updateState();
    });
    connect(browse, &QPushButton::clicked, this, &MacroBatchDialog::chooseOutput);
    connect(m_start, &QPushButton::clicked, this, &MacroBatchDialog::start);
    connect(m_stop, &QPushButton::clicked, this, &MacroBatchDialog::cancel);
    connect(m_log, &QPushButton::clicked, this, &MacroBatchDialog::saveLog);
    connect(close, &QPushButton::clicked, this, &MacroBatchDialog::reject);
    connect(m_inputs, &QListWidget::itemSelectionChanged, this, &MacroBatchDialog::updateState);
    for (QComboBox* box : {m_macro, m_format, m_collisions})
        connect(box, &QComboBox::currentIndexChanged, this, &MacroBatchDialog::updateState);
    for (QLineEdit* edit : {m_output, m_fileName})
        connect(edit, &QLineEdit::textChanged, this, &MacroBatchDialog::updateState);
    for (QCheckBox* box : {m_subfolders, m_keepSubfolders, m_replaceInputs})
        connect(box, &QCheckBox::toggled, this, &MacroBatchDialog::updateState);

    connect(&m_library, &MacroLibrary::changed, this, &MacroBatchDialog::refreshMacros);
    connect(&m_runner, &BatchRunner::filesFound, this, &MacroBatchDialog::showFiles);
    connect(&m_runner, &BatchRunner::fileStarted, this, [this](int index) {
        m_table->item(index, StatusColumn)->setText(tr("Working…"));
        m_table->scrollToItem(m_table->item(index, FileColumn));
        m_message->setText(tr("File %1 of %2").arg(index + 1).arg(m_runner.files().size()));
    });
    connect(&m_runner, &BatchRunner::fileFinished, this,
            [this](int index) { showResult(index, m_runner.results().back()); });
    connect(&m_runner, &BatchRunner::progressChanged, this,
            [this](double fraction) { m_progress->setValue(static_cast<int>(fraction * 1000.0)); });
    connect(&m_runner, &BatchRunner::finished, this, &MacroBatchDialog::showFinished);

    loadPreferences();
    refreshMacros();
}

// ----------------------------------------------------------------- settings

void MacroBatchDialog::refreshMacros()
{
    const QString chosen = selectedMacro();
    {
        const QSignalBlocker blocker(m_macro);
        m_macro->clear();
        m_macro->addItem(tr("None – convert the files only"), QString());
        for (const MacroEntry& entry : m_library.entries()) {
            if (entry.problem.isEmpty())
                m_macro->addItem(entry.macro.name, entry.id);
        }
        m_macro->insertSeparator(m_macro->count());
        for (const MacroTemplate& entry : macroTemplates())
            m_macro->addItem(tr("Template: %1").arg(entry.macro.name), entry.id);
        select(*m_macro, chosen);
    }
    updateState();
}

QString MacroBatchDialog::selectedMacro() const { return m_macro->currentData().toString(); }

void MacroBatchDialog::selectMacro(const QString& id)
{
    if (!isRunning())
        select(*m_macro, id);
}

void MacroBatchDialog::addInputs(const QStringList& paths)
{
    for (const QString& path : paths) {
        const QString shown = QDir::toNativeSeparators(path);
        if (m_inputs->findItems(shown, Qt::MatchExactly | Qt::MatchCaseSensitive).isEmpty())
            m_inputs->addItem(shown);
    }
    updateState();
}

void MacroBatchDialog::addFiles()
{
    const QStringList paths
        = QFileDialog::getOpenFileNames(this, tr("Add Files"), m_host.lastDirectory(),
                                        tr("Projects and images (%1)").arg(batchInputPatterns().join(u' ')));
    if (paths.isEmpty())
        return;
    m_host.rememberDirectory(paths.constFirst());
    addInputs(paths);
}

void MacroBatchDialog::addFolder()
{
    const QString path = QFileDialog::getExistingDirectory(this, tr("Add Folder"), m_host.lastDirectory());
    if (!path.isEmpty())
        addInputs({path});
}

void MacroBatchDialog::chooseOutput()
{
    const QString current = m_output->text();
    const QString path = QFileDialog::getExistingDirectory(this, tr("Output Folder"),
                                                           current.isEmpty() ? m_host.lastDirectory() : current);
    if (!path.isEmpty())
        m_output->setText(QDir::toNativeSeparators(path));
}

BatchSettings MacroBatchDialog::settings() const
{
    BatchSettings result;
    for (int i = 0; i < m_inputs->count(); ++i)
        result.inputs << QDir::fromNativeSeparators(m_inputs->item(i)->text());
    result.subfolders = m_subfolders->isChecked();
    result.keepSubfolders = m_keepSubfolders->isChecked();
    const QString id = selectedMacro();
    if (const MacroEntry* entry = m_library.find(id)) {
        result.macro = entry->macro;
    } else {
        for (const MacroTemplate& builtIn : macroTemplates()) {
            if (builtIn.id == id)
                result.macro = builtIn.macro;
        }
    }
    result.outputFolder = QDir::fromNativeSeparators(m_output->text().trimmed());
    result.format = static_cast<BatchFormat>(m_format->currentData().toInt());
    result.jpegQuality = m_quality->value();
    result.fileName = m_fileName->text();
    result.collisions = static_cast<CollisionPolicy>(m_collisions->currentData().toInt());
    result.mayReplaceInputs = result.collisions == CollisionPolicy::Overwrite && m_replaceInputs->isChecked();
    return result;
}

void MacroBatchDialog::updateState()
{
    const bool running = isRunning();
    const BatchSettings now = settings();
    m_source->setEnabled(!running);
    m_target->setEnabled(!running);
    m_removeInput->setEnabled(!m_inputs->selectedItems().isEmpty());
    m_keepSubfolders->setEnabled(now.subfolders);
    m_quality->setVisible(now.format == BatchFormat::Jpeg);
    m_replaceInputs->setEnabled(now.collisions == CollisionPolicy::Overwrite);

    if (const std::optional<QString> wrong = fileNamePatternProblem(now.fileName)) {
        m_example->setText(*wrong);
    } else {
        FileNameValues values;
        values.name = tr("Design");
        values.count = 100;
        values.macro = now.macro ? now.macro->name : QString();
        values.date = QDate::currentDate();
        m_example->setText(tr("Example: %1").arg(expandFileNamePattern(now.fileName, values)));
    }
    const std::optional<QString> problem = batchProblem(m_host.operations().registry(), now);
    m_start->setEnabled(!running && !problem);
    m_start->setToolTip(problem.value_or(QString()));
    m_stop->setEnabled(running && !m_runner.isCancelling());
    m_log->setEnabled(!running && !m_runner.results().empty());
    if (!running && m_runner.results().empty())
        m_message->setText(problem.value_or(QString()));
}

void MacroBatchDialog::loadPreferences()
{
    QSettings stored;
    stored.beginGroup(u"batch"_s);
    m_output->setText(QDir::toNativeSeparators(stored.value(u"outputFolder"_s).toString()));
    select(*m_format, stored.value(u"format"_s, 0).toInt());
    m_quality->setValue(stored.value(u"quality"_s, 95).toInt());
    m_fileName->setText(stored.value(u"fileName"_s, u"{name}"_s).toString());
    // "Replace" is not remembered: it has to be chosen every time.
    m_collisions->setCurrentIndex(stored.value(u"skipExisting"_s, false).toBool() ? 1 : 0);
    m_subfolders->setChecked(stored.value(u"subfolders"_s, false).toBool());
    m_keepSubfolders->setChecked(stored.value(u"keepSubfolders"_s, true).toBool());
}

void MacroBatchDialog::savePreferences() const
{
    const BatchSettings now = settings();
    QSettings stored;
    stored.beginGroup(u"batch"_s);
    stored.setValue(u"outputFolder"_s, now.outputFolder);
    stored.setValue(u"format"_s, dataOf(now.format));
    stored.setValue(u"quality"_s, now.jpegQuality);
    stored.setValue(u"fileName"_s, now.fileName);
    stored.setValue(u"skipExisting"_s, now.collisions == CollisionPolicy::Skip);
    stored.setValue(u"subfolders"_s, now.subfolders);
    stored.setValue(u"keepSubfolders"_s, now.keepSubfolders);
}

// ------------------------------------------------------------------ running

bool MacroBatchDialog::confirm(const BatchSettings& settings)
{
    QStringList warnings;
    if (settings.macro) {
        if (const QStringList steps = destructiveSteps(m_host.operations().registry(), *settings.macro); !steps.isEmpty())
            warnings << tr("The macro contains steps that remove information, which the results then lack: %1.")
                            .arg(steps.join(u", "_s));
    }
    if (settings.collisions == CollisionPolicy::Overwrite)
        warnings << tr("Existing files with the same names in the output folder will be replaced. This cannot be undone.");
    if (settings.mayReplaceInputs)
        warnings << tr("Input files will be replaced by their own results where the names are the same.");
    if (warnings.isEmpty())
        return true;
    QMessageBox box(QMessageBox::Warning, windowTitle(), tr("Start batch processing?"),
                    QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setInformativeText(warnings.join(u"\n\n"_s));
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}

void MacroBatchDialog::start()
{
    const OperationRegistry& registry = m_host.operations().registry();
    BatchSettings now = settings();
    if (isRunning() || batchProblem(registry, now) || !confirm(now))
        return;
    savePreferences();
    m_table->setRowCount(0);
    m_progress->setValue(0);
    m_message->setText(tr("Looking for files…"));
    m_runner.start(m_host.fileTasks(), registry, std::move(now));
    updateState();
}

void MacroBatchDialog::cancel()
{
    m_runner.cancel();
    if (isRunning())
        m_message->setText(tr("Stopping…"));
    updateState();
}

void MacroBatchDialog::showFiles()
{
    const std::vector<BatchFile>& files = m_runner.files();
    m_table->setRowCount(static_cast<int>(files.size()));
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const BatchFile& file = files[static_cast<std::size_t>(row)];
        auto* name = new QTableWidgetItem(
            QDir::toNativeSeparators(QDir(file.subfolder).filePath(QFileInfo(file.path).fileName())));
        name->setToolTip(QDir::toNativeSeparators(file.path));
        m_table->setItem(row, FileColumn, name);
        for (const int column : {StatusColumn, OutputColumn, DetailsColumn})
            m_table->setItem(row, column, new QTableWidgetItem);
    }
    m_table->resizeColumnToContents(FileColumn);
    m_table->setColumnWidth(FileColumn, std::min(m_table->columnWidth(FileColumn), 240));
}

void MacroBatchDialog::showResult(int row, const BatchResult& result)
{
    m_table->item(row, StatusColumn)->setText(batchStatusName(result.status));
    if (result.status == BatchStatus::Failed)
        m_table->item(row, StatusColumn)->setIcon(style()->standardIcon(QStyle::SP_MessageBoxWarning));
    m_table->item(row, OutputColumn)->setText(QFileInfo(result.output).fileName());
    m_table->item(row, OutputColumn)->setToolTip(QDir::toNativeSeparators(result.output));
    m_table->item(row, DetailsColumn)->setText(result.message);
    m_table->item(row, DetailsColumn)->setToolTip(result.message);
}

void MacroBatchDialog::showFinished()
{
    const std::vector<BatchResult>& results = m_runner.results();
    const auto count = [&](BatchStatus status) {
        return std::count_if(results.begin(), results.end(), [&](const BatchResult& r) { return r.status == status; });
    };
    const auto cancelled = static_cast<qsizetype>(m_runner.files().size()) - count(BatchStatus::Done)
        - count(BatchStatus::Skipped) - count(BatchStatus::Failed);
    for (int row = static_cast<int>(results.size()); row < m_table->rowCount(); ++row)
        m_table->item(row, StatusColumn)->setText(batchStatusName(BatchStatus::Cancelled));
    updateState();
    QString text;
    if (m_runner.files().empty()) {
        text = tr("No projects or images were found.");
    } else {
        text = tr("Finished. Done: %1, skipped: %2, failed: %3")
                   .arg(count(BatchStatus::Done))
                   .arg(count(BatchStatus::Skipped))
                   .arg(count(BatchStatus::Failed));
        if (cancelled > 0)
            text += tr(", cancelled: %1").arg(cancelled);
    }
    m_message->setText(text);
    if (!isVisible())
        m_host.showStatus(tr("Batch processing: %1").arg(text));
}

void MacroBatchDialog::saveLog()
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("Save Log"),
        QDir(QDir::fromNativeSeparators(m_output->text())).filePath(tr("Batch log") + u".csv"_s), tr("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty()) {
        path += u".csv"_s;
        // The dialog only asked about the name without the extension.
        if (QFileInfo::exists(path)
            && QMessageBox::question(this, tr("Save Log"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    m_host.fileTasks().runTask(
        tr("Saving %1").arg(QFileInfo(path).fileName()), this,
        [path, csv = batchLog(m_runner.results())]() -> Status {
            SaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(csv) != csv.size() || !file.commit())
                return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
            return okStatus();
        },
        [this, path](const Status& status) {
            if (status)
                m_message->setText(tr("Saved %1").arg(QDir::toNativeSeparators(path)));
            else
                m_host.showError(tr("The log could not be saved."), QString::fromStdString(status.error().message));
        });
}

void MacroBatchDialog::reject()
{
    if (isRunning()) {
        QMessageBox box(QMessageBox::Question, windowTitle(), tr("Files are still being processed."), QMessageBox::Cancel,
                        this);
        QPushButton* background = box.addButton(tr("Continue in Background"), QMessageBox::AcceptRole);
        QPushButton* stop = box.addButton(tr("Stop"), QMessageBox::DestructiveRole);
        box.setDefaultButton(background);
        box.exec();
        if (box.clickedButton() == stop)
            cancel();
        else if (box.clickedButton() != background)
            return;
    }
    QDialog::reject();
}

} // namespace loom::ui
