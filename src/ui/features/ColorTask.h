#pragma once

#include "core/Result.h"
#include "operations/Operation.h"

#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <atomic>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <utility>

namespace loom::ui {

/// A calculation off the UI thread of which only the newest counts: starting
/// another one cancels it. The result arrives on the thread of `context`, which
/// must own this object.
class ColorTask {
public:
    explicit ColorTask(QObject* context) : m_context(context) { m_pool.setMaxThreadCount(1); }
    ~ColorTask()
    {
        cancel();
        m_pool.waitForDone();
    }
    ColorTask(const ColorTask&) = delete;
    ColorTask& operator=(const ColorTask&) = delete;

    [[nodiscard]] bool isRunning() const { return m_cancelled != nullptr; }
    void cancel()
    {
        if (m_cancelled)
            *m_cancelled = true;
        m_cancelled.reset();
    }

    template <typename T>
    void start(std::function<Result<T>(const OperationContext&)> work, std::function<void(Result<T>)> done)
    {
        cancel();
        const auto flag = m_cancelled = std::make_shared<std::atomic<bool>>(false);
        auto guarded = [flag, work = std::move(work)]() -> Result<T> {
            if (*flag)
                return cancelledError();
            OperationContext context;
            context.cancelled = [flag] { return flag->load(); };
            try {
                return work(context);
            } catch (const std::bad_alloc&) {
                return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
            } catch (const std::exception& e) {
                return Error{ErrorCode::Internal, e.what()};
            }
        };
        QtConcurrent::run(&m_pool, std::move(guarded))
            .then(m_context, [this, flag, done = std::move(done)](QFuture<Result<T>> future) {
                if (flag != m_cancelled)
                    return;
                m_cancelled.reset();
                done(future.takeResult());
            });
    }

private:
    QObject* m_context;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_cancelled; ///< set while the newest calculation runs
};

} // namespace loom::ui
