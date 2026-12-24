#pragma once

#include "motifs/MotifLibrary.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <utility>

namespace loom {

/// Owns the motif library and the thread it lives on. Work runs there in the
/// order it was asked for. Destroying the object waits until all of it is done.
class MotifLibraryThread final : public QObject {
    Q_OBJECT

public:
    /// The library is opened at once, in the background. If that fails, every
    /// call reports the error.
    explicit MotifLibraryThread(QString directory, QObject* parent = nullptr);
    ~MotifLibraryThread() override;

    /// Calls `work` on the library's thread and then `done` on this one, unless
    /// `context` has been destroyed by then.
    template <typename T>
    void run(QObject* context, std::function<Result<T>(MotifLibrary&)> work, std::function<void(Result<T>)> done)
    {
        started();
        post([this, receiver = QPointer<QObject>(context), work = std::move(work), done = std::move(done)] {
            auto result = std::make_shared<Result<T>>(attempt<T>(work));
            answer([this, receiver, result, done] {
                finished();
                if (receiver && done)
                    done(std::move(*result));
            });
        });
    }

    [[nodiscard]] bool isBusy() const { return m_running > 0; }

Q_SIGNALS:
    void busyChanged(bool busy);

private:
    template <typename T>
    Result<T> attempt(const std::function<Result<T>(MotifLibrary&)>& work)
    {
        if (!m_library)
            return m_error;
        try {
            return work(*m_library);
        } catch (const std::bad_alloc&) {
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
        } catch (const std::exception& e) {
            return Error{ErrorCode::Internal, e.what()};
        }
    }
    using Job = std::function<void()>;
    void post(Job job);      ///< to the library's thread
    void answer(Job result); ///< back to this object's thread
    Q_INVOKABLE void deliver();
    void work(const QString& directory);
    void started();
    void finished();

    int m_running = 0;
    std::mutex m_mutex; ///< guards the three members below
    std::deque<Job> m_jobs;
    std::deque<Job> m_answers;
    bool m_stopping = false;
    std::condition_variable m_wake;
    // Used on the library's thread only.
    std::optional<MotifLibrary> m_library;
    Error m_error;
    std::thread m_thread; ///< last: it uses the others
};

} // namespace loom
