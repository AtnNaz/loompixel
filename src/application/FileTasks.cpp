#include "application/FileTasks.h"

#include "core/Logger.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QtConcurrentRun>

#include <new>

namespace loom {

FileTasks::FileTasks(QObject* parent) : QObject(parent) {}

FileTasks::~FileTasks() { m_pool.waitForDone(); }

template <typename T>
void FileTasks::run(const QString& description, QObject* context, std::function<Result<T>()> work,
                    std::function<void(Result<T>)> done)
{
    m_active.append(description);
    Q_EMIT activityChanged();

    const auto guarded = [work = std::move(work)]() -> Result<T> {
        try {
            return work();
        } catch (const std::bad_alloc&) {
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
        } catch (const std::exception& e) {
            return Error{ErrorCode::Internal, e.what()};
        }
    };
    // Logged on the worker: the continuation below does not run if the program
    // ends first.
    auto logged = [guarded, name = description.toStdString()]() -> Result<T> {
        Result<T> result = guarded();
        if (!result)
            log::error("file", name + ": " + result.error().message);
        return result;
    };
    QtConcurrent::run(&m_pool, std::move(logged))
        .then(this, [this, description, receiver = QPointer<QObject>(context),
                     done = std::move(done)](QFuture<Result<T>> future) {
            m_active.removeOne(description);
            Q_EMIT activityChanged();
            Result<T> result = future.takeResult();
            if (receiver)
                done(std::move(result));
        });
}

void FileTasks::open(const QString& path, QObject* context, std::function<void(Result<project::Loaded>)> done)
{
    run<project::Loaded>(
        tr("Opening %1").arg(QFileInfo(path).fileName()), context,
        [path]() -> Result<project::Loaded> {
            if (isProjectPath(path))
                return project::load(path);
            Result<DocumentState> imported = importImage(path);
            if (!imported)
                return imported.error();
            return project::Loaded{std::move(imported).value(), {}};
        },
        std::move(done));
}

void FileTasks::save(DocumentState snapshot, const QString& path, QObject* context, std::function<void(Status)> done)
{
    run<std::monostate>(
        tr("Saving %1").arg(QFileInfo(path).fileName()), context,
        [snapshot = std::move(snapshot), path, backup = m_keepBackup] { return project::save(snapshot, path, backup); }, std::move(done));
}

void FileTasks::exportImage(DocumentState snapshot, const QString& path, const ExportOptions& options,
                            QObject* context, std::function<void(Status)> done)
{
    run<std::monostate>(
        tr("Exporting %1").arg(QFileInfo(path).fileName()), context,
        [snapshot = std::move(snapshot), path, options] { return loom::exportImage(snapshot, path, options); },
        std::move(done));
}

void FileTasks::runTask(const QString& description, QObject* context, std::function<Status()> work,
                        std::function<void(Status)> done)
{
    run<std::monostate>(description, context, std::move(work), std::move(done));
}

bool isSameFile(const QString& first, const QString& second)
{
    if (first.isEmpty() || second.isEmpty())
        return false;
    const QFileInfo a(first);
    const QFileInfo b(second);
    if (a.exists() && b.exists())
        return a == b;
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    constexpr Qt::CaseSensitivity kCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity kCase = Qt::CaseSensitive;
#endif
    return QDir::cleanPath(a.absoluteFilePath()).compare(QDir::cleanPath(b.absoluteFilePath()), kCase) == 0;
}

bool isProjectPath(const QString& path)
{
    return QFileInfo(path).suffix().compare(QStringLiteral("loompixel"), Qt::CaseInsensitive) == 0;
}

} // namespace loom
