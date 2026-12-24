#include "application/ApplicationLog.h"

#include "core/Logger.h"

#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include <cstdio>
#include <memory>

namespace loom {
namespace {

QString g_path;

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
    log::write(level, context.category ? context.category : "qt", message.toStdString());
}

} // namespace

void installApplicationLog()
{
    const QDir directory(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + u"/logs");
    std::shared_ptr<QFile> file;
    if (directory.mkpath(QStringLiteral("."))) {
        const QString current = directory.filePath(QStringLiteral("loompixel.log"));
        const QString previous = directory.filePath(QStringLiteral("loompixel.previous.log"));
        QFile::remove(previous);
        QFile::rename(current, previous);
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
}

QString applicationLogPath() { return g_path; }

} // namespace loom
