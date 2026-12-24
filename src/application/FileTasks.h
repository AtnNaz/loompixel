#pragma once

#include "core/Result.h"
#include "fileio/ImageFile.h"
#include "fileio/ProjectFile.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <functional>

namespace loom {

/// Runs file operations on a worker thread. Each callback runs on the thread of
/// its `context` object and is dropped if that object dies first. The work
/// itself always completes: destroying FileTasks waits for it.
class FileTasks final : public QObject {
    Q_OBJECT

public:
    explicit FileTasks(QObject* parent = nullptr);
    ~FileTasks() override;

    void open(const QString& path, QObject* context, std::function<void(Result<project::Loaded>)> done);
    void save(DocumentState snapshot, const QString& path, QObject* context, std::function<void(Status)> done);
    void exportImage(DocumentState snapshot, const QString& path, const ExportOptions& options, QObject* context,
                     std::function<void(Status)> done);
    /// Any other slow work. `work` runs on the worker thread.
    void runTask(const QString& description, QObject* context, std::function<Status()> work,
                 std::function<void(Status)> done);

    /// Whether saving keeps the previous version as a ".bak" file.
    void setKeepBackup(bool keep) { m_keepBackup = keep; }

    [[nodiscard]] bool isBusy() const { return !m_active.isEmpty(); }
    /// Descriptions of the running operations, oldest first.
    [[nodiscard]] QStringList activeTasks() const { return m_active; }

Q_SIGNALS:
    void activityChanged();

private:
    template <typename T>
    void run(const QString& description, QObject* context, std::function<Result<T>()> work,
             std::function<void(Result<T>)> done);

    QThreadPool m_pool;
    QStringList m_active;
    bool m_keepBackup = false;
};

[[nodiscard]] bool isProjectPath(const QString& path);
/// Whether two paths lead to the same file, also through links. Unlike
/// QFileInfo's comparison it does not take two missing files for the same one.
[[nodiscard]] bool isSameFile(const QString& first, const QString& second);

} // namespace loom
