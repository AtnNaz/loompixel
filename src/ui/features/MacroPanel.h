#pragma once

#include "macros/MacroLibrary.h"
#include "macros/MacroRecorder.h"
#include "macros/MacroTemplates.h"
#include "ui/FeatureHost.h"

#include <QList>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QMenu;
class QPushButton;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace loom::ui {

class MacroBatchDialog;
class ParamForm;

/// The macro library with an editor for steps, and the commands of the Tools
/// menu that work with macros.
class MacroPanel final : public QWidget {
    Q_OBJECT

public:
    explicit MacroPanel(FeatureHost& host, QWidget* parent = nullptr);

    void setActions(const QList<QAction*>& buttons, const QList<QAction*>& contextMenu);
    /// Id of the chosen macro or template; empty if there is none.
    [[nodiscard]] QString selectedId() const;
    [[nodiscard]] bool isTemplateSelected() const;
    [[nodiscard]] const MacroRecorder& recorder() const { return m_recorder; }

    void toggleRecording();
    void runSelected();
    void runOnAllDesigns();
    void run(const QString& id);
    void createNew();
    void editDetails();
    void duplicateSelected();
    void deleteSelected();
    void importFiles();
    void importPaths(const QStringList& paths);
    void exportSelected();
    void exportTo(const QString& path);
    void showBatch();
    /// Adds one entry for each macro that can be run.
    void fillRunMenu(QMenu& menu);

Q_SIGNALS:
    void selectionChanged();
    /// A command needs a macro, but none is chosen.
    void selectionNeeded();

protected:
    /// Closing the main window must not lose a recording, and the Delete key in
    /// the lists must not reach the design.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    [[nodiscard]] const Macro* macro(const QString& id) const;
    [[nodiscard]] const OperationRegistry& registry() const { return m_host.operations().registry(); }
    void refreshList();
    void select(const QString& id);

    // Steps of the chosen macro.
    [[nodiscard]] int currentStep() const;
    void refreshSteps(int select);
    void showParameters();
    void updateStepButtons();
    void change(const std::function<void(Macro&)>& edit, int select);
    void addStep();
    void moveStep(int distance);
    void removeStep();

    /// False if the user wants to go on recording.
    bool finishRecording(bool mayContinue);
    void showRecordingState();
    [[nodiscard]] bool confirmRun(const Macro& macro, int designs);
    [[nodiscard]] bool refuseWhileBusy();
    /// Runs the macro on one design after another and reports all problems at the end.
    void runOn(QList<QPointer<DocumentSession>> sessions, const Macro& macro, bool several, QStringList problems = {});

    FeatureHost& m_host;
    MacroLibrary m_library;
    MacroRecorder m_recorder;
    std::vector<MacroTemplate> m_templates;
    QList<QAction*> m_contextActions;
    QTreeWidget* m_list;
    QWidget* m_buttons;
    QLabel* m_description;
    QTreeWidget* m_steps;
    QToolButton* m_addStep;
    QToolButton* m_up;
    QToolButton* m_down;
    QToolButton* m_removeStep;
    QLabel* m_problem;
    QPushButton* m_repair;
    ParamForm* m_form;
    QToolButton* m_recordingStatus; ///< in the status bar
    QPointer<MacroBatchDialog> m_batch;
    QString m_shownForm; ///< which operation of which macro the form is built for
    bool m_refreshing = false;
    bool m_changing = false; ///< a step is being edited here
};

} // namespace loom::ui
