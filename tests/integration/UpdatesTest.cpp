#include "HttpServer.h"

#include "application/Updates.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QCoreApplication>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <optional>

using namespace loom;
using namespace loom::test;
using namespace Qt::StringLiterals;

namespace {

const QString kPackage = u"-windows-x64.msi"_s;

QByteArray digest(const QByteArray& data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex(); }

QByteArray description(const QString& host, const QByteArray& package, const QByteArray& tag = "v1.2.3")
{
    const QByteArray name = "LoomPixel-" + tag.mid(1) + "-windows-x64.msi";
    return R"({"tag_name":")" + tag + R"(","html_url":")" + host.toLatin1() + "/releases/tag/" + tag + R"(","body":"News","assets":[)"
        + R"({"name":"other.zip","size":1,"digest":"sha256:00","browser_download_url":"x"},{"name":")" + name + R"(","size":)"
        + QByteArray::number(package.size()) + R"(,"digest":"sha256:)" + digest(package) + R"(","browser_download_url":")" + host.toLatin1()
        + "/releases/download/" + tag + "/" + name + R"("}]})";
}

UpdateSource sourceAt(const QString& host) { return {QUrl(host + u"/latest"_s), host + u"/releases/"_s, host + u"/releases/download/"_s}; }

struct UpdatesTest : testing::Test {
    HttpServer server;
    QTemporaryDir folder;
    const QByteArray package = QByteArray(300'000, 'a') + "end";
    UpdateSource source = sourceAt(server.address());
    Updater updater{source, kPackage, folder.filePath(u"updates"_s)};

    void publish() { server.answers["/latest"] = {description(server.address(), package)}; }
    static QByteArray packagePath() { return "/releases/download/v1.2.3/LoomPixel-1.2.3-windows-x64.msi"; }

    template <typename T>
    static T wait(std::optional<T>& result)
    {
        QElapsedTimer timer;
        timer.start();
        while (!result && timer.elapsed() < 10'000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        return result.value_or(Error{ErrorCode::Internal, "no answer"});
    }
    Result<Release> check()
    {
        std::optional<Result<Release>> result;
        updater.check([&](const Result<Release>& r) { result = r; });
        return wait(result);
    }
    Result<QString> download(const Release& release)
    {
        std::optional<Result<QString>> result;
        updater.download(release, [&](const Result<QString>& r) { result = r; });
        return wait(result);
    }
    QStringList files() const { return QDir(folder.filePath(u"updates"_s)).entryList(QDir::Files); }
};

TEST_F(UpdatesTest, FindsAndDownloadsAPackage)
{
    publish();
    server.answers[packagePath()] = {package};
    const Result<Release> release = check();
    ASSERT_TRUE(release.ok()) << release.error().message;
    EXPECT_EQ(release.value().version, QVersionNumber(1, 2, 3));
    EXPECT_EQ(release.value().notes, u"News"_s);
    ASSERT_TRUE(release.value().hasPackage());
    // Nothing about the user or the computer.
    EXPECT_TRUE(server.requests.front().toLower().contains("user-agent: loompixel\r\n"));

    qint64 last = 0;
    QObject::connect(&updater, &Updater::progress, &updater, [&](qint64 received, qint64) { last = received; });
    const Result<QString> path = download(release.value());
    ASSERT_TRUE(path.ok()) << path.error().message;
    EXPECT_EQ(last, package.size());
    EXPECT_TRUE(hasChecksum(path.value(), release.value().sha256));
    QFile file(path.value());
    ASSERT_TRUE(file.open(QIODevice::ReadWrite));
    EXPECT_EQ(file.readAll(), package);
    file.write("x");
    file.close();
    EXPECT_FALSE(hasChecksum(path.value(), release.value().sha256));
    EXPECT_EQ(files(), QStringList{u"LoomPixel-1.2.3-windows-x64.msi"_s});
}

TEST_F(UpdatesTest, FollowsTheRedirectOfADownload)
{
    publish();
    server.answers[packagePath()] = {"", "302 Found", "Location: " + server.address().toLatin1() + "/storage\r\n"};
    server.answers["/storage"] = {package};
    const Result<Release> release = check();
    ASSERT_TRUE(release.ok());
    EXPECT_TRUE(download(release.value()).ok());
}

TEST_F(UpdatesTest, RefusesOtherContentAndKeepsNothing)
{
    publish();
    const Result<Release> release = check();
    ASSERT_TRUE(release.ok());
    QByteArray changed = package;
    changed[5] = 'b';
    for (const HttpServer::Answer& answer : {HttpServer::Answer{changed}, HttpServer::Answer{package + "more"}, HttpServer::Answer{package.first(100)},
                                             HttpServer::Answer{package, "500 Error"}, HttpServer::Answer{}}) {
        server.answers[packagePath()] = answer;
        EXPECT_FALSE(download(release.value()).ok());
        EXPECT_TRUE(files().isEmpty());
    }
}

TEST_F(UpdatesTest, ADownloadCanBeCancelled)
{
    publish();
    server.answers[packagePath()] = {.body = package.first(1000), .missing = package.size() - 1000};
    const Result<Release> release = check();
    ASSERT_TRUE(release.ok());
    bool called = false;
    bool begun = false;
    QObject::connect(&updater, &Updater::progress, &updater, [&] { begun = true; });
    updater.download(release.value(), [&](const Result<QString>&) { called = true; });
    QElapsedTimer timer;
    timer.start();
    while (!begun && timer.elapsed() < 10'000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    ASSERT_TRUE(begun);
    updater.cancel();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    EXPECT_FALSE(called);
    EXPECT_TRUE(files().isEmpty());
}

TEST_F(UpdatesTest, SaysWhenNothingIsPublishedOrReachable)
{
    const Result<Release> nothing = check();
    ASSERT_FALSE(nothing.ok());
    EXPECT_EQ(nothing.error().code, ErrorCode::FileNotFound);
    server.answers["/latest"] = {"", "403 rate limit"};
    const Result<Release> refused = check();
    ASSERT_FALSE(refused.ok());
    EXPECT_EQ(refused.error().code, ErrorCode::ReadFailed);
}

TEST_F(UpdatesTest, DescriptionsAreNotTrusted)
{
    const QString host = u"https://example.com"_s;
    const UpdateSource from = sourceAt(host);
    const QByteArray good = description(host, package);
    const auto parsed = [&](const QByteArray& before, const QByteArray& after) {
        QByteArray json = good;
        EXPECT_TRUE(json.contains(before)) << before.toStdString();
        return parseRelease(json.replace(before, after), from, kPackage);
    };
    ASSERT_TRUE(parseRelease(good, from, kPackage).ok());
    EXPECT_TRUE(parseRelease(good, from, kPackage).value().hasPackage());
    EXPECT_FALSE(parseRelease(good, from, u"-macos-arm64.dmg"_s).value().hasPackage());
    EXPECT_FALSE(parseRelease(good, from, {}).value().hasPackage());

    for (const QByteArray& json : {QByteArray(), QByteArray("[]"), QByteArray("{}"), good.first(good.size() / 2)})
        EXPECT_FALSE(parseRelease(json, from, kPackage).ok());
    for (const char* tag : {"\"v1.2\"", "\"v1.2.3.4\"", "\"v1.2.3-beta\"", "\"../1.2.3\"", "17"})
        EXPECT_FALSE(parsed("\"tag_name\":\"v1.2.3\"", QByteArray("\"tag_name\":") + tag).ok()) << tag;
    EXPECT_FALSE(parsed("https://example.com/releases/tag", "file:///releases/tag").ok());

    // Without a safe package the page is offered.
    const std::pair<QByteArray, QByteArray> changes[] = {
        {"https://example.com/releases/download/", "https://example.org/releases/download/"},
        {"https://example.com/releases/download/", "http://example.com/releases/download/"},
        {"/releases/download/v1.2.3/", "/releases/download/../../else/"},
        {"\"digest\":\"sha256:" + digest(package), "\"digest\":\"sha256:1234"},
        {"\"digest\":\"sha256:" + digest(package), "\"digest\":\""},
        {"\"digest\":\"sha256:" + digest(package) + "\"", "\"digest\":null"},
        {"\"size\":300003", "\"size\":0"},
        {"\"size\":300003", "\"size\":9999999999999"},
    };
    for (const auto& [before, after] : changes) {
        const Result<Release> release = parsed(before, after);
        ASSERT_TRUE(release.ok()) << after.toStdString();
        EXPECT_FALSE(release.value().hasPackage()) << after.toStdString();
    }
}

TEST(UpdateSourceTest, UsesSafeAddresses)
{
    const UpdateSource source = UpdateSource::gitHub();
    EXPECT_EQ(source.latest.scheme(), u"https"_s);
    EXPECT_TRUE(source.downloads.startsWith(u"https://github.com/"_s));
    EXPECT_TRUE(source.downloads.endsWith(u'/'));
    EXPECT_TRUE(source.pages.endsWith(u'/'));
}

} // namespace
