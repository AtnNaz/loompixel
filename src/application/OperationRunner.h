#pragma once

#include "application/DocumentSession.h"
#include "operations/Operation.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace loom {

/// Runs operations on a worker thread against a snapshot and applies the result
/// as one undo step. One operation runs at a time.
class OperationRunner final : public QObject {
    Q_OBJECT

public:
    explicit OperationRunner(QObject* parent = nullptr);
    ~OperationRunner() override;

    [[nodiscard]] OperationRegistry& registry() { return m_registry; }
    [[nodiscard]] const OperationRegistry& registry() const { return m_registry; }

    /// `done` is called on this thread, unless the session is closed first. The
    /// result is discarded with an error if the design changed meanwhile.
    void run(DocumentSession& session, const std::string& id, const ParamSet& parameters,
             std::function<void(Status)> done);

    /// Shows the result on the canvas without changing the design. A newer call
    /// replaces one that is still running. `done` reports errors.
    void preview(DocumentSession& session, const std::string& id, const ParamSet& parameters,
                 std::function<void(Status)> done = {});
    /// Also stops a preview that is being computed.
    void endPreview(DocumentSession& session);

    [[nodiscard]] bool isRunning() const { return m_running != nullptr; }
    [[nodiscard]] QString runningLabel() const { return m_label; }
    void cancel();

Q_SIGNALS:
    void activityChanged();
    void progressChanged(double fraction);
    /// After a successful run(). Macros record this.
    void operationApplied(const std::string& id, const loom::ParamSet& parameters);

private:
    using CancelFlag = std::shared_ptr<std::atomic<bool>>;
    void start(DocumentSession& session, const std::string& id, const ParamSet& parameters, const CancelFlag& flag,
               std::function<void(Result<DocumentState>)> done);

    OperationRegistry m_registry;
    QThreadPool m_pool;
    CancelFlag m_running;
    CancelFlag m_preview;
    QString m_label;
};

} // namespace loom
