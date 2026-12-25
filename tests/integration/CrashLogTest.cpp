#include "application/CrashLog.h"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <string>

using namespace loom;

namespace {

/// What is in the log after the helper has crashed in this way.
QByteArray logAfter(const char* way)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("günlük.log")); // users have such names
    {
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write("before\n");
    }
    QProcess process;
    process.start(QStringLiteral(LOOM_CRASH_HELPER), {path, QString::fromLatin1(way)});
    EXPECT_TRUE(process.waitForFinished(30000)) << way;
    EXPECT_FALSE(process.readAllStandardOutput().contains("still here")) << way;
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

} // namespace

TEST(CrashLog, SaysWhatHappenedAndWhere)
{
    for (const char* way : {"access", "thread", "stack", "exception", "uncaught", "inThread", "nothing", "abort"}) {
        const QByteArray log = logAfter(way);
        EXPECT_TRUE(log.startsWith("before\n")) << way;
        EXPECT_EQ(log.count(kCrashMark), 1) << way << ": " << log.constData();
        // The chain of calls leads through the program.
        EXPECT_GE(log.count("loom_crash_helper"), 1) << way << ": " << log.constData();
    }
    EXPECT_TRUE(logAfter("exception").contains("the reason"));
#ifdef Q_OS_WIN
    const QByteArray access = logAfter("access");
    EXPECT_TRUE(access.contains("exception 0xc0000005")) << access.constData();
    EXPECT_TRUE(access.contains("writing address 0x0")) << access.constData();
#endif
}

TEST(CrashLog, NothingIsWrittenWithoutACrash)
{
    EXPECT_EQ(kCrashMark, std::string("CRASH: "));
    const QTemporaryDir directory;
    const QString path = directory.filePath(QStringLiteral("a.log"));
    QProcess process;
    process.start(QStringLiteral(LOOM_CRASH_HELPER), {path, QStringLiteral("none")});
    ASSERT_TRUE(process.waitForFinished(30000));
    EXPECT_EQ(process.exitCode(), 0);
    EXPECT_FALSE(QFile::exists(path));
}
