#pragma once

#include "macros/Macro.h"

#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>

#include <vector>

namespace loom {

struct MacroEntry {
    QString id; ///< file name without its extension
    Macro macro;
    /// Set if the file could not be read. Such an entry can only be deleted.
    QString problem;
};

/// The user's macros: one .loommacro file each in a folder.
///
/// The list in memory is what counts while the program runs. Files are written
/// in the background, in order; failures are reported by failed().
class MacroLibrary final : public QObject {
    Q_OBJECT

public:
    explicit MacroLibrary(QString folder, QObject* parent = nullptr);
    /// Finishes writing.
    ~MacroLibrary() override;

    /// Reads the folder in the background and then sends changed().
    void load();
    [[nodiscard]] bool isLoaded() const { return m_loaded; }

    /// Sorted by name.
    [[nodiscard]] const std::vector<MacroEntry>& entries() const { return m_entries; }
    [[nodiscard]] const MacroEntry* find(const QString& id) const;

    /// Returns the new id. If the name is taken, a number is added to it.
    QString add(Macro macro);
    /// Replaces a macro, also under a new name; the same rule for names applies.
    /// Several changes in a short time are written once.
    void update(const QString& id, Macro macro);
    void remove(const QString& id);

    /// Writes what is still waiting and returns when it is on disk.
    void flush();

Q_SIGNALS:
    void changed();
    void failed(const QString& title, const QString& reason);

private:
    [[nodiscard]] QString pathOf(const QString& id) const;
    [[nodiscard]] QString uniqueName(const QString& name, const QString& exceptId) const;
    void sort();
    void writePending();

    QString m_folder;
    std::vector<MacroEntry> m_entries;
    QSet<QString> m_unwritten;
    QSet<QString> m_removed;
    QTimer m_writeDelay;
    QThreadPool m_pool; ///< one thread, which keeps the order of writes
    bool m_loaded = false;
};

} // namespace loom
