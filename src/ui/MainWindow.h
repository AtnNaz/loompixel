#pragma once

#include "application/DocumentSession.h"
#include "application/EditorState.h"
#include "application/FileTasks.h"
#include "ui/Theme.h"

#include <QHash>
#include <QMainWindow>
#include <QSet>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QMenu;
class QProgressBar;
class QTabWidget;

namespace loom::ui {

class ActionRegistry;
class CanvasView;
class ColorPanel;
class DesignPanel;
class ToolPanel;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens projects and images; a project that is already open is shown.
    void openPaths(const QStringList& paths);
    DocumentSession* addDocument(DocumentState state, const QString& untitledName, const QString& projectPath = {});

    [[nodiscard]] DocumentSession* currentSession() const;
    [[nodiscard]] CanvasView* currentView() const;
    [[nodiscard]] EditorState& editor() { return m_editor; }
    [[nodiscard]] ActionRegistry& actionRegistry() { return *m_actions; }

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    struct Tab {
        CanvasView* view = nullptr;
        DocumentSession* session = nullptr;
    };

    void createActions();
    void createMenus();
    void createToolBars();
    void createPanels();
    void createStatusBar();
    void loadSettings();
    void saveSettings();
    void resetLayout();

    void newDesign();
    void openFiles();
    void closeTab(int index);
    void removeTab(const DocumentSession* session);
    void save(DocumentSession* session, std::function<void(bool saved)> done = {});
    void saveAs(DocumentSession* session, std::function<void(bool saved)> done = {});
    void saveTo(DocumentSession* session, const QString& path, std::function<void(bool saved)> done);
    /// Asks about unsaved changes. `done(true)` means the document may go.
    void confirmClose(DocumentSession* session, std::function<void(bool mayClose)> done);
    void continueQuit();
    void abortQuit();
    /// Ends strokes and applies typed values before the document is used.
    void commitPendingInput(DocumentSession* session);
    void exportDesign();
    void editCanvasSize();
    void editGrid();
    void editShortcuts();
    void showAbout();

    void setTheme(Theme theme);
    void setGpuEnabled(bool enabled);
    void changeBrushSize(int direction);
    void addRecentFile(const QString& path);
    void rebuildRecentMenu();
    void onCurrentTabChanged();
    void updateActions();
    void updateTitles();
    void updateViewStatus();
    void updateHover(std::optional<Point> pixel);
    void showError(const QString& title, const QString& message);
    [[nodiscard]] int tabOf(const DocumentSession* session) const;
    [[nodiscard]] QString lastDirectory() const;
    void rememberDirectory(const QString& path);

    EditorState m_editor;
    FileTasks m_tasks;
    ActionRegistry* m_actions;
    QTabWidget* m_tabs;
    std::vector<Tab> m_documents; ///< in tab order
    ColorPanel* m_colorPanel = nullptr;
    ToolPanel* m_toolPanel = nullptr;
    DesignPanel* m_designPanel = nullptr;
    QMenu* m_recentMenu = nullptr;
    QByteArray m_defaultLayout;
    Theme m_theme = Theme::Dark;
    QSet<QString> m_opening; ///< paths being loaded
    int m_untitledCount = 0;
    bool m_quitting = false;
    /// Documents that may go, and the content the user agreed to that for.
    QHash<const DocumentSession*, UndoStack::StateId> m_quitDecisions;
    bool m_quitConfirmed = false;

    QLabel* m_statusPosition = nullptr;
    QLabel* m_statusZoom = nullptr;
    QLabel* m_statusCanvas = nullptr;
    QLabel* m_statusColor = nullptr;
    QLabel* m_statusTool = nullptr;
    QLabel* m_statusBackend = nullptr;
    QLabel* m_statusTask = nullptr;
    QProgressBar* m_statusBusy = nullptr;
};

} // namespace loom::ui
