#pragma once

#include "application/DocumentSession.h"
#include "application/EditorState.h"
#include "application/FileTasks.h"
#include "application/OperationRunner.h"
#include "ui/FeatureHost.h"
#include "ui/Theme.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QMap>
#include <QSet>

#include <functional>
#include <map>
#include <string>
#include <optional>
#include <vector>

class QLabel;
class QMenu;
class QProgressBar;
class QTabWidget;
class QToolButton;

namespace loom::ui {

class ActionRegistry;
class CanvasView;
class ColorPanel;
class DesignPanel;
class ToolPanel;

class MainWindow final : public QMainWindow, private FeatureHost {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// Opens projects and images; a project that is already open is shown.
    void openPaths(const QStringList& paths);
    DocumentSession* addDocument(DocumentState state, const QString& untitledName, const QString& projectPath);

    [[nodiscard]] DocumentSession* currentSession() override;
    [[nodiscard]] CanvasView* currentView() const;
    [[nodiscard]] EditorState& editor() override { return m_editor; }
    [[nodiscard]] OperationRunner& operations() override { return m_operations; }
    void runOperation(const std::string& operation, const ParamSet& parameters) override;
    [[nodiscard]] ActionRegistry& actionRegistry() { return *m_actions; }
    /// Whether another tab than that of `session` has this file open.
    [[nodiscard]] bool isOpenElsewhere(const QString& path, const DocumentSession* session) const;

Q_SIGNALS:
    void currentSessionChanged(loom::DocumentSession* session);

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    // FeatureHost
    QWidget* window() override { return this; }
    FileTasks& fileTasks() override { return m_tasks; }
    CanvasViewport* currentViewport() override;
    QList<DocumentSession*> sessions() override;
    DocumentSession* addDocument(DocumentState state, const QString& untitledName) override
    {
        return addDocument(std::move(state), untitledName, QString());
    }
    void onSessionChanged(QObject* context, std::function<void(DocumentSession*)> callback) override;
    void onDocumentChanged(QObject* context,
                           std::function<void(DocumentSession&, const DocumentChange&)> callback) override;
    QMenu* menu(MenuId id) override;
    QAction* addAction(MenuId menu, const QString& id, const QString& text, std::function<void()> handler,
                       const QList<QKeySequence>& shortcuts, const QString& icon, bool needsDocument) override;
    QAction* addOperationAction(MenuId menu, const std::string& operation, const QList<QKeySequence>& shortcuts,
                                const QString& icon) override;
    void askAndRunOperation(const std::string& operation) override;
    QDockWidget* addPanel(const QString& id, const QString& title, QWidget* content, bool visibleByDefault,
                          const QString& tabGroup) override;
    void showStatus(const QString& text) override;
    void showError(const QString& title, const QString& text) override;
    QString lastDirectory() const override;
    void rememberDirectory(const QString& path) override;

    struct Tab {
        CanvasView* view = nullptr;
        DocumentSession* session = nullptr;
    };

    void createActions();
    void createMenus();
    void createToolBars();
    void createToolActions();
    void createMenuBar();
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
    /// A text field in a panel applies its content when it loses the focus.
    static void commitFocusedField(bool keepFocus);
    void exportDesign();
    void editCanvasSize();
    void editGrid();
    void editShortcuts();
    void showAbout();
    void saveLogs();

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
    [[nodiscard]] int tabOf(const DocumentSession* session) const;
    [[nodiscard]] int tabOfFile(const QString& path) const;

    EditorState m_editor;
    FileTasks m_tasks;
    OperationRunner m_operations;
    ActionRegistry* m_actions;
    QTabWidget* m_tabs;
    std::vector<Tab> m_documents; ///< in tab order
    ColorPanel* m_colorPanel = nullptr;
    ToolPanel* m_toolPanel = nullptr;
    DesignPanel* m_designPanel = nullptr;
    QMenu* m_recentMenu = nullptr;
    QMap<int, QMenu*> m_menus;
    QList<QAction*> m_documentActions; ///< need an open document
    QHash<QAction*, std::string> m_operationActions;
    QHash<QString, QDockWidget*> m_tabGroups;
    std::map<std::string, ParamSet> m_lastParameters; ///< per operation, this session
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
    QToolButton* m_statusCancel = nullptr;
};

} // namespace loom::ui
