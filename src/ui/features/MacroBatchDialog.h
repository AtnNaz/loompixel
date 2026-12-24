#pragma once

#include "macros/BatchRunner.h"
#include "macros/MacroLibrary.h"
#include "ui/FeatureHost.h"

#include <QDialog>
#include <QString>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace loom::ui {

/// Runs a macro on many files. Not modal: the user can go on working meanwhile,
/// and it needs no open design.
class MacroBatchDialog final : public QDialog {
    Q_OBJECT

public:
    MacroBatchDialog(FeatureHost& host, const MacroLibrary& library, QWidget* parent = nullptr);

    void selectMacro(const QString& id);
    void addInputs(const QStringList& paths);
    [[nodiscard]] bool isRunning() const { return m_runner.isRunning(); }
    void cancel();
    void reject() override; ///< asks first while files are processed

private:
    void refreshMacros();
    void addFiles();
    void addFolder();
    void chooseOutput();
    [[nodiscard]] BatchSettings settings() const;
    [[nodiscard]] QString selectedMacro() const;
    void updateState();
    void start();
    [[nodiscard]] bool confirm(const BatchSettings& settings);
    void showFiles();
    void showResult(int row, const BatchResult& result);
    void showFinished();
    void saveLog();
    void loadPreferences();
    void savePreferences() const;

    FeatureHost& m_host;
    const MacroLibrary& m_library;
    BatchRunner m_runner;
    QGroupBox* m_source;
    QGroupBox* m_target;
    QListWidget* m_inputs;
    QPushButton* m_removeInput;
    QCheckBox* m_subfolders;
    QComboBox* m_macro;
    QLineEdit* m_output;
    QCheckBox* m_keepSubfolders;
    QComboBox* m_format;
    QSpinBox* m_quality;
    QLineEdit* m_fileName;
    QLabel* m_example;
    QComboBox* m_collisions;
    QCheckBox* m_replaceInputs;
    QTableWidget* m_table;
    QProgressBar* m_progress;
    QLabel* m_message;
    QPushButton* m_start;
    QPushButton* m_stop;
    QPushButton* m_log;
};

} // namespace loom::ui
