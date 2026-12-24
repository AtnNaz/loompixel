#include "ui/UiTest.h"

#include "database/Database.h"
#include "motifs/Motif.h"
#include "motifs/MotifLibrary.h"
#include "motifs/MotifPackage.h"
#include "ui/OperationDialog.h"
#include "ui/features/MotifModel.h"
#include "ui/features/MotifPanel.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QUrl>

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

namespace {

constexpr Rgba8 kBlue{0, 0, 250, 255};

/// Newer versions of Qt want a QPointF here, which older ones do not take.
template <typename Event>
std::unique_ptr<Event> dragEvent(QPoint position, const QMimeData* data)
{
    if constexpr (std::is_constructible_v<Event, QPointF, Qt::DropActions, const QMimeData*, Qt::MouseButtons,
                                          Qt::KeyboardModifiers>)
        return std::make_unique<Event>(QPointF(position), Qt::CopyAction, data, Qt::LeftButton, Qt::NoModifier);
    else
        return std::make_unique<Event>(position, Qt::CopyAction, data, Qt::LeftButton, Qt::NoModifier);
}

} // namespace

class MotifsTest final : public loom::test::UiTest {
    Q_OBJECT

    QListView& list() { return *m_window->findChild<QListView*>(u"motifList"_s); }
    MotifPanel& panel() { return *m_window->findChild<MotifPanel*>(); }
    MotifModel& model() { return *qobject_cast<MotifModel*>(list().model()); }
    QComboBox& box(const char* name) { return *m_window->findChild<QComboBox*>(QLatin1StringView(name)); }
    QStringList names()
    {
        QStringList result;
        for (const MotifInfo& motif : model().motifs())
            result << motif.details.name;
        return result;
    }
    PixelImagePtr motif() { return m_window->editor().motif(); }

    static QString folder() { return QDir(libraryDirectory()).filePath(u"motifs"_s); }
    /// Fills the library before the window opens.
    static void addToLibrary(const PixelImage& image, const MotifDetails& details)
    {
        Result<MotifLibrary> library = MotifLibrary::open(folder());
        QVERIFY(library.ok());
        QVERIFY(library.value().add(image, details).ok());
    }
    void reopen()
    {
        closeWindow();
        openWithPanel();
    }

    /// Calls `use` as soon as a dialog of type D is open, however long that takes.
    template <typename D>
    void whenDialogOpens(std::function<void(D&)> use)
    {
        auto* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [timer, use = std::move(use)] {
            if (auto* dialog = qobject_cast<D*>(QApplication::activeModalWidget())) {
                timer->stop();
                timer->deleteLater();
                use(*dialog);
            }
        });
        timer->start(5);
    }
    /// A blue 4 x 2 motif with a gap at its bottom right corner.
    static PixelImage sample()
    {
        PixelImage image(Size{4, 2}, kBlue);
        image.row(1)[3] = kTransparent;
        return image;
    }
    void drop(QWidget& target, QMimeData& data, QPoint position)
    {
        const auto enter = dragEvent<QDragEnterEvent>(position, &data);
        QApplication::sendEvent(&target, enter.get());
        QVERIFY(enter->isAccepted());
        const auto dropped = dragEvent<QDropEvent>(position, &data);
        QApplication::sendEvent(&target, dropped.get());
    }

    /// The panel shares its place with others as tabs; drawing needs it in front.
    void openWithPanel()
    {
        openWindow();
        m_window->findChild<QDockWidget*>(QStringLiteral("panel.motifs"))->raise();
        QApplication::processEvents();
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QVERIFY(QDir(folder()).removeRecursively());
        openWithPanel();
    }
    void cleanup() { closeWindow(); }

    void panelIsVisibleAndHasACommandForEveryButton()
    {
        QVERIFY(m_window->findChild<QDockWidget*>(u"panel.motifs"_s)->isVisible());
        for (const char* id : {"motif.create", "motif.import", "motif.arrange"})
            QVERIFY(action(id)->isEnabled());
        for (const char* id : {"motif.exportPackage", "motif.exportPng", "motif.edit", "motif.duplicate",
                               "motif.transform", "motif.delete"})
            QVERIFY(!action(id)->isEnabled());
        action("file.close")->trigger();
        QVERIFY(!action("motif.create")->isEnabled());
        QVERIFY(action("motif.import")->isEnabled());
    }

    void createdMotifIsPlacedAgainWithTheTool()
    {
        drag({10, 20}, {13, 20});
        DocumentState state = document().snapshot();
        auto mask = std::make_shared<MaskGrid>(state.size);
        mask->fillSpan(20, 10, 14, 255);
        state.selection = mask;
        QVERIFY(document().apply(state, "Select"));

        whenDialogOpens<QDialog>([](QDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"name"_s)->setText(u"Gül"_s);
            dialog.findChild<QComboBox*>(u"category"_s)->setCurrentText(u"Flowers"_s);
            dialog.findChild<QLineEdit*>(u"tags"_s)->setText(u"red, line"_s);
            dialog.accept();
        });
        action("motif.create")->trigger();
        QTRY_COMPARE(names(), QStringList{u"Gül"_s});
        QTRY_VERIFY(motif()); // the new motif is chosen at once
        QCOMPARE(*motif(), PixelImage(Size{4, 1}, kInk));
        QCOMPARE(model().motifs()[0].details.tags, (QStringList{u"line"_s, u"red"_s}));
        QVERIFY(document().undo()); // the selection

        action("tools.motif")->trigger();
        click({50, 60});
        for (int x = 40; x < 60; ++x)
            QCOMPARE(pixel(x, 60) == kInk, x >= 48 && x < 52);
        QCOMPARE(document().state().motifs.size(), 1U);
        QCOMPARE(document().state().motifs[0].name, std::string("G\xC3\xBCl"));
        click({50, 70}); // stays ready
        QCOMPARE(pixel(50, 70), kInk);
        action("edit.undo")->trigger();
        QCOMPARE(pixel(50, 70), kWhite);
        action("edit.undo")->trigger();
        QCOMPARE(pixel(50, 60), kWhite);
        QVERIFY(document().state().motifs.empty());
    }

    void toolFollowsItsOptionsAndTheChosenMotif()
    {
        addToLibrary(sample(), {u"Blue"_s, {}, {}, {}});
        addToLibrary(PixelImage(Size{1, 1}, kInk), {u"Dot"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 2);
        action("tools.motif")->trigger();
        click({50, 50}); // no motif yet
        QVERIFY(!document().isModified());

        list().setCurrentIndex(model().index(1));
        QTRY_VERIFY(motif());
        QTest::mouseMove(&viewport(), at(20, 20));
        QVERIFY(viewport().isInteracting()); // shows the outline
        list().setCurrentIndex(model().index(0));
        QTRY_COMPARE(motif()->size, (Size{4, 2}));
        ParamSet options = m_window->editor().toolOptions("motif");
        options.set("rotation", ParamValue(90.0));
        m_window->editor().setToolOptions("motif", options);
        click({50, 50});
        QCOMPARE(pixel(49, 48), kBlue);
        QCOMPARE(pixel(50, 51), kBlue);
        QCOMPARE(pixel(49, 51), kWhite); // the gap, turned to the bottom left
        QCOMPARE(pixel(51, 48), kWhite);

        QTest::keyClick(&viewport(), Qt::Key_Escape); // hides the outline until the next click
        QVERIFY(!viewport().isInteracting());
        click({20, 20});
        QCOMPARE(pixel(20, 20), kBlue);
        // The view can be moved between two clicks.
        const Point before = viewport().view().origin();
        QTest::keyPress(&viewport(), Qt::Key_Space);
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseMove(&viewport(), QPoint(130, 90));
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, QPoint(130, 90));
        QTest::keyRelease(&viewport(), Qt::Key_Space);
        QVERIFY(viewport().view().origin() != before);
        QCOMPARE(document().undoName(), std::string("Place Motif"));
        QVERIFY(document().undo() && document().undo());
        QVERIFY(!document().isModified());
    }

    void searchAndFiltersNarrowTheList()
    {
        addToLibrary(sample(), {u"Çiçek"_s, u"Flowers"_s, {u"red"_s}, {}});
        addToLibrary(sample(), {u"Anchor"_s, u"Sea"_s, {u"red"_s}, {}});
        addToLibrary(sample(), {u"Boat"_s, u"Sea"_s, {u"blue"_s}, {}});
        reopen();
        QTRY_COMPARE(names(), (QStringList{u"Anchor"_s, u"Boat"_s, u"Çiçek"_s}));
        auto* search = m_window->findChild<QLineEdit*>(u"motifSearch"_s);
        QTest::keyClicks(search, u"cicek"_s);
        QTRY_COMPARE(names(), QStringList{u"Çiçek"_s});
        search->clear();
        QTRY_COMPARE(names().size(), 3);
        box("motifCategory").setCurrentIndex(box("motifCategory").findText(u"Sea"_s));
        QTRY_COMPARE(names(), (QStringList{u"Anchor"_s, u"Boat"_s}));
        box("motifTag").setCurrentIndex(box("motifTag").findText(u"blue"_s));
        QTRY_COMPARE(names(), QStringList{u"Boat"_s});

        // Deleting the last motif of a category takes the filter away with it.
        list().setCurrentIndex(model().index(0));
        QTRY_VERIFY(motif());
        answerNextQuestion(QMessageBox::No);
        action("motif.delete")->trigger();
        answerNextQuestion(QMessageBox::Yes);
        QTest::keyClick(&list(), Qt::Key_Delete);
        QTRY_COMPARE(names(), QStringList{u"Anchor"_s});
        QCOMPARE(box("motifTag").currentIndex(), 0);
        QVERIFY(!motif());
    }

    void editsDuplicatesAndTransforms()
    {
        addToLibrary(sample(), {u"Blue"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 1);
        list().setCurrentIndex(model().index(0));
        QTRY_VERIFY(motif());
        whenDialogOpens<QDialog>([](QDialog& dialog) {
            auto* name = dialog.findChild<QLineEdit*>(u"name"_s);
            QPushButton* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            name->setText(u"  "_s);
            QVERIFY(!ok->isEnabled());
            name->setText(u"Water"_s);
            QVERIFY(ok->isEnabled());
            ok->click();
        });
        action("motif.edit")->trigger();
        QTRY_COMPARE(names(), QStringList{u"Water"_s});

        action("motif.duplicate")->trigger();
        QTRY_COMPARE(names(), (QStringList{u"Water"_s, u"Water copy"_s}));
        QTRY_COMPARE(panel().selectedIds(), QStringList{model().motifs()[1].id});

        whenDialogOpens<QDialog>([](QDialog& dialog) {
            auto* rotation = dialog.findChild<QComboBox*>(u"rotation"_s);
            rotation->setCurrentIndex(1);
            auto* result = dialog.findChild<QComboBox*>(u"result"_s);
            result->setCurrentIndex(1);
            dialog.accept();
        });
        action("motif.transform")->trigger();
        QTRY_COMPARE(model().motifs()[1].size, (Size{2, 4}));
        QTRY_COMPARE(motif()->size, (Size{2, 4})); // the tool uses the new pixels
        QCOMPARE(model().motifs()[0].size, (Size{4, 2}));
    }

    void collectionsGroupMotifs()
    {
        addToLibrary(sample(), {u"A"_s, {}, {}, {}});
        addToLibrary(sample(), {u"B"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 2);
        list().setCurrentIndex(model().index(0));

        // Through the context menu: Add to Collection > New Collection.
        QTimer::singleShot(0, this, [this] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            QVERIFY(menu);
            for (QAction* entry : menu->actions()) {
                if (entry->menu()) {
                    whenDialogOpens<QInputDialog>([](QInputDialog& dialog) {
                        dialog.setTextValue(u"Spring"_s);
                        dialog.accept();
                    });
                    QAction* create = entry->menu()->actions().constLast();
                    menu->close();
                    create->trigger();
                    return;
                }
            }
            QFAIL("no submenu");
        });
        Q_EMIT list().customContextMenuRequested(list().visualRect(model().index(0)).center());
        QTRY_COMPARE(box("motifCollection").count(), 2);
        QCOMPARE(box("motifCollection").itemText(1), u"Spring (1)"_s);
        box("motifCollection").setCurrentIndex(1);
        QTRY_COMPARE(names(), QStringList{u"A"_s});

        // Files dropped while a collection is shown become part of it.
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"C.png"_s);
        QImage image(3, 3, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(path));
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(path)});
        drop(*list().viewport(), data, {5, 5});
        QTRY_COMPARE(names(), (QStringList{u"A"_s, u"C"_s}));
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 1); // not opened as a design
    }

    void exportsAndImportsPackages()
    {
        addToLibrary(sample(), {u"A"_s, u"Cat"_s, {}, {}});
        addToLibrary(PixelImage(Size{1, 1}, kInk), {u"B"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 2);
        const QTemporaryDir directory;
        const QString package = directory.filePath(u"both.loommotif"_s);
        const QString png = directory.filePath(u"a.png"_s);
        const auto saveAs = [this](const QString& path) {
            whenDialogOpens<QFileDialog>([path](QFileDialog& dialog) {
                dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(path);
                static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
        };
        list().selectAll();
        QVERIFY(!action("motif.exportPng")->isEnabled());
        saveAs(package);
        action("motif.exportPackage")->trigger();
        QTRY_VERIFY(QFile::exists(package));
        list().clearSelection();
        list().setCurrentIndex(model().index(0));
        QVERIFY(action("motif.exportPng")->isEnabled());
        saveAs(png);
        action("motif.exportPng")->trigger();
        QTRY_VERIFY(QFile::exists(png));
        QCOMPARE(QImage(png).size(), QSize(4, 2));

        closeWindow();
        QVERIFY(QDir(folder()).removeRecursively());
        openWithPanel();
        whenDialogOpens<QFileDialog>([package](QFileDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(package);
            static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Open)->click();
        });
        action("motif.import")->trigger();
        QTRY_COMPARE(names(), (QStringList{u"A"_s, u"B"_s}));
        QCOMPARE(model().motifs()[0].details.category, u"Cat"_s);

        // A damaged file is reported and changes nothing.
        const QString broken = directory.filePath(u"broken.loommotif"_s);
        QFile file(broken);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("nonsense");
        file.close();
        panel().importPaths({broken});
        QTRY_VERIFY(m_window->findChild<QMessageBox*>());
        QVERIFY(m_window->findChild<QMessageBox*>()->informativeText().contains(u"broken.loommotif"_s));
        QCOMPARE(names().size(), 2);
    }

    void motifIsDroppedOnTheCanvas()
    {
        addToLibrary(sample(), {u"Blue"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 1);
        const std::unique_ptr<QMimeData> data(model().mimeData({model().index(0)}));
        drop(viewport(), *data, at(30, 40));
        QTRY_COMPARE(pixel(30, 40), kBlue);
        QCOMPARE(pixel(28, 39), kBlue);
        QCOMPARE(pixel(31, 40), kWhite); // the gap
        QCOMPARE(document().state().motifs.size(), 1U);
        QVERIFY(document().undo());
        QVERIFY(!document().isModified());
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 1);

        // Files dropped on the canvas still go to the main window.
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"image.png"_s);
        QImage image(3, 3, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(path));
        QMimeData files;
        files.setUrls({QUrl::fromLocalFile(path)});
        drop(viewport(), files, at(30, 40));
        QTRY_COMPARE(m_window->findChild<QTabWidget*>()->count(), 2);
    }

    void arrangesOverTheDesign()
    {
        action("motif.arrange")->trigger(); // without a motif there is only a message
        QVERIFY(!QApplication::activeModalWidget());
        addToLibrary(sample(), {u"Blue"_s, {}, {}, {}});
        reopen();
        QTRY_COMPARE(names().size(), 1);
        list().setCurrentIndex(model().index(0));
        QTRY_VERIFY(motif());
        whenDialogOpens<OperationDialog>([](OperationDialog& dialog) {
            QVERIFY(!dialog.findChild<QWidget*>(u"motif"_s)); // the encoded motif is not shown
            dialog.findChild<QSpinBox*>(u"spacingX"_s)->setValue(1);
            dialog.findChild<QSpinBox*>(u"spacingY"_s)->setValue(3);
            dialog.accept();
        });
        action("motif.arrange")->trigger();
        QTRY_COMPARE(document().undoName(), std::string("Arrange Motif"));
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x) {
                const bool covered = x % 5 < 4 && y % 5 < 2 && !(x % 5 == 3 && y % 5 == 1);
                QCOMPARE(pixel(x, y), covered ? kBlue : kWhite);
            }
        }
        QCOMPARE(document().state().motifs[0].name, std::string("Blue"));
    }

    void thumbnailsAreLoadedOnlyWhenDrawn()
    {
        {
            Result<MotifLibrary> library = MotifLibrary::open(folder());
            QVERIFY(library.ok());
            QList<NewMotif> many;
            for (int i = 0; i < 500; ++i) {
                NewMotif motif;
                motif.details.name = u"Motif %1"_s.arg(i, 3, 10, QChar(u'0'));
                motif.png = encodeMotifPng(sample()).value();
                many << motif;
            }
            QVERIFY(library.value().add(many).ok());
        }
        closeWindow();
        openWithPanel();
        QStringList loaded;
        connect(&model(), &MotifModel::thumbnailsNeeded, this, [&](const QStringList& ids) { loaded << ids; });
        QTRY_COMPARE(names().size(), 500);
        QTRY_VERIFY(!loaded.isEmpty());
        QTRY_VERIFY(!list().grab().isNull() && loaded.contains(model().motifs()[0].id));
        QVERIFY(loaded.size() < 100);
        QVERIFY(!loaded.contains(model().motifs()[250].id));
        list().scrollToBottom();
        QTRY_VERIFY(loaded.contains(model().motifs()[498].id));
        const auto blueShown = [this] {
            const QPixmap icon = model().index(499).data(Qt::DecorationRole).value<QPixmap>();
            return icon.toImage().pixelColor(icon.width() / 2, icon.height() / 2 - 2) == QColor(0, 0, 250);
        };
        QTRY_VERIFY(blueShown());
    }
};

QTEST_MAIN(MotifsTest)
#include "MotifsTest.moc"
