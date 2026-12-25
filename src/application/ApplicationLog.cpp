#include "application/ApplicationLog.h"

#include "application/CrashLog.h"
#include "core/Logger.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QStandardPaths>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

namespace loom {
namespace {

QString g_path;
const QString kReportSuffix = QStringLiteral(".crash");

/// Held until the process ends. Only its owner may rotate and write the main
/// log; a second running instance gets a file of its own.
std::unique_ptr<QLockFile> g_lock;

void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    log::Level level = log::Level::Info;
    switch (type) {
    case QtDebugMsg: level = log::Level::Debug; break;
    case QtInfoMsg: level = log::Level::Info; break;
    case QtWarningMsg: level = log::Level::Warning; break;
    case QtCriticalMsg:
    case QtFatalMsg: level = log::Level::Error; break;
    }
    const std::string text = message.toStdString();
    log::write(level, context.category ? context.category : "qt", text);
    if (type == QtFatalMsg)
        reportCrash(text.c_str()); // Qt ends the program in a way that nothing notices
}

} // namespace

void installApplicationLog()
{
    const QDir directory(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/logs"));
    std::shared_ptr<QFile> file;
    if (directory.mkpath(QStringLiteral("."))) {
        QString current = directory.filePath(QStringLiteral("loompixel.log"));
        g_lock = std::make_unique<QLockFile>(directory.filePath(QStringLiteral("loompixel.lock")));
        g_lock->setStaleLockTime(0); // only a dead owner makes the lock stale
        if (g_lock->tryLock(0)) {
            const QString previous = directory.filePath(QStringLiteral("loompixel.previous.log"));
            // The log of a crash would be gone after two more starts.
            const QString crash = directory.filePath(QStringLiteral("loompixel.crash.log"));
            const QString reported = current + kReportSuffix;
            if (QFile report(reported); report.open(QIODevice::ReadOnly)) {
                QFile::remove(crash);
                QFile::copy(current, crash);
                if (QFile both(crash); both.open(QIODevice::WriteOnly | QIODevice::Append))
                    both.write(report.readAll());
                report.close();
                QFile::remove(reported);
            }
            QFile::remove(previous);
            QFile::rename(current, previous);
            // Left behind by instances that ran next to an earlier owner.
            const QDateTime limit = QDateTime::currentDateTimeUtc().addDays(-7);
            for (const QFileInfo& old : directory.entryInfoList({QStringLiteral("loompixel.*.log"), QStringLiteral("loompixel.*.crash")}, QDir::Files)) {
                if (old.lastModified() < limit && old.filePath() != previous && old.filePath() != crash)
                    QFile::remove(old.filePath());
            }
        } else {
            current = directory.filePath(QStringLiteral("loompixel.%1.log").arg(QCoreApplication::applicationPid()));
        }
        file = std::make_shared<QFile>(current);
        if (file->open(QIODevice::WriteOnly | QIODevice::Truncate))
            g_path = current;
        else
            file.reset();
    }
    log::setSink([file](log::Level, std::string_view line) {
        std::fprintf(stderr, "%.*s\n", static_cast<int>(line.size()), line.data());
        if (file) {
            file->write(line.data(), static_cast<qint64>(line.size()));
            file->write("\n", 1);
            file->flush();
        }
    });
    qInstallMessageHandler(qtMessageHandler);
    // A file of its own: messages of other threads would write over it in the log.
    if (!g_path.isEmpty())
        installCrashLog(g_path + kReportSuffix);
}

QString applicationLogPath() { return g_path; }

QByteArray collectedLogs(const QString& about)
{
    constexpr qint64 kMost = 4 * 1024 * 1024; // of each, from its end
    QByteArray text = about.toUtf8();
    const QDir directory = QFileInfo(g_path).dir();
    const QStringList paths = g_path.isEmpty() ? QStringList()
                                               : QStringList{directory.filePath(QStringLiteral("loompixel.crash.log")), g_path,
                                                             directory.filePath(QStringLiteral("loompixel.previous.log"))};
    for (const QString& path : paths) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        text += "\n===== " + QFileInfo(path).fileName().toUtf8() + ", " + QFileInfo(path).lastModified().toString(Qt::ISODate).toUtf8() + " =====\n";
        file.seek(std::max<qint64>(0, file.size() - kMost));
        text += file.readAll();
    }
    return text;
}

} // namespace loom
