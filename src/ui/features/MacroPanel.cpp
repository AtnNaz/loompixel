#include "ui/features/MacroPanel.h"

#include "database/Database.h"
#include "macros/MacroFile.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/ParamForm.h"
#include "ui/features/MacroBatchDialog.h"
#include "ui/features/MacroDialogs.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// Longer texts are encoded motifs and patterns, which nobody edits by hand.
constexpr std::size_t kMaxEditableText = 500;

bool isEmbeddedData(const ParamSpec& spec, const ParamSet& values)
{
    return spec.type == ParamType::Text && values.text(spec.id).size() > kMaxEditableText;
}

/// The stored values together with the defaults of those that are missing.
ParamSet shownValues(const Operation& operation, const MacroStep& step)
{
    ParamSet values = defaultParameters(operation.parameters);
    for (const auto& [id, value] : step.parameters.values())
        values.set(id, value);
    return values;
}

/// "Radius: 3 px, Method: Gaussian" for tool tips.
QString summary(const Operation& operation, const MacroStep& step)
{
    const ParamSet values = shownValues(operation, step);
    QStringList lines;
    for (const ParamSpec& spec : operation.parameters) {
        QString text;
        switch (spec.type) {
        case ParamType::Bool:
            text = values.boolean(spec.id) ? QCoreApplication::translate("MacroPanel", "yes")
                                           : QCoreApplication::translate("MacroPanel", "no");
            break;
        case ParamType::Integer: text = QString::number(values.integer(spec.id)) + engineText(spec.suffix); break;
        case ParamType::Real: text = QString::number(values.real(spec.id)) + engineText(spec.suffix); break;
        case ParamType::Choice:
            for (const ParamChoice& choice : spec.choices) {
                if (choice.id == values.text(spec.id))
                    text = engineText(choice.label);
            }
            break;
        case ParamType::ColorList:
            text = QCoreApplication::translate("MacroPanel", "%1 colours").arg(values.colors(spec.id).size());
            break;
        case ParamType::Color:
        case ParamType::Text:
            text = isEmbeddedData(spec, values) ? QCoreApplication::translate("MacroPanel", "stored in the macro")
                                                : QString::fromStdString(values.text(spec.id));
            break;
        }
        lines << engineText(spec.label) + u": "_s + text;
    }
    return lines.join(u'\n');
}

QString fileNameFor(QString name)
{
    // Not allowed in Windows file names.
    for (QChar& c : name) {
        if (u"<>:\"/\\|?*"_s.contains(c))
            c = u'-';
    }
    return name;
}

QToolButton* smallButton(const char* name, const QString& text, const QString& tip)
{
    auto* button = new QToolButton;
    button->setObjectName(QLatin1StringView(name));
    button->setText(text);
    button->setToolTip(tip);
    return button;
}

} // namespace

MacroPanel::MacroPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_library(QDir(libraryDirectory()).filePath(u"macros"_s))
    , m_recorder(host.operations())
    , m_templates(macroTemplates())
    , m_list(new QTreeWidget)
    , m_buttons(new QWidget)
    , m_description(new QLabel)
    , m_steps(new QTreeWidget)
    , m_addStep(smallButton("macroAddStep", tr("Add Step…"), tr("Adds a command after the chosen step")))
    , m_up(smallButton("macroStepUp", tr("Up"), tr("Moves the step up")))
    , m_down(smallButton("macroStepDown", tr("Down"), tr("Moves the step down")))
    , m_removeStep(smallButton("macroStepRemove", tr("Remove"), tr("Removes the step from the macro")))
    , m_problem(new QLabel)
    , m_repair(new QPushButton(tr("Use Defaults for Wrong Values")))
    , m_form(new ParamForm)
    , m_recordingStatus(new QToolButton)
{
    setObjectName(u"MacroPanel"_s);
    m_list->setObjectName(u"macroList"_s);
    m_list->setHeaderHidden(true);
    m_list->setMinimumHeight(110);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_description->setObjectName(u"macroDescription"_s);
    m_description->setWordWrap(true);
    m_description->setTextFormat(Qt::PlainText);
    m_steps->setObjectName(u"macroSteps"_s);
    m_steps->setHeaderHidden(true);
    m_steps->setRootIsDecorated(false);
    m_steps->setMinimumHeight(110);
    m_problem->setObjectName(u"macroProblem"_s);
    m_problem->setWordWrap(true);
    m_problem->setTextFormat(Qt::PlainText);
    m_repair->setObjectName(u"macroRepair"_s);
    m_form->setObjectName(u"macroForm"_s);

    auto* buttonRow = new QHBoxLayout(m_buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    auto* stepRow = new QHBoxLayout;
    for (QToolButton* button : {m_addStep, m_up, m_down, m_removeStep})
        stepRow->addWidget(button);
    stepRow->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_list, 2);
    layout->addWidget(m_buttons);
    layout->addWidget(m_description);
    layout->addWidget(m_steps, 2);
    layout->addLayout(stepRow);
    layout->addWidget(m_problem);
    layout->addWidget(m_repair, 0, Qt::AlignLeft);
    layout->addWidget(m_form);
    layout->addStretch(1);

    connect(m_list, &QTreeWidget::currentItemChanged, this, [this] {
        if (m_refreshing)
            return;
        refreshSteps(0);
        Q_EMIT selectionChanged();
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this] { runSelected(); });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](QPoint position) {
        if (selectedId().isEmpty())
            return;
        QMenu menu;
        menu.addActions(m_contextActions);
        menu.exec(m_list->viewport()->mapToGlobal(position));
    });
    connect(m_steps, &QTreeWidget::currentItemChanged, this, [this] {
        if (!m_refreshing)
            showParameters();
    });
    connect(m_steps, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (m_refreshing)
            return;
        const int step = m_steps->indexOfTopLevelItem(item);
        const bool on = item->checkState(0) == Qt::Checked;
        change([step, on](Macro& macro) { macro.steps[static_cast<std::size_t>(step)].enabled = on; }, step);
    });
    connect(m_addStep, &QToolButton::clicked, this, &MacroPanel::addStep);
    connect(m_up, &QToolButton::clicked, this, [this] { moveStep(-1); });
    connect(m_down, &QToolButton::clicked, this, [this] { moveStep(1); });
    connect(m_removeStep, &QToolButton::clicked, this, &MacroPanel::removeStep);
    connect(m_form, &ParamForm::changed, this, [this] {
        const int step = currentStep();
        if (step < 0)
            return;
        change([step, values = m_form->values()](
                   Macro& macro) { macro.steps[static_cast<std::size_t>(step)].parameters = values; },
               step);
    });
    connect(m_repair, &QPushButton::clicked, this, [this] {
        const int step = currentStep();
        change(
            [this, step](Macro& macro) {
                MacroStep& target = macro.steps[static_cast<std::size_t>(step)];
                if (const Operation* operation = registry().find(target.operation))
                    target.parameters = repairedParameters(*operation, target.parameters);
            },
            step);
    });

    connect(&m_library, &MacroLibrary::changed, this, &MacroPanel::refreshList);
    connect(&m_library, &MacroLibrary::failed, this,
            [this](const QString& title, const QString& reason) { m_host.showError(title, reason); });

    connect(&m_recorder, &MacroRecorder::changed, this, &MacroPanel::showRecordingState);
    connect(&m_recorder, &MacroRecorder::gapFound, this, [this](const QString& what) {
        m_host.showStatus(tr("“%1” cannot be recorded and will be missing from the macro.").arg(what));
    });
    connect(&m_recorder, &MacroRecorder::sessionClosed, this, [this] {
        // Later: the design is just being deleted. If the whole window goes, so
        // does this panel, and nothing is asked.
        QTimer::singleShot(0, this, [this] { finishRecording(false); });
    });
    m_recordingStatus->setObjectName(u"macroRecordingStatus"_s);
    m_recordingStatus->setAutoRaise(true);
    m_recordingStatus->setToolTip(tr("Stop recording the macro"));
    m_recordingStatus->hide();
    connect(m_recordingStatus, &QToolButton::clicked, this, &MacroPanel::toggleRecording);
    if (auto* window = qobject_cast<QMainWindow*>(host.window()))
        window->statusBar()->addPermanentWidget(m_recordingStatus);
    host.window()->installEventFilter(this);
    m_list->installEventFilter(this);
    m_steps->installEventFilter(this);

    refreshList();
    m_library.load();
}

void MacroPanel::setActions(const QList<QAction*>& buttons, const QList<QAction*>& contextMenu)
{
    auto* row = static_cast<QHBoxLayout*>(m_buttons->layout());
    for (QAction* action : buttons) {
        auto* button = new QToolButton;
        button->setDefaultAction(action);
        button->setIconSize({20, 20});
        button->setAutoRaise(true);
        row->addWidget(button);
    }
    row->addStretch();
    m_contextActions = contextMenu;
}

// ----------------------------------------------------------------- the list

const Macro* MacroPanel::macro(const QString& id) const
{
    if (const MacroEntry* entry = m_library.find(id))
        return entry->problem.isEmpty() ? &entry->macro : nullptr;
    const auto it = std::find_if(m_templates.begin(), m_templates.end(), [&](const MacroTemplate& t) { return t.id == id; });
    return it == m_templates.end() ? nullptr : &it->macro;
}

QString MacroPanel::selectedId() const
{
    const QTreeWidgetItem* item = m_list->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

bool MacroPanel::isTemplateSelected() const
{
    const QString id = selectedId();
    return !id.isEmpty() && !m_library.find(id);
}

void MacroPanel::refreshList()
{
    if (m_changing)
        return;
    const QString selected = selectedId();
    const int step = currentStep();
    m_refreshing = true;
    m_list->clear();
    QTreeWidgetItem* current = nullptr;
    const auto addGroup = [this](const QString& title) {
        auto* group = new QTreeWidgetItem(m_list, {title});
        group->setFlags(Qt::ItemIsEnabled);
        return group;
    };
    const auto addItem = [&](QTreeWidgetItem* group, const QString& name, const QString& id, const QString& tip) {
        auto* item = new QTreeWidgetItem(group, {name});
        item->setData(0, Qt::UserRole, id);
        item->setToolTip(0, tip);
        if (id == selected)
            current = item;
        return item;
    };
    QTreeWidgetItem* own = addGroup(tr("My Macros"));
    for (const MacroEntry& entry : m_library.entries()) {
        QTreeWidgetItem* item = addItem(own, entry.macro.name, entry.id, entry.macro.description);
        if (!entry.problem.isEmpty()) {
            item->setToolTip(0, tr("This file cannot be read: %1").arg(entry.problem));
            item->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
        }
    }
    if (m_library.entries().empty() && m_library.isLoaded()) {
        auto* hint = new QTreeWidgetItem(own, {tr("Record a macro, or duplicate a template")});
        hint->setFlags(Qt::NoItemFlags);
    }
    QTreeWidgetItem* builtIn = addGroup(tr("Templates"));
    for (const MacroTemplate& entry : m_templates)
        addItem(builtIn, entry.macro.name, entry.id, entry.macro.description);
    m_list->expandAll();
    m_list->setCurrentItem(current);
    m_refreshing = false;
    refreshSteps(current ? step : -1);
    Q_EMIT selectionChanged();
}

void MacroPanel::select(const QString& id)
{
    for (QTreeWidgetItemIterator it(m_list); *it; ++it) {
        if ((*it)->data(0, Qt::UserRole).toString() == id) {
            m_list->setCurrentItem(*it);
            m_list->scrollToItem(*it);
            return;
        }
    }
}

void MacroPanel::fillRunMenu(QMenu& menu)
{
    menu.clear();
    const auto add = [this, &menu](const Macro& entry, const QString& id) {
        QString label = entry.name;
        label.replace(u'&', u"&&"_s);
        QAction* action = menu.addAction(label, this, [this, id] { run(id); });
        action->setEnabled(m_host.currentSession() && entry.hasActiveSteps());
    };
    for (const MacroEntry& entry : m_library.entries()) {
        if (entry.problem.isEmpty())
            add(entry.macro, entry.id);
    }
    menu.addSection(tr("Templates"));
    for (const MacroTemplate& entry : m_templates)
        add(entry.macro, entry.id);
}

// ------------------------------------------------------------------- steps

int MacroPanel::currentStep() const { return m_steps->indexOfTopLevelItem(m_steps->currentItem()); }

void MacroPanel::refreshSteps(int select)
{
    const QString id = selectedId();
    const Macro* shown = macro(id);
    const MacroEntry* entry = m_library.find(id);
    m_refreshing = true;
    m_steps->clear();
    if (entry && !entry->problem.isEmpty())
        m_description->setText(tr("This file cannot be read: %1").arg(entry->problem));
    else if (!shown)
        m_description->setText(tr("Choose a macro to see its steps."));
    else
        m_description->setText(shown->description);
    m_description->setVisible(!m_description->text().isEmpty());
    if (shown) {
        for (std::size_t i = 0; i < shown->steps.size(); ++i) {
            const MacroStep& step = shown->steps[i];
            const Operation* operation = registry().find(step.operation);
            auto* item = new QTreeWidgetItem(
                m_steps, {tr("%1. %2").arg(QString::number(i + 1), operationLabel(registry(), step.operation))});
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
                           | (entry ? Qt::ItemIsUserCheckable : Qt::NoItemFlags));
            item->setCheckState(0, step.enabled ? Qt::Checked : Qt::Unchecked);
            if (const std::optional<QString> problem = stepProblem(registry(), step)) {
                item->setIcon(0, style()->standardIcon(QStyle::SP_MessageBoxWarning));
                item->setToolTip(0, *problem);
            } else if (operation) {
                item->setToolTip(0, summary(*operation, step));
            }
        }
        if (const int count = m_steps->topLevelItemCount(); count > 0)
            m_steps->setCurrentItem(m_steps->topLevelItem(std::clamp(select, 0, count - 1)));
    }
    m_refreshing = false;
    showParameters();
}

void MacroPanel::showParameters()
{
    const QString id = selectedId();
    const Macro* shown = macro(id);
    const int index = currentStep();
    updateStepButtons();
    if (!shown || index < 0) {
        m_form->hide();
        m_problem->hide();
        m_repair->hide();
        m_shownForm.clear();
        return;
    }
    const bool editable = !isTemplateSelected();
    const MacroStep& step = shown->steps[static_cast<std::size_t>(index)];
    const Operation* operation = registry().find(step.operation);
    const std::optional<QString> problem = stepProblem(registry(), step);
    QStringList notes;
    if (problem)
        notes << *problem;
    if (!editable)
        notes << tr("Templates cannot be changed. Duplicate it to make your own macro of it.");
    std::vector<ParamSpec> specs;
    if (operation) {
        for (const ParamSpec& spec : operation->parameters) {
            if (isEmbeddedData(spec, step.parameters))
                notes << tr("“%1” is stored in the macro and cannot be edited here.").arg(engineText(spec.label));
            else
                specs.push_back(spec);
        }
        if (operation->parameters.empty())
            notes << tr("This command has no settings.");
    }
    m_problem->setText(notes.join(u'\n'));
    m_problem->setVisible(!notes.isEmpty());
    m_repair->setVisible(problem && operation && editable);
    m_form->setVisible(!specs.empty());
    m_form->setEnabled(editable);
    if (!operation) {
        m_shownForm.clear();
        return;
    }
    const ParamSet values = shownValues(*operation, step);
    QString form = id + u'/' + QString::fromStdString(step.operation);
    for (const ParamSpec& spec : specs)
        form += u'/' + QString::fromStdString(spec.id);
    if (form != m_shownForm) {
        std::vector<Rgba8> palette;
        if (DocumentSession* session = m_host.currentSession()) {
            for (const PaletteEntry& entry : session->document().state().palette.entries)
                palette.push_back(entry.color);
        }
        m_form->setParameters(specs, values, palette);
        // Long choices would make the form wider than the panel.
        for (QComboBox* box : m_form->findChildren<QComboBox*>()) {
            box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            box->setMinimumContentsLength(8);
        }
        if (auto* rows = m_form->findChild<QFormLayout*>())
            rows->setRowWrapPolicy(QFormLayout::WrapLongRows);
        m_shownForm = form;
    } else if (m_form->values() != values) {
        // Not while the user types: rebuilding would take the focus away.
        m_form->setValues(values);
    }
}

void MacroPanel::updateStepButtons()
{
    const MacroEntry* entry = m_library.find(selectedId());
    const bool editable = entry && entry->problem.isEmpty();
    const int step = currentStep();
    m_addStep->setEnabled(editable && entry->macro.steps.size() < static_cast<std::size_t>(macro_file::kMaxSteps));
    m_up->setEnabled(editable && step > 0);
    m_down->setEnabled(editable && step >= 0 && step + 1 < m_steps->topLevelItemCount());
    m_removeStep->setEnabled(editable && step >= 0);
}

void MacroPanel::change(const std::function<void(Macro&)>& edit, int select)
{
    const QString id = selectedId();
    const MacroEntry* entry = m_library.find(id);
    if (!entry || !entry->problem.isEmpty())
        return;
    Macro changed = entry->macro;
    edit(changed);
    // The list does not change, and rebuilding everything from within an item's
    // own signal would delete that item.
    m_changing = true;
    m_library.update(id, std::move(changed));
    m_changing = false;
    QTimer::singleShot(0, this, [this, id, select] {
        if (selectedId() == id)
            refreshSteps(select);
        Q_EMIT selectionChanged();
    });
}

void MacroPanel::addStep()
{
    MacroStepDialog dialog(registry(), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const Operation* operation = registry().find(dialog.operation());
    if (!operation)
        return;
    MacroStep step{operation->id, defaultParameters(operation->parameters), true};
    if (DocumentSession* session = m_host.currentSession(); session && operation->suggest)
        operation->suggest(session->document().state(), step.parameters);
    const int position = currentStep() + 1;
    change([&](Macro& macro) { macro.steps.insert(macro.steps.begin() + position, step); }, position);
}

void MacroPanel::moveStep(int distance)
{
    const int from = currentStep();
    const int to = from + distance;
    if (from < 0 || to < 0 || to >= m_steps->topLevelItemCount())
        return;
    change([from, to](Macro& macro) {
        std::swap(macro.steps[static_cast<std::size_t>(from)], macro.steps[static_cast<std::size_t>(to)]);
    }, to);
}

void MacroPanel::removeStep()
{
    const int step = currentStep();
    if (step >= 0)
        change([step](Macro& macro) { macro.steps.erase(macro.steps.begin() + step); }, step);
}

// ------------------------------------------------------------------ library

void MacroPanel::createNew()
{
    MacroDetailsDialog dialog(tr("New Macro"), tr("New Macro"), {}, this);
    if (dialog.exec() == QDialog::Accepted)
        select(m_library.add({dialog.name(), dialog.description(), {}}));
}

void MacroPanel::editDetails()
{
    const QString id = selectedId();
    const Macro* before = macro(id);
    if (!before || isTemplateSelected())
        return;
    MacroDetailsDialog dialog(tr("Rename Macro"), before->name, before->description, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const Macro* now = macro(id);
    if (!now)
        return;
    Macro changed = *now;
    changed.name = dialog.name();
    changed.description = dialog.description();
    m_library.update(id, std::move(changed));
}

void MacroPanel::duplicateSelected()
{
    if (const Macro* original = macro(selectedId()))
        select(m_library.add(*original));
}

void MacroPanel::deleteSelected()
{
    const QString id = selectedId();
    const MacroEntry* entry = m_library.find(id);
    if (!entry)
        return;
    if (QMessageBox::question(this, tr("Delete Macro"),
                              tr("Delete “%1”? This cannot be undone.").arg(entry->macro.name),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
        == QMessageBox::Yes)
        m_library.remove(id);
}

void MacroPanel::importFiles()
{
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Import Macros"), m_host.lastDirectory(),
                                                            tr("LoomPixel macros (*.loommacro)"));
    if (paths.isEmpty())
        return;
    m_host.rememberDirectory(paths.constFirst());
    importPaths(paths);
}

void MacroPanel::importPaths(const QStringList& paths)
{
    for (const QString& path : paths) {
        const QString name = QFileInfo(path).fileName();
        const auto read = std::make_shared<Macro>();
        m_host.fileTasks().runTask(
            tr("Importing %1").arg(name), this,
            [path, read]() -> Status {
                Result<Macro> result = macro_file::read(path);
                if (!result)
                    return result.error();
                *read = std::move(result).value();
                return okStatus();
            },
            [this, name, read](const Status& status) {
                if (status)
                    select(m_library.add(std::move(*read)));
                else
                    m_host.showError(tr("“%1” could not be imported.").arg(name),
                                     QString::fromStdString(status.error().message));
            });
    }
}

void MacroPanel::exportSelected()
{
    const Macro* shown = macro(selectedId());
    if (!shown)
        return;
    QString path = QFileDialog::getSaveFileName(
        this, tr("Export Macro"), QDir(m_host.lastDirectory()).filePath(fileNameFor(shown->name) + u".loommacro"_s),
        tr("LoomPixel macros (*.loommacro)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().compare("loommacro"_L1, Qt::CaseInsensitive) != 0) {
        path += u".loommacro"_s;
        // The dialog only asked about the name without the extension.
        if (QFileInfo::exists(path)
            && QMessageBox::question(this, tr("Export Macro"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    m_host.rememberDirectory(path);
    exportTo(path);
}

void MacroPanel::exportTo(const QString& path)
{
    const Macro* shown = macro(selectedId());
    if (!shown)
        return;
    const QString name = QFileInfo(path).fileName();
    m_host.fileTasks().runTask(
        tr("Exporting %1").arg(name), this, [path, copy = *shown] { return macro_file::write(copy, path); },
        [this, name](const Status& status) {
            if (status)
                m_host.showStatus(tr("Exported %1").arg(name));
            else
                m_host.showError(tr("“%1” could not be exported.").arg(name),
                                 QString::fromStdString(status.error().message));
        });
}

// ---------------------------------------------------------------- recording

void MacroPanel::toggleRecording()
{
    if (m_recorder.isRecording()) {
        finishRecording(true);
        return;
    }
    DocumentSession* session = m_host.currentSession();
    if (!session)
        return;
    if (session->isBusy()) {
        m_host.showStatus(tr("Wait until the running operation has finished."));
        return;
    }
    // Work that was begun before belongs to the time before the recording.
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    m_recorder.start(*session);
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->activateTool();
    m_host.showStatus(tr("Recording. Commands applied to “%1” become steps of the macro.").arg(session->displayName()));
}

bool MacroPanel::finishRecording(bool mayContinue)
{
    if (m_recorder.isRecording()) {
        if (DocumentSession* session = m_recorder.session(); session && session->isBusy()) {
            m_host.showStatus(tr("Wait until the running operation has finished."));
            return false;
        }
        // So that a stroke that is still in progress shows up as missing.
        if (CanvasViewport* viewport = m_host.currentViewport(); viewport && m_host.currentSession() == m_recorder.session())
            viewport->finishInteraction();
    }
    const MacroRecorder::Recording recording = m_recorder.recording();
    if (!mayContinue && recording.steps.empty())
        return true; // the design was closed, and there is nothing to keep
    MacroRecordingDialog dialog(registry(), recording, mayContinue, m_host.window());
    const int answer = dialog.exec();
    if (answer == MacroRecordingDialog::Continue)
        return false;
    m_recorder.stop();
    if (answer == MacroRecordingDialog::Save) {
        const QString id = m_library.add({dialog.name(), dialog.description(), recording.steps});
        select(id);
        m_host.showStatus(tr("Saved the macro “%1”.").arg(macro(id)->name));
    }
    return true;
}

void MacroPanel::showRecordingState()
{
    const bool recording = m_recorder.isRecording();
    m_recordingStatus->setVisible(recording);
    if (recording) {
        const MacroRecorder::Recording now = m_recorder.recording();
        m_recordingStatus->setText(now.gaps.empty()
                                       ? tr("● Recording: %1").arg(now.steps.size())
                                       : tr("● Recording: %1, missing: %2").arg(now.steps.size()).arg(now.gaps.size()));
    }
    Q_EMIT selectionChanged(); // updates the actions
}

bool MacroPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Close && watched == m_host.window()) {
        if (m_batch && m_batch->isRunning()) {
            if (QMessageBox::question(m_host.window(), tr("Batch Processing"),
                                      tr("Files are still being processed. Stop and quit?"),
                                      QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
                != QMessageBox::Yes) {
                event->ignore();
                return true;
            }
            m_batch->cancel(); // the window waits for the file at work
        }
        if (m_recorder.isRecording() && !m_recorder.recording().steps.empty() && !finishRecording(true)) {
            event->ignore();
            return true;
        }
    }
    if (watched == m_list || watched == m_steps) {
        const bool isKey = event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress;
        if (isKey && static_cast<QKeyEvent*>(event)->matches(QKeySequence::Delete)) {
            event->accept();
            if (event->type() == QEvent::KeyPress && watched == m_steps)
                removeStep();
            else if (event->type() == QEvent::KeyPress)
                deleteSelected();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// ------------------------------------------------------------------ running

bool MacroPanel::confirmRun(const Macro& macro, int designs)
{
    const QStringList steps = destructiveSteps(registry(), macro);
    if (steps.isEmpty())
        return true;
    QMessageBox box(QMessageBox::Warning, tr("Run Macro"),
                    designs == 1 ? tr("Run “%1” on this design?").arg(macro.name)
                                 : tr("Run “%1” on %2 designs?").arg(macro.name, QString::number(designs)),
                    QMessageBox::Yes | QMessageBox::Cancel, m_host.window());
    box.setInformativeText(tr("It contains steps that remove information: %1. Undo brings it back until the design is closed.")
                               .arg(steps.join(u", "_s)));
    return box.exec() == QMessageBox::Yes;
}

bool MacroPanel::refuseWhileBusy()
{
    if (!m_host.operations().isRunning())
        return false;
    m_host.showStatus(tr("Wait until the running operation has finished."));
    return true;
}

void MacroPanel::runSelected()
{
    if (macro(selectedId()))
        run(selectedId());
    else
        Q_EMIT selectionNeeded();
}

void MacroPanel::run(const QString& id)
{
    const Macro* chosen = macro(id);
    const QPointer<DocumentSession> session = m_host.currentSession();
    if (!chosen || !session || refuseWhileBusy())
        return;
    const Macro copy = *chosen;
    if (confirmRun(copy, 1) && session)
        runOn({session}, copy, false);
}

void MacroPanel::runOnAllDesigns()
{
    const Macro* chosen = macro(selectedId());
    if (!chosen) {
        Q_EMIT selectionNeeded();
        return;
    }
    if (refuseWhileBusy())
        return;
    const Macro copy = *chosen;
    QList<QPointer<DocumentSession>> sessions;
    for (DocumentSession* session : m_host.sessions())
        sessions << session;
    if (!sessions.isEmpty() && confirmRun(copy, static_cast<int>(sessions.size())))
        runOn(sessions, copy, sessions.size() > 1);
}

void MacroPanel::runOn(QList<QPointer<DocumentSession>> sessions, const Macro& macro, bool several,
                       QStringList problems)
{
    while (!sessions.isEmpty() && !sessions.constFirst())
        sessions.removeFirst(); // closed meanwhile
    if (sessions.isEmpty()) {
        if (problems.isEmpty())
            m_host.showStatus(tr("The macro “%1” has finished.").arg(macro.name));
        else
            m_host.showError(tr("The macro “%1” did not work.").arg(macro.name), problems.join(u'\n'));
        return;
    }
    const QPointer<DocumentSession> session = sessions.takeFirst();
    // If this design is closed while the macro works on it, `done` is not called;
    // the others still have their turn, as soon as the runner is free.
    const auto closed = std::make_shared<QMetaObject::Connection>();
    *closed = connect(session, &QObject::destroyed, this, [this, sessions, macro, several, problems] {
        const auto next = [this, sessions, macro, several, problems] { runOn(sessions, macro, several, problems); };
        if (m_host.operations().isRunning())
            connect(&m_host.operations(), &OperationRunner::activityChanged, this, next,
                    Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        else
            QMetaObject::invokeMethod(this, next, Qt::QueuedConnection);
    });
    m_host.operations().runWork(
        *session, tr("Macro “%1”").arg(macro.name).toStdString(),
        [this, macro](DocumentState state, const OperationContext& context) {
            return runMacro(registry(), macro, std::move(state), context);
        },
        [this, session, sessions, macro, problems, several, closed](const Status& status) {
            disconnect(*closed);
            if (status.ok()) {
                if (session == m_recorder.session())
                    m_recorder.macroApplied(macro);
            } else if (status.error().code == ErrorCode::Cancelled) {
                if (!problems.isEmpty())
                    runOn({}, macro, several, problems);
                m_host.showStatus(tr("The macro “%1” was cancelled.").arg(macro.name));
                return;
            }
            QStringList all = problems;
            if (!status) {
                const QString reason = engineText(status.error().message);
                all << (several ? tr("%1: %2").arg(session->displayName(), reason) : reason);
            }
            runOn(sessions, macro, several, all);
        });
}

void MacroPanel::showBatch()
{
    if (!m_batch)
        m_batch = new MacroBatchDialog(m_host, m_library, m_host.window());
    if (!selectedId().isEmpty())
        m_batch->selectMacro(selectedId());
    m_batch->show();
    m_batch->raise();
    m_batch->activateWindow();
}

} // namespace loom::ui
