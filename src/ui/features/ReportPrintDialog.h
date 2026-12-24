#pragma once

#include "reports/ReportLayout.h"
#include "ui/features/ColorTask.h"
#include "ui/features/ReportStore.h"

#include <QDialog>
#include <QPrinter>

#include <memory>

class QComboBox;
class QLabel;
class QPrintPreviewWidget;
class QPushButton;
class QToolButton;

namespace loom::ui {

/// Print preview with a choice of the template, and printing.
class ReportPrintDialog final : public QDialog {
    Q_OBJECT

public:
    ReportPrintDialog(FeatureHost& host, ReportStore& store, ReportSource source, int templateIndex, QWidget* parent = nullptr);

    [[nodiscard]] bool isUpToDate() const { return m_document && !m_task.isRunning(); }
    [[nodiscard]] const reports::ReportDocument* document() const { return m_document.get(); }
    /// Prints with the settings of `printer`, which a print dialog has made.
    void printTo(QPrinter& printer);

private:
    void layOut();
    void askAndPrint();

    FeatureHost& m_host;
    ReportStore& m_store;
    ReportSource m_source;
    std::shared_ptr<const reports::ReportDocument> m_document;
    QPrinter m_screen;  ///< for the preview only
    QPrinter m_printer; ///< remembers the user's choices
    QComboBox* m_template;
    QPrintPreviewWidget* m_preview;
    QToolButton* m_back;
    QToolButton* m_forward;
    QLabel* m_page;
    QPushButton* m_print;
    ColorTask m_task;
};

} // namespace loom::ui
