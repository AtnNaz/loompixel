#pragma once

#include "textile/JacquardExporter.h"
#include "textile/JacquardJob.h"
#include "ui/features/ColorTask.h"

#include <QDialog>
#include <QTimer>

#include <memory>
#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QRadioButton;

namespace loom::ui {

class ParamForm;

/// Asks for a file format and its settings, and says what the format cannot hold.
class JacquardExportDialog final : public QDialog {
    Q_OBJECT

public:
    /// The exporters must outlive the dialog.
    JacquardExportDialog(std::shared_ptr<const JacquardJob> job, const JacquardExporterRegistry& registry,
                         const std::string& format, QWidget* parent = nullptr);

    [[nodiscard]] const JacquardExporter* exporter() const;
    [[nodiscard]] ParamSet settings() const;

private:
    void showFormat();
    void check();

    std::shared_ptr<const JacquardJob> m_job;
    const JacquardExporterRegistry& m_registry;
    QComboBox* m_format;
    QLabel* m_description;
    ParamForm* m_form;
    QLabel* m_result;
    QPushButton* m_export;
    QTimer m_delay;
    ColorTask m_task;
};

/// A way to make the size of a design fit the repeats of its weaves.
struct SizeCorrection {
    enum class Kind { ChangeCanvas, RepeatDesign };
    Kind kind = Kind::ChangeCanvas;
    Size size;       ///< of the canvas afterwards
    int columns = 1; ///< for RepeatDesign
    int rows = 1;
};
/// What can be offered for a design, the least change first.
[[nodiscard]] std::vector<SizeCorrection> sizeCorrections(const JacquardJob& job);

class RepeatFitDialog final : public QDialog {
    Q_OBJECT

public:
    explicit RepeatFitDialog(const JacquardJob& job, QWidget* parent = nullptr);
    [[nodiscard]] SizeCorrection correction() const; ///< the chosen one

private:
    std::vector<SizeCorrection> m_corrections;
    std::vector<QRadioButton*> m_buttons;
};

} // namespace loom::ui
