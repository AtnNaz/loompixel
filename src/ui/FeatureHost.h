#pragma once

#include "application/DocumentSession.h"
#include "application/EditorState.h"
#include "application/FileTasks.h"
#include "application/OperationRunner.h"

#include <QIcon>
#include <QKeySequence>
#include <QList>
#include <QString>

#include <functional>

class QAction;
class QDockWidget;
class QMenu;
class QObject;
class QWidget;

namespace loom::ui {

class CanvasViewport;

/// Top-level menus in their order, and submenus. A menu stays hidden until
/// something is added to it.
enum class MenuId {
    File, Edit, View, Image, Design, Colors, Rapport, Motifs, Tools, Textile, Production, Window, Help,
    Select,    ///< submenu of Edit
    Transform, ///< submenu of Edit
    Layers, ///< submenu of Design
};

/// What a feature module may use of the main window. Each file in ui/features
/// implements one install...Feature(FeatureHost&) function, which adds the
/// feature's operations, tools, menu entries and panels. Features do not know
/// each other or the main window.
class FeatureHost {
public:
    virtual ~FeatureHost() = default;

    [[nodiscard]] virtual QWidget* window() = 0; ///< parent for dialogs
    [[nodiscard]] virtual EditorState& editor() = 0;
    [[nodiscard]] virtual FileTasks& fileTasks() = 0;
    [[nodiscard]] virtual OperationRunner& operations() = 0;

    /// Null when no document is open.
    [[nodiscard]] virtual DocumentSession* currentSession() = 0;
    [[nodiscard]] virtual CanvasViewport* currentViewport() = 0;
    [[nodiscard]] virtual QList<DocumentSession*> sessions() = 0;
    virtual DocumentSession* addDocument(DocumentState state, const QString& untitledName) = 0;

    /// Calls back at once and whenever another document becomes current (null
    /// when the last one closes). Ends when `context` is destroyed.
    virtual void onSessionChanged(QObject* context, std::function<void(DocumentSession*)> callback) = 0;
    /// Calls back for changes of the current document.
    virtual void onDocumentChanged(QObject* context,
                                   std::function<void(DocumentSession&, const DocumentChange&)> callback) = 0;

    [[nodiscard]] virtual QMenu* menu(MenuId id) = 0;
    /// Adds a command with a stable id and an editable shortcut to a menu. It is
    /// disabled while no document is open, unless `needsDocument` is false.
    virtual QAction* addAction(MenuId menu, const QString& id, const QString& text, std::function<void()> handler,
                               const QList<QKeySequence>& shortcuts = {}, const QString& icon = {},
                               bool needsDocument = true) = 0;
    /// Adds a menu entry for a registered operation; its id becomes the action
    /// id. Shows the dialog first if the operation has parameters.
    virtual QAction* addOperationAction(MenuId menu, const std::string& operation,
                                        const QList<QKeySequence>& shortcuts = {}, const QString& icon = {})
        = 0;
    /// Runs an operation with given values, without a dialog, and reports
    /// failures to the user.
    virtual void runOperation(const std::string& operation, const ParamSet& parameters) = 0;
    /// The same with the parameter dialog and preview.
    virtual void askAndRunOperation(const std::string& operation) = 0;

    /// Adds a dockable panel on the right, listed in the Window menu. Panels
    /// with the same `tabGroup` share one place as tabs. Use "colors" for colour
    /// work and "design" for everything else.
    virtual QDockWidget* addPanel(const QString& id, const QString& title, QWidget* content, bool visibleByDefault,
                                  const QString& tabGroup = {})
        = 0;

    virtual void showStatus(const QString& text) = 0; ///< for a few seconds
    virtual void showError(const QString& title, const QString& text) = 0;

    /// Folder for the next file dialog, and remembering the one just used.
    [[nodiscard]] virtual QString lastDirectory() const = 0;
    virtual void rememberDirectory(const QString& path) = 0;
};

} // namespace loom::ui
