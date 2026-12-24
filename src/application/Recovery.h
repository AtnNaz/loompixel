#pragma once

#include "application/DocumentSession.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <memory>
#include <vector>

namespace loom {

/// A design that was open, with unsaved changes, when LoomPixel ended abnormally.
struct RecoverableDocument {
    QString copyPath;     ///< the recovery copy, a normal project file
    QString originalPath; ///< empty if the design had never been saved
    QString name;
    QDateTime savedAt;
};

/// Keeps recovery copies of modified designs in the application's data folder.
///
/// Every running instance has its own folder with a lock file. A folder whose
/// lock has no living owner belongs to a crashed instance. The user's own files
/// are never written.
class Recovery final : public QObject {
    Q_OBJECT

public:
    /// `root` is a parameter for tests; use defaultRoot().
    explicit Recovery(const QString& root, QObject* parent = nullptr);
    ~Recovery() override; ///< a normal end removes this instance's folder

    [[nodiscard]] static QString defaultRoot();
    [[nodiscard]] bool isActive() const { return m_lock != nullptr; }

    /// Zero switches recovery copies off.
    void setInterval(int seconds);

    /// Starts to keep copies of a design until it is closed.
    void watch(DocumentSession* session);

    /// Copies left behind by crashed instances. The folders stay locked by this
    /// instance, so a second one does not offer them again.
    [[nodiscard]] QList<RecoverableDocument> findRecoverable();
    /// Deletes everything findRecoverable() has returned.
    void discardRecoverable();

    /// Writes copies of all modified designs now. For tests and before risky
    /// moments; normally the timer does it. Returns before they are written.
    void saveCopies();
    void waitForWrites() { m_pool.waitForDone(); }
    /// Whether every modified design has a complete copy of its present content.
    [[nodiscard]] bool allCopiesWritten() const;

private:
    enum class Outcome { Running, Written, Failed };
    struct Entry {
        QString base; ///< file name without extension
        UndoStack::StateId copied = 0; ///< content of the last copy that was started
        bool hasCopy = false;          ///< files may exist
        std::shared_ptr<std::atomic<Outcome>> outcome; ///< of that copy
    };
    void removeCopy(const QString& base);

    QString m_root;
    QString m_directory;
    std::unique_ptr<QLockFile> m_lock;
    QHash<DocumentSession*, Entry> m_entries;
    QList<QString> m_foundDirectories;
    std::vector<std::unique_ptr<QLockFile>> m_foundLocks;
    QTimer m_timer;
    QThreadPool m_pool;
};

} // namespace loom
