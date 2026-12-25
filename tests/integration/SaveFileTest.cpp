#include "files/SaveFile.h"

#include <gtest/gtest.h>

#include <QFile>
#include <QTemporaryDir>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

bool saveText(const QString& path, const QByteArray& text)
{
    SaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit();
}

QByteArray textIn(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

TEST(SaveFile, WaitsForAProgramThatReadsTheOldFile)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"desen ş.txt"_s);
    ASSERT_TRUE(saveText(path, "old"));
    // Windows refuses to replace the file while it is open here.
    auto reader = std::make_unique<QFile>(path);
    ASSERT_TRUE(reader->open(QIODevice::ReadOnly));
    std::thread closing([&reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        reader.reset();
    });
    EXPECT_TRUE(saveText(path, "new"));
    closing.join();
    EXPECT_EQ(textIn(path), "new");
}

TEST(SaveFile, ReplacesAFileThatIsReadAgainAndAgain)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"şablon.json"_s);
    ASSERT_TRUE(saveWholeFile(path, "0").isNull());
    // As a virus scanner that looks at every change.
    std::atomic<bool> isDone{false};
    std::thread scanner([&] {
        while (!isDone) {
            if (QFile file(path); file.open(QIODevice::ReadOnly))
                EXPECT_FALSE(file.readAll().isEmpty()); // never half written
            std::this_thread::sleep_for(std::chrono::microseconds(500));
        }
    });
    int failed = 0;
    for (int i = 1; i <= 150; ++i)
        failed += saveWholeFile(path, QByteArray::number(i)).isNull() ? 0 : 1;
    isDone = true;
    scanner.join();
    EXPECT_EQ(failed, 0);
    EXPECT_EQ(textIn(path), "150");
    EXPECT_FALSE(saveWholeFile(directory.filePath(u"no/such/folder"_s), "x").isNull());
}
