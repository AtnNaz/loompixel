#pragma once

#include <QAction>
#include <QKeySequence>
#include <QList>
#include <QObject>
#include <QString>

class QSettings;
class QWidget;

namespace loom::ui {

/// Every command of the main window under a stable id, with its default and
/// user-defined shortcut.
class ActionRegistry final : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString id;
        QString name; ///< plain text; the action's own text may change ("Undo Pencil")
        QAction* action = nullptr;
        QList<QKeySequence> defaultShortcuts;
        QString iconName;
    };

    explicit ActionRegistry(QWidget* window);

    /// Creates an action owned by the window and active in all of it.
    QAction* add(const QString& id, const QString& text, const QList<QKeySequence>& shortcuts = {},
                 const QString& iconName = {});

    [[nodiscard]] const QList<Entry>& entries() const { return m_entries; }
    void refreshIcons();

    void loadShortcuts(QSettings& settings);
    /// Stores only shortcuts that differ from their defaults.
    void saveShortcuts(QSettings& settings) const;

private:
    static void updateToolTip(const Entry& entry);

    QWidget* m_window;
    QList<Entry> m_entries;
};

} // namespace loom::ui
