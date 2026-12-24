#pragma once

#include "operations/Parameters.h"
#include "reports/ReportLayout.h"
#include "ui/features/ColorTask.h"
#include "ui/features/ReportStore.h"

#include <QDialog>
#include <QTimer>

#include <functional>
#include <memory>

class QComboBox;
class QLabel;
class QListWidget;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QTabWidget;
class QToolButton;

namespace loom::ui {

class FeatureHost;
class ParamForm;

/// Edits report templates beside a preview with the current design. Changes are
/// kept at once; built-in templates have to be duplicated first.
class ReportDesigner final : public QDialog {
    Q_OBJECT

public:
    ReportDesigner(FeatureHost& host, ReportStore& store, ReportSource source, QWidget* parent = nullptr);

    /// Whether the preview shows the template as it is now.
    [[nodiscard]] bool isUpToDate() const { return m_document && !m_task.isRunning() && !m_delay.isActive() && !m_relayout; }
    [[nodiscard]] const reports::ReportDocument* document() const { return m_document.get(); }
    [[nodiscard]] int pageIndex() const { return m_page; }
    [[nodiscard]] int currentTemplate() const { return m_index; }

    void done(int result) override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* createEditor();
    QWidget* createPreview();
    [[nodiscard]] const reports::ReportTemplate& report() const;

    void rebuildTemplateList(int current);
    void selectTemplate(int index);
    /// Changes the template and schedules saving and the preview.
    void change(const std::function<void(reports::ReportTemplate&)>& edit);
    void saveNow();
    void duplicateTemplate();
    void renameTemplate();
    void deleteTemplate();
    void importTemplate();
    void exportTemplate();

    void showBlocks(int current);
    void showBlockOptions();
    void showPageOptions();
    void addBlock(reports::BlockType type);
    void moveBlock(int by);
    void updateButtons();

    void refreshPreview();
    void showPage(int page);

    FeatureHost& m_host;
    ReportStore& m_store;
    ReportSource m_source;
    int m_index = -1;
    bool m_loading = false;
    bool m_unsaved = false;

    QComboBox* m_templates = nullptr;
    QMenu* m_templateMenu = nullptr;
    QAction* m_rename = nullptr;
    QAction* m_delete = nullptr;
    QWidget* m_builtInHint = nullptr;
    QTabWidget* m_tabs = nullptr;
    QListWidget* m_blocks = nullptr;
    QToolButton* m_removeBlock = nullptr;
    QToolButton* m_up = nullptr;
    QToolButton* m_down = nullptr;
    QWidget* m_blockOptions = nullptr;
    ParamForm* m_blockForm = nullptr;
    QLabel* m_textLabel = nullptr;
    QPlainTextEdit* m_text = nullptr;
    ParamForm* m_pageForm = nullptr;

    std::shared_ptr<const reports::ReportDocument> m_document;
    int m_page = 0;
    bool m_relayout = true; ///< the pages are out of date, not only the picture
    QScrollArea* m_area = nullptr;
    QLabel* m_picture = nullptr;
    QLabel* m_pageLabel = nullptr;
    QToolButton* m_back = nullptr;
    QToolButton* m_forward = nullptr;
    QComboBox* m_zoom = nullptr;
    QLabel* m_status = nullptr;
    QTimer m_delay;
    QTimer m_saveSoon;
    ColorTask m_task;
};

} // namespace loom::ui
