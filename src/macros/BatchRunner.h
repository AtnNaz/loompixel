#pragma once

#include "application/FileTasks.h"
#include "macros/BatchFiles.h"
#include "macros/Macro.h"

#include <QList>
#include <QObject>
#include <QSemaphore>
#include <QString>
#include <QStringList>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace loom {

enum class BatchFormat { Png, Tiff, Jpeg, Bmp, Project };

struct BatchSettings {
    QStringList inputs; ///< files and folders
    bool subfolders = false;
    /// Creates the subfolders of the inputs in the output folder, too.
    bool keepSubfolders = true;
    std::optional<Macro> macro; ///< without one, files are only converted
    QString outputFolder;
    BatchFormat format = BatchFormat::Png;
    int jpegQuality = 95;
    QString fileName; ///< see expandFileNamePattern()
    CollisionPolicy collisions = CollisionPolicy::Number;
    bool mayReplaceInputs = false; ///< only with CollisionPolicy::Overwrite
};

enum class BatchStatus { Done, Skipped, Failed, Cancelled };

struct BatchResult {
    QString input;
    QString output; ///< empty if nothing was written
    BatchStatus status = BatchStatus::Cancelled;
    QString message; ///< reason, or remarks on a file that was done
    double seconds = 0.0;
};

/// Why these settings cannot be used, or nothing.
[[nodiscard]] std::optional<QString> batchProblem(const OperationRegistry& registry, const BatchSettings& settings);

/// Loads one file, runs the macro and writes the result.
[[nodiscard]] BatchResult processBatchFile(const OperationRegistry& registry, const BatchSettings& settings,
                                           const BatchFile& file, int index, int count, OutputNames& names,
                                           const QDate& date, const OperationContext& context);

[[nodiscard]] QString batchStatusName(BatchStatus status);
/// UTF-8 with a byte order mark, which spreadsheet programs need.
[[nodiscard]] QByteArray batchLog(const std::vector<BatchResult>& results);

/// Processes files one after another in the background. A file that fails does
/// not stop the others.
class BatchRunner final : public QObject {
    Q_OBJECT

public:
    explicit BatchRunner(QObject* parent = nullptr);
    /// Cancels and waits for the worker.
    ~BatchRunner() override;

    /// `settings` must have no batchProblem(). Works on a copy of the registry.
    void start(FileTasks& tasks, const OperationRegistry& registry, BatchSettings settings);
    void cancel();
    [[nodiscard]] bool isRunning() const { return m_cancel != nullptr; }
    [[nodiscard]] bool isCancelling() const { return m_cancel && *m_cancel; }
    /// Of the present or last run. Files that were not reached have none.
    [[nodiscard]] const std::vector<BatchResult>& results() const { return m_results; }
    [[nodiscard]] const std::vector<BatchFile>& files() const { return m_files; }

Q_SIGNALS:
    void filesFound(); ///< files() is complete
    void fileStarted(int index);
    void fileFinished(int index); ///< its result is the last one in results()
    void progressChanged(double fraction); ///< of the whole run
    void finished();

private:
    using CancelFlag = std::shared_ptr<std::atomic<bool>>;

    CancelFlag m_cancel; ///< set while running
    QSemaphore m_idle{1};
    std::vector<BatchFile> m_files;
    std::vector<BatchResult> m_results;
};

} // namespace loom
