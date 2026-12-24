#pragma once

#include "macros/Macro.h"
#include "macros/MacroRecorder.h"

#include <QDialog>
#include <QString>

#include <string>

class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace loom::ui {

/// Asks for the name and description of a macro.
class MacroDetailsDialog final : public QDialog {
    Q_OBJECT

public:
    MacroDetailsDialog(const QString& title, const QString& name, const QString& description, QWidget* parent = nullptr);
    [[nodiscard]] QString name() const;
    [[nodiscard]] QString description() const;

private:
    QLineEdit* m_name;
    QPlainTextEdit* m_description;
};

/// Shows what was recorded and, in plain words, what could not be, and asks what
/// to do with it.
class MacroRecordingDialog final : public QDialog {
    Q_OBJECT

public:
    enum Result { Continue = QDialog::Rejected, Save = QDialog::Accepted, Discard = 2 };

    /// Without `mayContinue`, the recording has ended for good.
    MacroRecordingDialog(const OperationRegistry& registry, const MacroRecorder::Recording& recording, bool mayContinue,
                         QWidget* parent = nullptr);
    [[nodiscard]] QString name() const;
    [[nodiscard]] QString description() const;
    void reject() override;

private:
    QLineEdit* m_name;
    QPlainTextEdit* m_description;
    bool m_mayContinue;
};

/// Lets the user pick one of all registered operations.
class MacroStepDialog final : public QDialog {
    Q_OBJECT

public:
    explicit MacroStepDialog(const OperationRegistry& registry, QWidget* parent = nullptr);
    /// Empty if nothing is chosen.
    [[nodiscard]] std::string operation() const;

private:
    void filter(const QString& text);

    QLineEdit* m_search;
    QTreeWidget* m_tree;
    QPushButton* m_ok;
};

} // namespace loom::ui
