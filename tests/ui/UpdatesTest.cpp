#include "HttpServer.h"
#include "ui/UiTest.h"

#include "ui/PreferencesDialog.h"
#include "ui/features/Updates.h"

#include <QCheckBox>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPlainTextEdit>

using namespace loom;
using namespace loom::ui;
using namespace loom::test;
using namespace Qt::StringLiterals;

class UpdatesTest final : public UiTest {
    Q_OBJECT

    std::unique_ptr<HttpServer> m_server;
    QStringList m_installed;
    const QByteArray m_package = QByteArray(50'000, 'p');

    Updates& updates() { return *m_window->findChild<Updates*>(); }
    QDialog* dialog() { return m_window->findChild<QDialog*>(u"updates"_s); }
    QPushButton* button(const char* name) { return dialog()->findChild<QPushButton*>(QLatin1StringView(name)); }
    QMessageBox* message() { return m_window->findChild<QMessageBox*>(); }

    void publish(const QByteArray& version, bool withPackage = true)
    {
        const QString host = m_server->address();
        const QByteArray name = "LoomPixel-" + version + "-test.pkg";
        const QByteArray path = "/releases/download/v" + version + '/' + name;
        const QByteArray digest = "sha256:" + QCryptographicHash::hash(m_package, QCryptographicHash::Sha256).toHex();
        const QJsonObject package{{u"name"_s, QString::fromLatin1(name)},
                                  {u"size"_s, m_package.size()},
                                  {u"digest"_s, QString::fromLatin1(digest)},
                                  {u"browser_download_url"_s, host + QString::fromLatin1(path)}};
        const QJsonObject release{{u"tag_name"_s, QString::fromLatin1("v" + version)},
                                  {u"html_url"_s, host + u"/releases/tag/x"_s},
                                  {u"body"_s, u"<b>News</b>"_s},
                                  {u"assets"_s, withPackage ? QJsonArray{package} : QJsonArray()}};
        m_server->answers["/latest"] = {QJsonDocument(release).toJson()};
        m_server->answers[path] = {m_package};
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        openWindow();
        m_server = std::make_unique<HttpServer>();
        m_installed.clear();
        const QString host = m_server->address();
        updates().setSource({QUrl(host + u"/latest"_s), host + u"/releases/"_s, host + u"/releases/download/"_s}, u"-test.pkg"_s);
        updates().setInstaller([this](const QString& package) {
            m_installed << package;
            return true;
        });
    }
    void cleanup() { closeWindow(); }

    void aNewVersionIsInstalledWhenTheProgramEnds()
    {
        publish("99.0.0");
        action("help.updates")->trigger();
        QTRY_VERIFY(dialog());
        QCOMPARE(dialog()->findChild<QPlainTextEdit*>()->toPlainText(), u"<b>News</b>"_s);
        QCOMPARE(m_server->requests.size(), 1); // nothing is downloaded unasked
        button("go")->click();
        QVERIFY(!button("go")->isEnabled());
        QTRY_VERIFY(button("go")->isEnabled());
        QVERIFY(m_installed.isEmpty());
        button("later")->click(); // when it is closed
        QTRY_VERIFY(!dialog());
        QVERIFY(m_window->isVisible());

        action("help.updates")->trigger(); // is not downloaded again
        QTRY_VERIFY(message());
        message()->close();
        QCOMPARE(m_server->requests.size(), 2);

        QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection);
        QCOMPARE(m_installed.size(), 1);
        QVERIFY(m_installed.front().endsWith(u"LoomPixel-99.0.0-test.pkg"_s));
        // Changed in the meantime: refused.
        QFile file(m_installed.front());
        QVERIFY(file.open(QIODevice::Append));
        file.write("x");
        file.close();
        QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection);
        QCOMPARE(m_installed.size(), 1);
    }

    void installingNowClosesTheWindow()
    {
        publish("99.0.0");
        updates().check(false);
        QTRY_VERIFY(dialog());
        button("go")->click();
        QTRY_VERIFY(button("go")->isEnabled());
        button("go")->click();
        QTRY_VERIFY(!m_window->isVisible());
    }

    void aFailedDownloadCanBeRepeated()
    {
        publish("99.0.0");
        const QByteArray path = "/releases/download/v99.0.0/LoomPixel-99.0.0-test.pkg";
        m_server->answers.remove(path);
        updates().check(true);
        QTRY_VERIFY(dialog());
        button("go")->click();
        QTRY_VERIFY(button("go")->isEnabled());
        QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection);
        QVERIFY(m_installed.isEmpty());
        m_server->answers[path] = {m_package};
        button("go")->click();
        QTRY_VERIFY(button("go")->isEnabled());
        button("later")->click();
        QMetaObject::invokeMethod(qApp, "aboutToQuit", Qt::DirectConnection);
        QCOMPARE(m_installed.size(), 1);
    }

    void aSkippedVersionIsOnlyShownWhenAsked()
    {
        publish("99.0.0");
        updates().check(false);
        QTRY_VERIFY(dialog());
        button("skip")->click();
        QTRY_VERIFY(!dialog());
        updates().check(false);
        QTRY_COMPARE(m_server->requests.size(), 2);
        QTest::qWait(100);
        QVERIFY(!dialog());
        updates().check(true);
        QTRY_VERIFY(dialog());
        dialog()->close();
        QTRY_VERIFY(!dialog());
        publish("99.0.1");
        updates().check(false);
        QTRY_VERIFY(dialog());
    }

    void saysWhenThereIsNothingNewOnlyWhenAsked_data()
    {
        QTest::addColumn<QByteArray>("version");
        QTest::newRow("same") << QByteArray(LOOM_VERSION);
        QTest::newRow("older") << QByteArray("0.0.1");
        QTest::newRow("unreachable") << QByteArray();
    }
    void saysWhenThereIsNothingNewOnlyWhenAsked()
    {
        QFETCH(const QByteArray, version);
        if (!version.isEmpty())
            publish(version);
        updates().check(false);
        QTRY_COMPARE(m_server->requests.size(), 1);
        QTest::qWait(100);
        QVERIFY(!dialog() && !message());
        updates().check(true);
        QTRY_VERIFY(message());
        QVERIFY(!dialog());
        message()->close();
    }

    void looksOnceADayAndOnlyIfWanted()
    {
        publish("0.0.1");
        Preferences preferences;
        preferences.checkForUpdates = false;
        preferences.save();
        updates().checkAtStart();
        QTest::qWait(100);
        QCOMPARE(m_server->requests.size(), 0);
        preferences.checkForUpdates = true;
        preferences.save();
        updates().checkAtStart();
        QTRY_VERIFY(QSettings().contains(u"updates/lastCheck"_s));
        updates().checkAtStart();
        QTest::qWait(100);
        QCOMPARE(m_server->requests.size(), 1);
        QSettings().setValue(u"updates/lastCheck"_s, QDateTime::currentDateTimeUtc().addDays(-2));
        updates().checkAtStart();
        QTRY_COMPARE(m_server->requests.size(), 2);
    }

    void withoutAPackageThePageIsOffered()
    {
        publish("99.0.0", false);
        updates().check(true);
        QTRY_VERIFY(dialog());
        QVERIFY(button("go")->text().contains(u"Page"_s));
    }

    void thePreferenceIsKept()
    {
        Preferences preferences;
        preferences.checkForUpdates = false;
        const PreferencesDialog off(preferences);
        QVERIFY(!off.preferences().checkForUpdates);
        off.preferences().save();
        QVERIFY(!Preferences::load().checkForUpdates);
    }
};

QTEST_MAIN(UpdatesTest)
#include "UpdatesTest.moc"
