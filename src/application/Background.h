#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <type_traits>
#include <utility>

namespace loom {

/// Runs `work` in `pool` and then calls `done` with its result on the thread of
/// `context`, which must be the calling one. Nothing is called when `context` is
/// gone by then, or when `work` threw an exception.
///
/// `done` never runs before control has returned to the event loop. That is the
/// difference to QFuture::then(), which calls it at once, in the middle of the
/// caller, if the work happens to be finished already.
template <typename Work, typename Done>
void runInBackground(QThreadPool* pool, QObject* context, Work work, Done done)
{
    using Value = std::invoke_result_t<Work&>;
    auto* watcher = new QFutureWatcher<Value>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, done = std::move(done)]() mutable {
        QFuture<Value> future = watcher->future();
        watcher->deleteLater();
        if constexpr (std::is_void_v<Value>)
            done();
        else if (future.resultCount() > 0)
            done(future.takeResult());
    });
    watcher->setFuture(QtConcurrent::run(pool, std::move(work)));
}

} // namespace loom
