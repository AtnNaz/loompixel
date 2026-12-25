#include "application/Recovery.h"
#include "application/SingleInstance.h"
#include "fileio/ProjectFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

void draw(DocumentSession& session, int x)
{
    const auto edit = session.document().beginPixelEdit(1, "Dot");
    edit->fillSpan(3, x, x + 1, kBlack);
    ASSERT_TRUE(edit->commit());
}

/// What a crash leaves: the folder and its files, with a lock whose owner is gone.
void simulateCrash(const QString& from, const QString& to)
{
    QDir().mkpath(to);
    for (const QFileInfo& directory : QDir(from).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString target = QDir(to).filePath(directory.fileName());
        QDir().mkpath(target);
        for (const QFileInfo& file : QDir(directory.filePath()).entryInfoList(QDir::Files)) {
            if (!file.fileName().endsWith(u".lock"_s))
                ASSERT_TRUE(QFile::copy(file.filePath(), QDir(target).filePath(file.fileName())));
        }
    }
}

} // namespace

TEST(Recovery, RestoresUnsavedWorkAfterACrash)
{
    const QTemporaryDir directory;
    const QString running = directory.filePath(u"running"_s);
    const QString crashed = directory.filePath(u"crashed"_s);
    {
        Recovery recovery(running);
        ASSERT_TRUE(recovery.isActive());
        DocumentSession untouched(DocumentState::create({20, 20}, kWhite), u"Clean"_s);
        DocumentSession modified(DocumentState::create({20, 20}, kWhite), u"Halı 1"_s);
        modified.setFilePath(u"/somewhere/halı.loompixel"_s);
        recovery.watch(&untouched);
        recovery.watch(&modified);
        draw(modified, 7);
        recovery.saveCopies();
        recovery.waitForWrites();
        simulateCrash(running, crashed);

        Recovery second(running);
        EXPECT_TRUE(second.findRecoverable().isEmpty()) << "a living instance is not a crash";
    }
    EXPECT_TRUE(QDir(running).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty()) << "a normal end cleans up";

    Recovery recovery(crashed);
    const QList<RecoverableDocument> found = recovery.findRecoverable();
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found[0].originalPath, u"/somewhere/halı.loompixel"_s);
    EXPECT_TRUE(found[0].savedAt.isValid());
    const auto loaded = project::load(found[0].copyPath);
    ASSERT_TRUE(loaded.ok());
    EXPECT_EQ(loaded.value().state.layers[0].pixels.pixel(7, 3), kBlack);
    {
        Recovery other(crashed);
        EXPECT_TRUE(other.findRecoverable().isEmpty()) << "already offered by the first instance";
    }
    recovery.discardRecoverable();
    EXPECT_FALSE(QFile::exists(found[0].copyPath));
}

TEST(Recovery, AFailedCopyIsTriedAgainAndNotCountedAsWritten)
{
    const QTemporaryDir directory;
    Recovery recovery(directory.path());
    DocumentSession session(DocumentState::create({20, 20}, kWhite), u"A"_s);
    recovery.watch(&session);
    EXPECT_TRUE(recovery.allCopiesWritten()) << "nothing to copy";
    draw(session, 1);
    EXPECT_FALSE(recovery.allCopiesWritten());
    recovery.saveCopies();
    recovery.waitForWrites();
    EXPECT_TRUE(recovery.allCopiesWritten());
    // A folder in place of the copy makes the next one fail, as a full drive would.
    const QDir folder(QDir(directory.path()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot).constFirst().filePath());
    const QString copy = folder.filePath(folder.entryList({u"*.loompixel"_s}, QDir::Files).constFirst());
    ASSERT_TRUE(QFile::remove(copy) && QDir().mkpath(copy));
    draw(session, 2);
    recovery.saveCopies();
    recovery.waitForWrites();
    EXPECT_FALSE(recovery.allCopiesWritten());
    ASSERT_TRUE(QDir().rmdir(copy));
    recovery.saveCopies();
    recovery.waitForWrites();
    EXPECT_TRUE(recovery.allCopiesWritten()) << "tried again although the design did not change";
}

TEST(Recovery, SavingOrClosingRemovesTheCopy)
{
    const QTemporaryDir directory;
    Recovery recovery(directory.path());
    const auto copies = [&] {
        recovery.waitForWrites();
        int count = 0;
        for (const QFileInfo& d : QDir(directory.path()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            count += static_cast<int>(QDir(d.filePath()).entryList({u"*.loompixel"_s}).size());
        return count;
    };
    auto session = std::make_unique<DocumentSession>(DocumentState::create({20, 20}, kWhite), u"A"_s);
    recovery.watch(session.get());
    draw(*session, 1);
    recovery.saveCopies();
    EXPECT_EQ(copies(), 1);
    session->document().markSaved(session->document().stateId());
    EXPECT_EQ(copies(), 0);
    draw(*session, 2);
    recovery.saveCopies();
    EXPECT_EQ(copies(), 1);
    session.reset();
    EXPECT_EQ(copies(), 0);
}

TEST(ProjectFile, KeepsThePreviousVersionAsBackup)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"a.loompixel"_s);
    ASSERT_TRUE(project::save(DocumentState::create({10, 10}, kWhite), path, true));
    EXPECT_FALSE(QFile::exists(path + u".bak"_s));
    ASSERT_TRUE(project::save(DocumentState::create({20, 20}, kWhite), path, true));
    ASSERT_TRUE(project::save(DocumentState::create({30, 30}, kWhite), path, true));
    EXPECT_EQ(project::load(path).value().state.size, (Size{30, 30}));
    QFile backup(path + u".bak"_s);
    ASSERT_TRUE(backup.open(QIODevice::ReadOnly));
    EXPECT_EQ(project::read(backup).value().state.size, (Size{20, 20}));
}

TEST(SingleInstance, OnlyOneOfTwoSimultaneousStartsWins)
{
    const QString name = u"loompixel-race-%1"_s.arg(QCoreApplication::applicationPid());
    SingleInstance first(name);
    ASSERT_TRUE(first.claim({u"/a"_s}));
    QStringList received;
    QObject::connect(&first, &SingleInstance::received, [&](const QStringList& paths) { received = paths; });
    std::atomic<int> claimed{-1};
    const std::unique_ptr<QThread> thread(QThread::create([&] { claimed = SingleInstance(name).claim({u"/b"_s}) ? 1 : 0; }));
    thread->start();
    QElapsedTimer timer;
    timer.start();
    while (claimed < 0 && timer.elapsed() < 20000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    thread->wait();
    EXPECT_EQ(claimed, 0);
    EXPECT_EQ(received, QStringList{u"/b"_s});
}

TEST(SingleInstance, HandsFilesToTheRunningOne)
{
    const QString name = u"loompixel-test-%1"_s.arg(QCoreApplication::applicationPid());
    EXPECT_FALSE(SingleInstance(name).sendToRunning({}));
    SingleInstance first(name);
    ASSERT_TRUE(first.listen());
    QStringList received;
    QObject::connect(&first, &SingleInstance::received, [&](const QStringList& paths) { received = paths; });

    // Many times, as the answer may come at any moment.
    constexpr int kTimes = 40;
    int count = 0;
    QObject::connect(&first, &SingleInstance::received, [&](const QStringList&) { ++count; });
    std::atomic<int> sent{-1};
    const std::unique_ptr<QThread> thread(QThread::create([&] {
        int succeeded = 0;
        for (int i = 0; i < kTimes; ++i)
            succeeded += SingleInstance(name).sendToRunning({u"/a/çiçek.loompixel"_s, u"/b.png"_s}) ? 1 : 0;
        sent = succeeded;
    }));
    thread->start();
    QElapsedTimer timer;
    timer.start();
    while (sent < 0 && timer.elapsed() < 20000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    thread->wait();
    EXPECT_EQ(sent, kTimes);
    EXPECT_EQ(count, kTimes);
    EXPECT_EQ(received, (QStringList{u"/a/çiçek.loompixel"_s, u"/b.png"_s}));
}
