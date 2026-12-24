#pragma once

#include "application/OperationRunner.h"

#include <QDialog>
#include <QPointer>
#include <QTimer>

class QCheckBox;
class QDialogButtonBox;
class QLabel;

namespace loom::ui {

class ParamForm;

/// Asks for the parameters of an operation, previews it on the canvas and runs
/// it. Works for every operation.
class OperationDialog final : public QDialog {
    Q_OBJECT

public:
    OperationDialog(OperationRunner& runner, DocumentSession& session, const Operation& operation, ParamSet values,
                    QWidget* parent = nullptr);
    [[nodiscard]] ParamSet values() const;
    void done(int result) override;

private:
    void updatePreview();

    OperationRunner& m_runner;
    QPointer<DocumentSession> m_session;
    std::string m_operation;
    ParamForm* m_form;
    QCheckBox* m_preview;
    QLabel* m_problem;
    QTimer m_delay;
};

} // namespace loom::ui
