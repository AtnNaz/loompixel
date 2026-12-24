#include "core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace loom {
namespace {

thread_local bool t_insideParallelRegion = false;

struct Job {
    const std::function<void(std::size_t)>* body = nullptr;
    std::size_t count = 0;
    std::atomic<std::size_t> next{0};
    std::atomic<bool> failed{false};
    std::mutex mutex;
    std::condition_variable finished;
    std::size_t completed = 0; // guarded by mutex
    std::exception_ptr exception; // guarded by mutex

    [[nodiscard]] bool exhausted() const { return next.load(std::memory_order_relaxed) >= count; }

    /// body stays valid for as long as an index is outstanding: the caller of
    /// parallelFor cannot return before completed == count.
    void work()
    {
        std::size_t done = 0;
        for (;;) {
            const std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= count)
                break;
            if (!failed.load(std::memory_order_relaxed)) {
                try {
                    (*body)(index);
                } catch (...) {
                    const std::lock_guard lock(mutex);
                    if (!exception)
                        exception = std::current_exception();
                    failed = true;
                }
            }
            ++done;
        }
        if (done == 0)
            return;
        const std::lock_guard lock(mutex);
        completed += done;
        if (completed == count)
            finished.notify_all();
    }
};

class Pool {
public:
    Pool()
    {
        const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
        for (unsigned i = 1; i < hardware; ++i)
            m_threads.emplace_back([this] { run(); });
    }
    ~Pool()
    {
        {
            const std::lock_guard lock(m_mutex);
            m_stopping = true;
        }
        m_wake.notify_all();
        for (std::thread& thread : m_threads)
            thread.join();
    }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

    [[nodiscard]] unsigned threadCount() const { return static_cast<unsigned>(m_threads.size()) + 1; }

    void submit(const std::shared_ptr<Job>& job)
    {
        {
            const std::lock_guard lock(m_mutex);
            m_jobs.push_back(job);
        }
        m_wake.notify_all();
    }

private:
    void run()
    {
        t_insideParallelRegion = true;
        std::unique_lock lock(m_mutex);
        for (;;) {
            while (!m_jobs.empty() && m_jobs.front()->exhausted())
                m_jobs.pop_front();
            if (m_stopping)
                return;
            if (m_jobs.empty()) {
                m_wake.wait(lock);
                continue;
            }
            const std::shared_ptr<Job> job = m_jobs.front();
            lock.unlock();
            job->work();
            lock.lock();
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::shared_ptr<Job>> m_jobs;
    std::vector<std::thread> m_threads;
    bool m_stopping = false;
};

Pool& pool()
{
    static Pool instance;
    return instance;
}

} // namespace

void parallelFor(std::size_t count, const std::function<void(std::size_t)>& body)
{
    if (count == 0)
        return;
    if (count == 1 || t_insideParallelRegion || pool().threadCount() == 1) {
        for (std::size_t i = 0; i < count; ++i)
            body(i);
        return;
    }

    const auto job = std::make_shared<Job>();
    job->body = &body;
    job->count = count;
    pool().submit(job);

    t_insideParallelRegion = true;
    job->work(); // never throws: work() captures exceptions
    t_insideParallelRegion = false;

    std::unique_lock lock(job->mutex);
    job->finished.wait(lock, [&] { return job->completed == job->count; });
    if (job->exception)
        std::rethrow_exception(job->exception);
}

unsigned parallelThreadCount() { return pool().threadCount(); }

} // namespace loom
