#include "application/OperationRunner.h"

#include "core/Logger.h"

#include <QtConcurrentRun>

#include <new>

namespace loom {

OperationRunner::OperationRunner(QObject* parent) : QObject(parent)
{
    // Operations use every core themselves; two at once only cost memory.
    m_pool.setMaxThreadCount(1);
}

OperationRunner::~OperationRunner()
{
    cancel();
    if (m_preview)
        *m_preview = true;
    m_pool.waitForDone();
}

void OperationRunner::cancel()
{
    if (m_running)
        *m_running = true;
}

OperationRunner::Work OperationRunner::workOf(const std::string& id, const ParamSet& parameters) const
{
    return [this, id, parameters](DocumentState state, const OperationContext& context) {
        return m_registry.run(id, std::move(state), parameters, context);
    };
}

void OperationRunner::start(DocumentSession& session, Work work, const CancelFlag& flag,
                            std::function<void(Result<DocumentState>)> done)
{
    auto guarded = [this, work = std::move(work), flag,
                    state = session.document().snapshot()]() mutable -> Result<DocumentState> {
        if (*flag)
            return cancelledError();
        OperationContext context;
        context.cancelled = [flag] { return flag->load(); };
        context.progress = [this, flag](double fraction) {
            QMetaObject::invokeMethod(this, [this, flag, fraction] {
                if (flag == m_running)
                    Q_EMIT progressChanged(fraction);
            });
        };
        try {
            return work(std::move(state), context);
        } catch (const std::bad_alloc&) {
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
        } catch (const std::exception& e) {
            return Error{ErrorCode::Internal, e.what()};
        }
    };
    QtConcurrent::run(&m_pool, std::move(guarded))
        .then(this, [done = std::move(done)](QFuture<Result<DocumentState>> future) { done(future.takeResult()); });
}

void OperationRunner::run(DocumentSession& session, const std::string& id, const ParamSet& parameters,
                          std::function<void(Status)> done)
{
    const Operation* operation = m_registry.find(id);
    if (!operation) {
        if (done)
            done(Error{ErrorCode::InvalidArgument, "Unknown operation."});
        return;
    }
    runAndApply(session, operation->label, workOf(id, parameters),
                [this, id, parameters] { Q_EMIT operationApplied(id, parameters); }, std::move(done));
}

void OperationRunner::runWork(DocumentSession& session, const std::string& name, Work work,
                              std::function<void(Status)> done)
{
    runAndApply(session, name, std::move(work), {}, std::move(done));
}

void OperationRunner::runAndApply(DocumentSession& session, const std::string& name, Work work,
                                  std::function<void()> applied, std::function<void(Status)> done)
{
    if (isRunning()) {
        if (done)
            done(Error{ErrorCode::InvalidArgument, "Another operation is still running."});
        return;
    }
    endPreview(session);
    m_running = std::make_shared<std::atomic<bool>>(false);
    m_label = QString::fromStdString(name);
    session.setBusy(true);
    Q_EMIT activityChanged();

    const UndoStack::StateId before = session.document().stateId();
    start(session, std::move(work), m_running,
          [this, guard = QPointer<DocumentSession>(&session), before, name, applied = std::move(applied),
           done = std::move(done)](Result<DocumentState> result) {
              const bool cancelled = *m_running;
              m_running.reset();
              m_label.clear();
              if (guard)
                  guard->setBusy(false);
              Q_EMIT activityChanged();
              if (!guard)
                  return;
              Status status = okStatus();
              if (cancelled) {
                  status = cancelledError();
              } else if (!result) {
                  status = result.error();
              } else if (guard->document().stateId() != before || guard->document().isEditing()) {
                  status = Error{ErrorCode::InvalidArgument, "The design was changed while the operation was running."};
              } else {
                  DocumentState next = std::move(result).value();
                  // Changes made meanwhile that are not part of the history.
                  const DocumentState& current = guard->document().state();
                  next.rapport = next.rapport.withViewOf(current.rapport);
                  if (guard->document().apply(std::move(next), name) && applied)
                      applied();
              }
              if (!status && status.error().code != ErrorCode::Cancelled)
                  log::warning("operation", name + ": " + status.error().message);
              if (done)
                  done(std::move(status));
          });
}

void OperationRunner::preview(DocumentSession& session, const std::string& id, const ParamSet& parameters,
                              std::function<void(Status)> done)
{
    if (m_preview)
        *m_preview = true;
    if (isRunning())
        return;
    const CancelFlag flag = m_preview = std::make_shared<std::atomic<bool>>(false);
    const UndoStack::StateId before = session.document().stateId();
    start(session, workOf(id, parameters), flag,
          [this, flag, before, guard = QPointer<DocumentSession>(&session),
           done = std::move(done)](Result<DocumentState> result) {
              if (*flag || flag != m_preview || !guard || guard->document().stateId() != before)
                  return;
              m_preview.reset();
              if (result)
                  guard->document().setPreview(std::move(result).value());
              if (done)
                  done(result ? okStatus() : Status(result.error()));
          });
}

void OperationRunner::endPreview(DocumentSession& session)
{
    if (m_preview) {
        *m_preview = true;
        m_preview.reset();
    }
    session.document().clearPreview();
}

} // namespace loom
