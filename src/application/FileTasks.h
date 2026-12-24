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
};

[[nodiscard]] bool isProjectPath(const QString& path);

} // namespace loom
