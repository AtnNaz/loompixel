#include "macros/BatchRunner.h"

#include "fileio/ImageFile.h"
#include "fileio/ProjectFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMetaObject>

#include <algorithm>
#include <exception>
#include <new>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Batch)
};

QString engineText(const std::string& text)
{
    return text.empty() ? QString() : QCoreApplication::translate("Engine", text.c_str());
}

QString suffixOf(BatchFormat format)
{
    switch (format) {
    case BatchFormat::Png: return u"png"_s;
    case BatchFormat::Tiff: return u"tif"_s;
    case BatchFormat::Jpeg: return u"jpg"_s;
    case BatchFormat::Bmp: return u"bmp"_s;
    case BatchFormat::Project: break;
    }
    return u"loompixel"_s;
}

ImageFormat imageFormatOf(BatchFormat format)
{
    switch (format) {
    case BatchFormat::Tiff: return ImageFormat::Tiff;
    case BatchFormat::Jpeg: return ImageFormat::Jpeg;
    case BatchFormat::Bmp: return ImageFormat::Bmp;
    case BatchFormat::Png:
    case BatchFormat::Project: break;
    }
    return ImageFormat::Png;
}

/// The part of processBatchFile() that can fail. Fills in `result` on success.
Status process(const OperationRegistry& registry, const BatchSettings& settings, const BatchFile& file, int index,
               int count, OutputNames& names, const QDate& date, const OperationContext& context, BatchResult& result)
{
    const QString folder = settings.keepSubfolders && !file.subfolder.isEmpty()
        ? QDir(settings.outputFolder).filePath(file.subfolder)
        : settings.outputFolder;
    if (!QDir().mkpath(folder))
        return Error{ErrorCode::WriteFailed,
                     Text::tr("The folder “%1” cannot be created.").arg(QDir::toNativeSeparators(folder)).toStdString()};

    // Before the work, so that skipping costs no time.
    const QString suffix = suffixOf(settings.format);
    FileNameValues values;
    values.name = QFileInfo(file.path).completeBaseName();
    values.index = index + 1;
    values.count = count;
    values.macro = settings.macro ? settings.macro->name : QString();
    values.date = date;
    QString name = expandFileNamePattern(settings.fileName, values);
    if (name.endsWith(u'.' + suffix, Qt::CaseInsensitive) && name.size() > suffix.size() + 1)
        name.chop(suffix.size() + 1);
    const OutputNames::Target target = names.next(folder, name, suffix, file.path);
    if (target.exists) {
        result.status = BatchStatus::Skipped;
        result.message = Text::tr("“%1” already exists.").arg(QFileInfo(target.path).fileName());
        return okStatus();
    }

    QStringList remarks;
    if (target.numbered)
        remarks << Text::tr("The name was in use, so a number was added.");
    DocumentState state;
    if (isProjectPath(file.path)) {
        Result<project::Loaded> loaded = project::load(file.path);
        if (!loaded)
            return loaded.error();
        remarks << loaded.value().warnings;
        state = std::move(std::move(loaded).value().state);
    } else {
        Result<DocumentState> imported = importImage(file.path);
        if (!imported)
            return imported.error();
        state = std::move(imported).value();
    }
    context.report(0.1);

    if (settings.macro) {
        OperationContext steps;
        steps.cancelled = context.cancelled;
        steps.progress = [&context](double fraction) { context.report(0.1 + 0.8 * fraction); };
        Result<DocumentState> done = runMacro(registry, *settings.macro, std::move(state), steps);
        if (!done)
            return done.error();
        state = std::move(done).value();
    }
    if (context.isCancelled())
        return cancelledError();

    Status written = okStatus();
    if (settings.format == BatchFormat::Project) {
        written = project::save(state, target.path);
    } else {
        ExportOptions options;
        options.format = imageFormatOf(settings.format);
        options.jpegQuality = settings.jpegQuality;
        written = exportImage(state, target.path, options);
    }
    if (!written)
        return written;
    result.status = BatchStatus::Done;
    result.output = target.path;
    result.message = remarks.join(u' ');
    return okStatus();
}

QByteArray csvField(QString text)
{
    // Spreadsheet programs would run a file name such as "=..." as a formula.
    if (!text.isEmpty() && u"=+-@\t\r"_s.contains(text.front()))
        text.prepend(u'\'');
    text.replace(u'"', u"\"\""_s);
    return (u'"' + text + u'"').toUtf8();
}

} // namespace

std::optional<QString> batchProblem(const OperationRegistry& registry, const BatchSettings& settings)
{
    if (settings.inputs.isEmpty())
        return Text::tr("Add files or folders first.");
    if (settings.outputFolder.isEmpty())
        return Text::tr("Choose an output folder.");
    if (!QDir::isAbsolutePath(settings.outputFolder))
        return Text::tr("The output folder must be a full path.");
    if (const std::optional<QString> problem = fileNamePatternProblem(settings.fileName))
        return problem;
    if (settings.format == BatchFormat::Tiff && !isImageFormatAvailable(ImageFormat::Tiff))
        return Text::tr("This version cannot write TIFF files.");
    if (!settings.macro)
        return std::nullopt;
    if (!settings.macro->hasActiveSteps())
        return Text::tr("The macro has no active steps.");
    for (std::size_t i = 0; i < settings.macro->steps.size(); ++i) {
        const MacroStep& step = settings.macro->steps[i];
        if (!step.enabled)
            continue;
        if (const std::optional<QString> problem = stepProblem(registry, step))
            return Text::tr("Step %1 of the macro cannot run: %2").arg(QString::number(i + 1), *problem);
    }
    return std::nullopt;
}

BatchResult processBatchFile(const OperationRegistry& registry, const BatchSettings& settings, const BatchFile& file,
                             int index, int count, OutputNames& names, const QDate& date,
                             const OperationContext& context)
{
    QElapsedTimer timer;
    timer.start();
    BatchResult result;
    result.input = file.path;
    Status status = okStatus();
    try {
        status = process(registry, settings, file, index, count, names, date, context, result);
    } catch (const std::bad_alloc&) {
        status = Error{ErrorCode::OutOfMemory, "There is not enough memory for this operation."};
    } catch (const std::exception& e) {
        status = Error{ErrorCode::Internal, e.what()};
    }
    if (!status) {
        const bool cancelled = status.error().code == ErrorCode::Cancelled;
        result.status = cancelled ? BatchStatus::Cancelled : BatchStatus::Failed;
        result.message = cancelled ? QString() : engineText(status.error().message);
    }
    result.seconds = static_cast<double>(timer.elapsed()) / 1000.0;
    return result;
}

QString batchStatusName(BatchStatus status)
{
    switch (status) {
    case BatchStatus::Done: return Text::tr("Done");
    case BatchStatus::Skipped: return Text::tr("Skipped");
    case BatchStatus::Failed: return Text::tr("Failed");
    case BatchStatus::Cancelled: break;
    }
    return Text::tr("Cancelled");
}

QByteArray batchLog(const std::vector<BatchResult>& results)
{
    QByteArray csv = "\xEF\xBB\xBF";
    const auto addLine = [&csv](const QStringList& fields) {
        for (qsizetype i = 0; i < fields.size(); ++i)
            csv += (i > 0 ? "," : "") + csvField(fields[i]);
        csv += "\r\n";
    };
    addLine({Text::tr("File"), Text::tr("Result"), Text::tr("Written to"), Text::tr("Details"), Text::tr("Seconds")});
    for (const BatchResult& result : results) {
        addLine({QDir::toNativeSeparators(result.input), batchStatusName(result.status),
                 QDir::toNativeSeparators(result.output), result.message, QString::number(result.seconds, 'f', 2)});
    }
    return csv;
}

BatchRunner::BatchRunner(QObject* parent) : QObject(parent) {}

BatchRunner::~BatchRunner()
{
    cancel();
    m_idle.acquire();
}

void BatchRunner::cancel()
{
    if (m_cancel)
        *m_cancel = true;
}

void BatchRunner::start(FileTasks& tasks, const OperationRegistry& registry, BatchSettings settings)
{
    if (isRunning())
        return;
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_files.clear();
    m_results.clear();
    m_idle.acquire();
    // The destructor waits for the worker, so it may use `this` for messages.
    auto work = [this, cancel = m_cancel, registry, settings = std::move(settings)]() -> Status {
        const QSemaphoreReleaser idle(m_idle);
        const auto post = [this](auto call) { QMetaObject::invokeMethod(this, std::move(call), Qt::QueuedConnection); };
        OperationContext context;
        context.cancelled = [cancel] { return cancel->load(); };
        const std::vector<BatchFile> files
            = findBatchFiles(settings.inputs, settings.subfolders, settings.outputFolder, context.cancelled);
        post([this, files] {
            m_files = files;
            Q_EMIT filesFound();
        });
        const int count = static_cast<int>(files.size());
        const QDate date = QDate::currentDate();
        OutputNames names(settings.collisions, settings.mayReplaceInputs, files);
        for (int i = 0; i < count; ++i) {
            if (*cancel)
                break;
            post([this, i] { Q_EMIT fileStarted(i); });
            context.progress = [post, this, i, count, last = std::make_shared<std::atomic<int>>(-1)](double fraction) {
                // Operations report far more often than anybody can see.
                const int percent = static_cast<int>(std::clamp(fraction, 0.0, 1.0) * 100.0);
                if (last->exchange(percent) != percent)
                    post([this, i, count, percent] { Q_EMIT progressChanged((i + percent / 100.0) / count); });
            };
            BatchResult result = processBatchFile(registry, settings, files[static_cast<std::size_t>(i)], i, count,
                                                  names, date, context);
            post([this, i, count, result = std::move(result)] {
                m_results.push_back(result);
                Q_EMIT fileFinished(i);
                Q_EMIT progressChanged((i + 1.0) / count);
            });
        }
        return okStatus();
    };
    tasks.runTask(tr("Batch processing"), this, std::move(work), [this](const Status&) {
        m_cancel.reset();
        Q_EMIT finished();
    });
}

} // namespace loom
