#include "files/SaveFile.h"

#include <gtest/gtest.h>

#include <QFile>
#include <QTemporaryDir>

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
