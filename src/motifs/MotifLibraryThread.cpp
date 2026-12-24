#include "motifs/MotifLibraryThread.h"

#include "core/Logger.h"

#include <QMetaObject>

namespace loom {

MotifLibraryThread::MotifLibraryThread(QString directory, QObject* parent)
    : QObject(parent), m_thread([this, path = std::move(directory)] { work(path); })
{
}

MotifLibraryThread::~MotifLibraryThread()
{
    {
        const std::lock_guard lock(m_mutex);
        m_stopping = true;
    }
    m_wake.notify_one();
    m_thread.join();
}

/// The whole life of the library's thread. The database has to be opened, used
/// and closed on the same one.
void MotifLibraryThread::work(const QString& directory)
{
    try {
        Result<MotifLibrary> opened = MotifLibrary::open(directory);
        if (opened)
            m_library.emplace(std::move(opened).value());
        else
            m_error = opened.error();
    } catch (const std::exception& e) {
        m_error = {ErrorCode::Internal, e.what()};
    }
    if (!m_library)
        log::error("motifs", m_error.message);

    for (;;) {
        Job job;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stopping || !m_jobs.empty(); });
            if (m_jobs.empty())
                break; // stopping, and everything asked for is done
            job = std::move(m_jobs.front());
            m_jobs.pop_front();
        }
        job();
    }
    m_library.reset();
}

void MotifLibraryThread::post(Job job)
{
    {
        const std::lock_guard lock(m_mutex);
        m_jobs.push_back(std::move(job));
    }
    m_wake.notify_one();
}

void MotifLibraryThread::answer(Job result)
{
    {
        const std::lock_guard lock(m_mutex);
        m_answers.push_back(std::move(result));
    }
    // By name: a function pointer would be wrapped in an object that both threads
    // touch, which the thread sanitizer cannot follow through Qt's event queue.
    QMetaObject::invokeMethod(this, "deliver", Qt::QueuedConnection);
}

void MotifLibraryThread::deliver()
{
    Job result;
    {
        const std::lock_guard lock(m_mutex);
        result = std::move(m_answers.front());
        m_answers.pop_front();
    }
    result();
}

void MotifLibraryThread::started()
{
    if (m_running++ == 0)
        Q_EMIT busyChanged(true);
}

void MotifLibraryThread::finished()
{
    if (--m_running == 0)
        Q_EMIT busyChanged(false);
}

} // namespace loom
