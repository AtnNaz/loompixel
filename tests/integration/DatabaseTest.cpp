#include "database/Database.h"
#include "database/TextFold.h"

#include <QSqlQuery>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

using namespace loom;
using namespace Qt::StringLiterals;

TEST(Database, MigratesStepByStepAndKeepsData)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"new folder/test.db"_s);
    const QString first = u"CREATE TABLE item (id INTEGER PRIMARY KEY, name TEXT NOT NULL)"_s;
    {
        auto database = Database::open(path, {first});
        ASSERT_TRUE(database.ok()) << database.error().message;
        QSqlQuery insert(database.value().connection());
        insert.prepare(u"INSERT INTO item (name) VALUES (?)"_s);
        insert.addBindValue(u"gül'; DROP TABLE item; --"_s);
        ASSERT_TRUE(insert.exec());
    }
    auto database = Database::open(path, {first, u"ALTER TABLE item ADD COLUMN tag TEXT\n--\nUPDATE item SET tag = 'x'"_s});
    ASSERT_TRUE(database.ok()) << database.error().message;
    QSqlQuery query(u"SELECT name, tag FROM item"_s, database.value().connection());
    ASSERT_TRUE(query.next());
    EXPECT_EQ(query.value(0).toString(), u"gül'; DROP TABLE item; --"_s);
    EXPECT_EQ(query.value(1).toString(), u"x"_s);
}

TEST(Database, FailedMigrationChangesNothingAndNewerFilesAreRefused)
{
    const QTemporaryDir directory;
    const QString path = directory.filePath(u"test.db"_s);
    const QString first = u"CREATE TABLE item (id INTEGER PRIMARY KEY)"_s;
    ASSERT_TRUE(Database::open(path, {first}).ok());
    EXPECT_FALSE(Database::open(path, {first, u"CREATE TABLE more (id INTEGER)\n--\nnonsense"_s}).ok());
    ASSERT_TRUE(Database::open(path, {first, u"CREATE TABLE more (id INTEGER)"_s}).ok());
    const auto older = Database::open(path, {first});
    ASSERT_FALSE(older.ok());
    EXPECT_EQ(older.error().code, ErrorCode::UnsupportedVersion);
}

TEST(Database, SeveralProgramsMayCreateItTogether)
{
    const QTemporaryDir directory;
    for (int round = 0; round < 10; ++round) {
        const QString path = directory.filePath(u"new%1.db"_s.arg(round));
        std::atomic<int> opened{0};
        std::vector<std::thread> starts;
        for (int i = 0; i < 4; ++i)
            starts.emplace_back([&] { opened += Database::open(path, {u"CREATE TABLE item (id INTEGER)"_s}).ok(); });
        for (std::thread& start : starts)
            start.join();
        EXPECT_EQ(opened, 4);
    }
}

TEST(TextFold, IgnoresCaseAndTurkishDots)
{
    EXPECT_EQ(foldText(u"İPEK"_s), foldText(u"ipek"_s));
    EXPECT_EQ(foldText(u"KIRMIZI"_s), foldText(u"kırmızı"_s));
    EXPECT_EQ(foldText(u"ÇİÇEK"_s), foldText(u"çiçek"_s));
    EXPECT_NE(foldText(u"mavi"_s), foldText(u"sarı"_s));
}
