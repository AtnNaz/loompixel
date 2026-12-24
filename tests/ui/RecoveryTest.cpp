#include "ui/UiTest.h"

#include "fileio/ProjectFile.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using namespace loom;
using namespace Qt::StringLiterals;

/// Starting after a crash: what "Restore" may and may not do.
class RecoveryTest final : public test::UiTest {
    Q_OBJECT

private:
    /// Leaves what a crashed instance leaves: a copy without a living owner.
    static void leaveCopy(const QString& originalPath, const QDateTime& savedAt)
    {
        const QString folder = Recovery::defaultRoot() + u"/crashed"_s;
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(project::save(DocumentState::create({30, 30}, test::kInk), folder + u"/copy.loompixel"_s).ok());
        QFile info(folder + u"/copy.json"_s);
        QVERIFY(info.open(QIODevice::WriteOnly));
        info.write(u"{\"originalPath\":\"%1\",\"name\":\"rug.loompixel\",\"savedAt\":\"%2\"}"_s
                       .arg(originalPath, savedAt.toUTC().toString(Qt::ISODate))
                       .toUtf8());
    }
    void startAndRestore()
    {
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!box)
                return;
            for (QAbstractButton* button : box->buttons()) {
                if (box->buttonRole(button) == QMessageBox::AcceptRole)
                    button->click();
            }
        });
        watcher.start(5);
        m_window = std::make_unique<ui::MainWindow>();
        m_window->show();
        QTRY_VERIFY(m_window->currentSession());
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void cleanup() { closeWindow(); }

    void anOlderOriginalKeepsItsPath()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"rug.loompixel"_s);
        QVERIFY(project::save(DocumentState::create({30, 30}, kWhite), path).ok());
        leaveCopy(path, QDateTime::currentDateTime().addSecs(60));
        startAndRestore();
        QCOMPARE(session().filePath(), path);
        QCOMPARE(pixel(3, 3), test::kInk);
        QVERIFY(document().isModified());
        QTRY_VERIFY(!QFile::exists(Recovery::defaultRoot() + u"/crashed/copy.loompixel"_s));
    }

    void aNewerOriginalIsNotOverwritten()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"rug.loompixel"_s);
        QVERIFY(project::save(DocumentState::create({30, 30}, kWhite), path).ok());
        leaveCopy(path, QDateTime::currentDateTime().addSecs(-3600));
        startAndRestore();
        QVERIFY2(session().filePath().isEmpty(), "saving has to ask for a name");
        QCOMPARE(pixel(3, 3), test::kInk);
        QVERIFY(document().isModified());
    }
};

QTEST_MAIN(RecoveryTest)
#include "RecoveryTest.moc"
