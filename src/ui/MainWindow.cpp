#include "ui/MainWindow.h"

#include "application/ApplicationLog.h"
#include "fileio/ImageFile.h"
#include "files/SaveFile.h"
#include "ui/ActionRegistry.h"
#include "ui/CanvasDialogs.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/DesignPanel.h"
#include "ui/EngineText.h"
#include "ui/HelpWindow.h"
#include "ui/OperationDialog.h"
#include "ui/PreferencesDialog.h"
#include "ui/ScreenFit.h"
#include "ui/ShortcutDialog.h"
#include "ui/ToolPanel.h"
#include "ui/features/Features.h"

#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QScreen>
#include <QSessionManager>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleHints>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>

#include <algorithm>
#include <memory>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kMaxRecentFiles = 10;
constexpr int kLayoutVersion = 4; // raise when docks or tool bars change

QString message(const Error& error) { return engineText(error.message); }

QStringList availableImagePatterns()
{
    QStringList patterns{u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.bmp"_s};
    if (isImageFormatAvailable(ImageFormat::Tiff))
        patterns << u"*.tif"_s << u"*.tiff"_s;
    return patterns;
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), m_actions(new ActionRegistry(this)), m_tabs(new QTabWidget)
{
    setObjectName(u"MainWindow"_s);
    setAcceptDrops(true);
    setDockOptions(AnimatedDocks | AllowNestedDocks | AllowTabbedDocks);
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    setCentralWidget(m_tabs);
    // Leaves room for the window frame on small laptop screens.
    resize(QSize(1360, 860).boundedTo(screen()->availableSize() - QSize(16, 48)));

    qApp->installEventFilter(new ScreenFit(this));
    createMenuBar();
    createActions();
    createPanels();
    createMenus();
    installFeatures(*this);
    if (auto* layers = findChild<QDockWidget*>(u"panel.layers"_s))
        layers->raise();
    if (auto* tool = findChild<QDockWidget*>(u"panel.tool"_s))
        resizeDocks({tool, m_tabGroups.value(u"colors"_s), m_tabGroups.value(u"design"_s)}, {190, 300, 330}, Qt::Vertical);
    createToolActions();
    createToolBars();
    createStatusBar();
    m_defaultLayout = saveState(kLayoutVersion);

    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onCurrentTabChanged);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (m_theme == Theme::System)
            applyTheme(m_theme);
    });

    // Windows sends this, and no close events, when the user signs out or shuts
    // down. Refusing makes it wait while the user answers.
    connect(qApp, &QGuiApplication::commitDataRequest, this,
            [this](QSessionManager& manager) {
                const bool unsaved = std::any_of(m_documents.begin(), m_documents.end(), [](const Tab& tab) {
                    return tab.session->document().isModified() || tab.session->document().isEditing() || tab.session->isBusy();
                });
                if (unsaved || m_tasks.isBusy()) {
                    manager.cancel();
                    QTimer::singleShot(0, this, &QWidget::close);
                }
            },
            Qt::DirectConnection);

    loadSettings();
    onCurrentTabChanged();
}

MainWindow::~MainWindow()
{
    // Views refer to their session's document and must go first.
    disconnect(m_tabs, nullptr, this, nullptr);
    // Taken out first: deleting a view shows its neighbour, which reports back.
    for (const std::vector<Tab> documents = std::exchange(m_documents, {}); const Tab& tab : documents) {
        delete tab.view;
        delete tab.session;
    }
}

// -------------------------------------------------------------------- setup

void MainWindow::createActions()
{
    const auto on = [this](QAction* action, auto handler) { connect(action, &QAction::triggered, this, handler); };
    const auto withView = [this](auto operation) {
        return [this, operation] {
            if (CanvasView* view = currentView())
                operation(view->viewport());
        };
    };
    const auto key = [](QKeyCombination combination) { return QList<QKeySequence>{QKeySequence(combination)}; };

    on(m_actions->add(u"file.new"_s, tr("&New…"), QKeySequence::keyBindings(QKeySequence::New), u"new"_s),
       &MainWindow::newDesign);
    on(m_actions->add(u"file.open"_s, tr("&Open…"), QKeySequence::keyBindings(QKeySequence::Open), u"open"_s),
       &MainWindow::openFiles);
    on(m_actions->add(u"file.close"_s, tr("&Close"), key(Qt::CTRL | Qt::Key_W)),
       [this] { closeTab(m_tabs->currentIndex()); });
    on(m_actions->add(u"file.save"_s, tr("&Save"), QKeySequence::keyBindings(QKeySequence::Save), u"save"_s),
       [this] { save(currentSession()); });
    on(m_actions->add(u"file.saveAs"_s, tr("Save &As…"), key(Qt::CTRL | Qt::SHIFT | Qt::Key_S)),
       [this] { saveAs(currentSession()); });
    on(m_actions->add(u"file.export"_s, tr("&Export Image…"), key(Qt::CTRL | Qt::Key_E), u"export"_s),
       &MainWindow::exportDesign);
    QAction* quit = m_actions->add(u"file.quit"_s, tr("&Quit"), key(Qt::CTRL | Qt::Key_Q));
    quit->setMenuRole(QAction::QuitRole);
    on(quit, &QWidget::close);

    on(m_actions->add(u"edit.undo"_s, tr("&Undo"), QKeySequence::keyBindings(QKeySequence::Undo), u"undo"_s), [this] {
        if (DocumentSession* session = currentSession())
            session->document().undo();
    });
    on(m_actions->add(u"edit.redo"_s, tr("&Redo"), QKeySequence::keyBindings(QKeySequence::Redo), u"redo"_s), [this] {
        if (DocumentSession* session = currentSession())
            session->document().redo();
    });
    on(m_actions->add(u"edit.shortcuts"_s, tr("&Keyboard Shortcuts…")), &MainWindow::editShortcuts);

    on(m_actions->add(u"view.zoomIn"_s, tr("Zoom &In"),
                      {QKeySequence(Qt::Key_Plus), QKeySequence(Qt::Key_Equal)}, u"zoom-in"_s),
       withView([](CanvasViewport& v) { v.zoomIn(); }));
    on(m_actions->add(u"view.zoomOut"_s, tr("Zoom &Out"), key(Qt::Key_Minus), u"zoom-out"_s),
       withView([](CanvasViewport& v) { v.zoomOut(); }));
    on(m_actions->add(u"view.zoomFit"_s, tr("&Fit in Window"), key(Qt::CTRL | Qt::Key_0), u"zoom-fit"_s),
       withView([](CanvasViewport& v) { v.fitToWindow(); }));
    on(m_actions->add(u"view.zoom100"_s, tr("&Actual Pixels (100%)"), key(Qt::CTRL | Qt::Key_1), u"zoom-100"_s),
       withView([](CanvasViewport& v) { v.setZoom(1.0); }));

    QAction* pixelGrid = m_actions->add(u"view.pixelGrid"_s, tr("&Pixel Grid"), key(Qt::CTRL | Qt::Key_G), u"grid"_s);
    pixelGrid->setCheckable(true);
    connect(pixelGrid, &QAction::toggled, this, [this](bool checked) {
        ViewStyle style = m_editor.viewStyle();
        style.pixelGrid.visible = checked;
        m_editor.setViewStyle(style);
    });
    QAction* majorGrid = m_actions->add(u"view.designGrid"_s, tr("&Design Grid"), key(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    majorGrid->setCheckable(true);
    connect(majorGrid, &QAction::toggled, this, [this](bool checked) {
        ViewStyle style = m_editor.viewStyle();
        style.majorGrid.visible = checked;
        m_editor.setViewStyle(style);
    });
    connect(&m_editor, &EditorState::viewStyleChanged, this, [this, pixelGrid, majorGrid] {
        pixelGrid->setChecked(m_editor.viewStyle().pixelGrid.visible);
        majorGrid->setChecked(m_editor.viewStyle().majorGrid.visible);
    });
    on(m_actions->add(u"view.gridSettings"_s, tr("Grid &Settings…")), &MainWindow::editGrid);

    QAction* gpu = m_actions->add(u"view.gpu"_s, tr("Draw with the G&PU"));
    gpu->setCheckable(true);
    gpu->setChecked(m_editor.gpuEnabled());
    connect(gpu, &QAction::toggled, this, &MainWindow::setGpuEnabled);

    on(m_actions->add(u"image.canvasSize"_s, tr("Canvas &Size…"), key(Qt::CTRL | Qt::ALT | Qt::Key_C)),
       &MainWindow::editCanvasSize);

    on(m_actions->add(u"colors.choose"_s, tr("&Choose Drawing Colour…")), [this] { m_colorPanel->chooseColor(); });
    on(m_actions->add(u"colors.addToPalette"_s, tr("&Add Colour to Palette")),
       [this] { m_colorPanel->addCurrentColor(); });

    // Comma and period are unmodified keys on Turkish and most other layouts;
    // the usual brackets are not.
    on(m_actions->add(u"tools.smaller"_s, tr("&Smaller Brush"), key(Qt::Key_Comma)), [this] { changeBrushSize(-1); });
    on(m_actions->add(u"tools.larger"_s, tr("&Larger Brush"), key(Qt::Key_Period)), [this] { changeBrushSize(1); });

    on(m_actions->add(u"window.next"_s, tr("&Next Document"), QKeySequence::keyBindings(QKeySequence::NextChild)),
       [this] { m_tabs->setCurrentIndex((m_tabs->currentIndex() + 1) % std::max(1, m_tabs->count())); });
    on(m_actions->add(u"window.previous"_s, tr("&Previous Document"),
                      QKeySequence::keyBindings(QKeySequence::PreviousChild)),
       [this] {
           const int count = std::max(1, m_tabs->count());
           m_tabs->setCurrentIndex((m_tabs->currentIndex() + count - 1) % count);
       });
    on(m_actions->add(u"window.resetLayout"_s, tr("&Reset Panel Layout")), &MainWindow::resetLayout);

    on(m_actions->add(u"help.guide"_s, tr("&Weaving Guide"), {QKeySequence(QKeySequence::HelpContents)}), [this] {
        if (auto* open = findChild<HelpWindow*>()) {
            open->raise();
            open->activateWindow();
        } else {
            (new HelpWindow(this))->show();
        }
    });
    on(m_actions->add(u"help.log"_s, tr("Show &Log File")),
       [] { QDesktopServices::openUrl(QUrl::fromLocalFile(applicationLogPath())); });
    on(m_actions->add(u"help.saveLogs"_s, tr("&Save Logs in One File…")), &MainWindow::saveLogs);
    QAction* about = m_actions->add(u"help.about"_s, tr("&About LoomPixel"));
    about->setMenuRole(QAction::AboutRole);
    on(about, &MainWindow::showAbout);
}

void MainWindow::saveLogs()
{
    const QString name = u"LoomPixel-log-%1.txt"_s.arg(QDateTime::currentDateTime().toString(u"yyyyMMdd-HHmm"_s));
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Logs"),
                                                      QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)).filePath(name),
                                                      tr("Text (*.txt)"));
    if (path.isEmpty())
        return;
    // What faults of a display depend on; for the developer, so not translated.
    QStringList about{u"LoomPixel %1, Qt %2, %3 (%4), %5"_s.arg(QCoreApplication::applicationVersion(), QString::fromLatin1(qVersion()),
                                                              QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(), QLocale().name())};
    for (const QScreen* screen : QGuiApplication::screens())
        about << u"Screen %1 x %2 at %3 %"_s.arg(screen->geometry().width()).arg(screen->geometry().height()).arg(qRound(100.0 * screen->devicePixelRatio()));
    if (CanvasView* view = currentView()) {
        const Size size = view->viewport().view().canvas();
        about << u"Canvas %1 x %2 px, drawn with %3"_s.arg(size.width).arg(size.height).arg(view->viewport().backendName());
    }
    SaveFile file(path);
    const QByteArray text = collectedLogs(about.join(u'\n') + u'\n');
    if (file.open(QIODevice::WriteOnly) && file.write(text) == text.size() && file.commit())
        statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(path).fileName()), 4000);
    else
        showError(tr("The logs could not be saved."), file.errorString());
}

void MainWindow::createPanels()
{
    m_toolPanel = new ToolPanel(m_editor);
    m_colorPanel = new ColorPanel(m_editor);
    m_designPanel = new DesignPanel;
    addPanel(u"panel.tool"_s, tr("Tool Properties"), m_toolPanel, true, {});
    addPanel(u"panel.color"_s, tr("Colours"), m_colorPanel, true, u"colors"_s);
    addPanel(u"panel.design"_s, tr("Design Properties"), m_designPanel, true, u"design"_s);
}

QDockWidget* MainWindow::addPanel(const QString& id, const QString& title, QWidget* content, bool visibleByDefault,
                                  const QString& tabGroup)
{
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(id);
    // Scrolling keeps the window usable on small screens: without it, the
    // panels' heights add up to more than a laptop shows.
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    scroll->setMinimumSize(content->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width(), 60);
    dock->setWidget(scroll);
    addDockWidget(Qt::RightDockWidgetArea, dock);
    if (!tabGroup.isEmpty()) {
        if (QDockWidget* first = m_tabGroups.value(tabGroup)) {
            tabifyDockWidget(first, dock);
            first->raise();
        } else {
            m_tabGroups.insert(tabGroup, dock);
        }
    }
    dock->setVisible(visibleByDefault);
    menu(MenuId::Window)->addAction(dock->toggleViewAction());
    return dock;
}

void MainWindow::createMenuBar()
{
    // In the order of MenuId. Hidden while empty, so there is never a menu
    // without working commands.
    const QString titles[] = {tr("&File"),    tr("&Edit"),   tr("&View"),    tr("&Image"),      tr("&Design"),
                              tr("&Colours"), tr("&Rapport"), tr("&Motifs"), tr("&Tools"),      tr("Te&xtile"),
                              tr("&Production"), tr("&Window"), tr("&Help")};
    int id = 0;
    for (const QString& title : titles) {
        QMenu* top = menuBar()->addMenu(title);
        top->menuAction()->setVisible(false);
        m_menus.insert(id++, top);
    }
}

QMenu* MainWindow::menu(MenuId id)
{
    QMenu*& entry = m_menus[static_cast<int>(id)];
    if (!entry) {
        entry = id == MenuId::Select    ? menu(MenuId::Edit)->addMenu(tr("&Select"))
            : id == MenuId::Transform ? menu(MenuId::Edit)->addMenu(tr("&Transform"))
                                      : menu(MenuId::Design)->addMenu(tr("&Layers"));
    }
    entry->menuAction()->setVisible(true);
    return entry;
}

void MainWindow::createMenus()
{
    const auto fill = [this](QMenu* menu, std::initializer_list<const char*> ids) {
        for (const char* id : ids) {
            if (*id == '\0')
                menu->addSeparator();
            else
                menu->addAction(findChild<QAction*>(QLatin1StringView(id), Qt::FindDirectChildrenOnly));
        }
    };
    QMenu* file = menu(MenuId::File);
    fill(file, {"file.new", "file.open"});
    m_recentMenu = file->addMenu(tr("Open &Recent"));
    fill(file, {"", "file.close", "file.save", "file.saveAs", "", "file.export", "", "file.quit"});
    fill(menu(MenuId::Edit), {"edit.undo", "edit.redo", "", "edit.shortcuts"});

    QMenu* view = menu(MenuId::View);
    fill(view, {"view.zoomIn", "view.zoomOut", "view.zoomFit", "view.zoom100", "", "view.pixelGrid",
                "view.designGrid", "view.gridSettings", ""});
    QMenu* themes = view->addMenu(tr("&Theme"));
    auto* themeGroup = new QActionGroup(this);
    for (const auto& [theme, label] : {std::pair{Theme::System, tr("Follow &System")},
                                       std::pair{Theme::Light, tr("&Light")}, std::pair{Theme::Dark, tr("&Dark")}}) {
        QAction* action = themes->addAction(label);
        action->setCheckable(true);
        action->setData(themeName(theme));
        themeGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, chosen = theme] { setTheme(chosen); });
    }
    connect(themes, &QMenu::aboutToShow, this, [this, themeGroup] {
        for (QAction* action : themeGroup->actions())
            action->setChecked(action->data().toString() == themeName(m_theme));
    });
    fill(view, {"view.gpu"});

    fill(menu(MenuId::Image), {"image.canvasSize"});
    fill(menu(MenuId::Colors), {"colors.choose", "colors.addToPalette"});
    // Panels have added themselves to the Window menu already.
    fill(menu(MenuId::Window), {"", "window.resetLayout", "", "window.next", "window.previous", ""});
    fill(menu(MenuId::Help), {"help.guide", "", "help.log", "help.saveLogs", "", "help.about"});
}

void MainWindow::createToolBars()
{
    const auto action = [this](const char* id) {
        return findChild<QAction*>(QLatin1StringView(id), Qt::FindDirectChildrenOnly);
    };
    QToolBar* main = addToolBar(tr("Main Toolbar"));
    main->setObjectName(u"toolbar.main"_s);
    main->setIconSize({20, 20});
    main->addActions({action("file.new"), action("file.open"), action("file.save"), action("file.export")});
    main->addSeparator();
    main->addActions({action("edit.undo"), action("edit.redo")});
    main->addSeparator();
    main->addActions({action("view.zoomIn"), action("view.zoomOut"), action("view.zoomFit"), action("view.zoom100"),
                      action("view.pixelGrid")});
}

void MainWindow::createToolActions()
{
    auto* bar = new QToolBar(tr("Tools"));
    bar->setObjectName(u"toolbar.tools"_s);
    bar->setIconSize({20, 20});
    bar->setAllowedAreas(Qt::LeftToolBarArea | Qt::RightToolBarArea);
    addToolBar(Qt::LeftToolBarArea, bar);
    // Two columns: one would be too long for laptop screens, and the tools at
    // its end would be hidden.
    auto* grid = new QWidget;
    auto* cells = new QGridLayout(grid);
    cells->setContentsMargins(1, 1, 1, 1);
    cells->setSpacing(1);
    bar->addWidget(grid);
    int cell = 0;

    std::vector<const ToolDescriptor*> tools;
    for (const ToolDescriptor& tool : m_editor.tools().all())
        tools.push_back(&tool);
    std::stable_sort(tools.begin(), tools.end(),
                     [](const ToolDescriptor* a, const ToolDescriptor* b) { return a->group < b->group; });
    auto* group = new QActionGroup(this);
    int previousGroup = tools.empty() ? 0 : tools.front()->group;
    for (const ToolDescriptor* tool : tools) {
        QList<QKeySequence> shortcuts;
        if (!tool->shortcut.empty())
            shortcuts << QKeySequence::fromString(QString::fromStdString(tool->shortcut), QKeySequence::PortableText);
        QAction* action = m_actions->add(u"tools."_s + QString::fromStdString(tool->id), engineText(tool->label),
                                         shortcuts, QString::fromStdString(tool->icon));
        action->setStatusTip(engineText(tool->hint));
        action->setCheckable(true);
        action->setChecked(tool->id == m_editor.tool().id);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, id = tool->id] {
            // Choosing the tool again starts it again (free transform).
            if (id == m_editor.tool().id && currentViewport())
                currentViewport()->activateTool();
            m_editor.setTool(id);
        });
        connect(&m_editor, &EditorState::toolChanged, action,
                [this, action, id = tool->id] { action->setChecked(m_editor.tool().id == id); });
        if (tool->group != previousGroup) {
            menu(MenuId::Tools)->addSeparator();
            cell += cell % 2; // every group starts a new row
            cells->setRowMinimumHeight(cell / 2, 5);
            cell += 2;
            previousGroup = tool->group;
        }
        auto* button = new QToolButton;
        button->setDefaultAction(action);
        button->setAutoRaise(true);
        button->setIconSize(bar->iconSize());
        cells->addWidget(button, cell / 2, cell % 2);
        ++cell;
        menu(MenuId::Tools)->addAction(action);
    }
    menu(MenuId::Tools)->addSeparator();
    for (const char* id : {"tools.smaller", "tools.larger"})
        menu(MenuId::Tools)->addAction(findChild<QAction*>(QLatin1StringView(id), Qt::FindDirectChildrenOnly));
}

void MainWindow::createStatusBar()
{
    const auto add = [this](int minimumCharacters) {
        auto* label = new QLabel;
        label->setMinimumWidth(label->fontMetrics().averageCharWidth() * minimumCharacters);
        statusBar()->addPermanentWidget(label);
        return label;
    };
    m_statusTask = new QLabel;
    statusBar()->addWidget(m_statusTask);
    m_statusBusy = new QProgressBar;
    m_statusBusy->setRange(0, 0);
    m_statusBusy->setFixedWidth(90);
    m_statusBusy->setTextVisible(false);
    m_statusBusy->hide();
    statusBar()->addWidget(m_statusBusy);
    m_statusCancel = new QToolButton;
    m_statusCancel->setText(tr("Cancel"));
    m_statusCancel->hide();
    connect(m_statusCancel, &QToolButton::clicked, &m_operations, &OperationRunner::cancel);
    statusBar()->addWidget(m_statusCancel);
    m_statusTool = add(14);
    m_statusColor = add(11);
    m_statusPosition = add(16);
    m_statusCanvas = add(18);
    m_statusZoom = add(9);
    m_statusBackend = add(8);
    m_statusBackend->setToolTip(tr("What draws the canvas"));

    const auto showTool = [this] { m_statusTool->setText(engineText(m_editor.tool().label)); };
    const auto showColor
        = [this] { m_statusColor->setText(QString::fromStdString(toHex(m_editor.color()))); };
    connect(&m_editor, &EditorState::toolChanged, this, showTool);
    connect(&m_editor, &EditorState::colorChanged, this, showColor);
    const auto showActivity = [this] {
        QStringList tasks = m_tasks.activeTasks();
        if (m_operations.isRunning())
            tasks << engineText(m_operations.runningLabel().toStdString());
        m_statusBusy->setRange(0, 0);
        m_statusTask->setText(tasks.isEmpty() ? QString() : tasks.join(u", "_s) + u'…');
        m_statusBusy->setVisible(!tasks.isEmpty());
        m_statusCancel->setVisible(m_operations.isRunning());
    };
    connect(&m_tasks, &FileTasks::activityChanged, this, showActivity);
    connect(&m_operations, &OperationRunner::activityChanged, this, showActivity);
    connect(&m_operations, &OperationRunner::progressChanged, this, [this](double fraction) {
        m_statusBusy->setRange(0, 100);
        m_statusBusy->setValue(static_cast<int>(fraction * 100.0));
    });
    showTool();
    showColor();
}

// ----------------------------------------------------------------- settings

void MainWindow::loadSettings()
{
    QSettings settings;
    m_actions->loadShortcuts(settings);
    setTheme(themeFromName(settings.value(u"theme"_s).toString()));
    restoreGeometry(settings.value(u"window/geometry"_s).toByteArray());
    restoreState(settings.value(u"window/state"_s).toByteArray(), kLayoutVersion);

    ViewStyle style = m_editor.viewStyle();
    style.pixelGrid.visible = settings.value(u"grid/pixel"_s, true).toBool();
    style.majorGrid.visible = settings.value(u"grid/design"_s, false).toBool();
    style.majorGrid.spacingX = std::clamp(settings.value(u"grid/spacingX"_s, 10).toInt(), 1, kMaxCanvasDimension);
    style.majorGrid.spacingY = std::clamp(settings.value(u"grid/spacingY"_s, 10).toInt(), 1, kMaxCanvasDimension);
    m_editor.setViewStyle(style);

    // The environment variable helps on machines whose driver misbehaves before
    // the menu can be reached.
    const bool forcedCpu = qEnvironmentVariable("LOOMPIXEL_RENDERER") == "cpu"_L1;
    m_editor.setGpuEnabled(!forcedCpu && settings.value(u"gpu"_s, true).toBool());
    {
        QAction* gpu = findChild<QAction*>(u"view.gpu"_s);
        const QSignalBlocker blocker(gpu);
        gpu->setChecked(m_editor.gpuEnabled());
    }
    rebuildRecentMenu();
}

void MainWindow::saveSettings()
{
    QSettings settings;
    settings.setValue(u"window/geometry"_s, saveGeometry());
    settings.setValue(u"window/state"_s, saveState(kLayoutVersion));
    const ViewStyle& style = m_editor.viewStyle();
    settings.setValue(u"grid/pixel"_s, style.pixelGrid.visible);
    settings.setValue(u"grid/design"_s, style.majorGrid.visible);
    settings.setValue(u"grid/spacingX"_s, style.majorGrid.spacingX);
    settings.setValue(u"grid/spacingY"_s, style.majorGrid.spacingY);
}

void MainWindow::resetLayout() { restoreState(m_defaultLayout, kLayoutVersion); }

void MainWindow::setTheme(Theme theme)
{
    m_theme = theme;
    applyTheme(theme);
    QSettings().setValue(u"theme"_s, themeName(theme));
}

void MainWindow::setGpuEnabled(bool enabled)
{
    m_editor.setGpuEnabled(enabled);
    QSettings().setValue(u"gpu"_s, enabled);
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::PaletteChange)
        m_actions->refreshIcons();
    QMainWindow::changeEvent(event);
}

// ---------------------------------------------------------------- documents

DocumentSession* MainWindow::addDocument(DocumentState state, const QString& untitledName, const QString& projectPath)
{
    auto* session = new DocumentSession(std::move(state), untitledName, this,
                                        static_cast<std::size_t>(Preferences::load().undoMegabytes) * 1024 * 1024);
    session->setFilePath(projectPath);
    auto* view = new CanvasView(*session, m_editor);
    m_documents.push_back({view, session});

    connect(session, &DocumentSession::titleChanged, this, [this] {
        updateTitles();
        updateActions();
    });
    connect(session, &DocumentSession::changed, this, [this, session](const DocumentChange& change) {
        if (change.canvasSize && session == currentSession())
            updateViewStatus();
    });
    CanvasViewport& viewport = view->viewport();
    connect(&viewport, &CanvasViewport::viewChanged, this, &MainWindow::updateViewStatus);
    connect(&viewport, &CanvasViewport::backendChanged, this, &MainWindow::updateViewStatus);
    connect(&viewport, &CanvasViewport::hoveredPixelChanged, this, &MainWindow::updateHover);
    connect(&viewport, &CanvasViewport::toolRefused, this, [this](ToolRefusal reason) {
        QString text;
        switch (reason) {
        case ToolRefusal::LayerHidden: text = tr("The current layer is hidden."); break;
        case ToolRefusal::LayerLocked: text = tr("The current layer is locked."); break;
        case ToolRefusal::NoLayer: text = tr("The design has no layer to draw on."); break;
        case ToolRefusal::NothingSelected: text = tr("There is nothing to work on here."); break;
        case ToolRefusal::NoMotif: text = tr("Choose a motif in the Motifs panel first."); break;
        case ToolRefusal::NoPattern: text = tr("Define a pattern first."); break;
        }
        showStatus(text);
    });
    connect(&viewport, &CanvasViewport::busyRefused, this,
            [this] { showStatus(tr("Wait until the running operation has finished.")); });

    const int index = m_tabs->addTab(view, session->displayName());
    updateTitles();
    m_tabs->setCurrentIndex(index);
    view->viewport().setFocus();
    return session;
}

bool MainWindow::isOpenElsewhere(const QString& path, const DocumentSession* session) const
{
    const int other = tabOfFile(path);
    return other >= 0 && other != tabOf(session);
}

int MainWindow::tabOfFile(const QString& path) const
{
    const auto it = std::find_if(m_documents.begin(), m_documents.end(), [&](const Tab& tab) {
        return isSameFile(tab.session->filePath(), path);
    });
    return it == m_documents.end() ? -1 : static_cast<int>(it - m_documents.begin());
}

int MainWindow::tabOf(const DocumentSession* session) const
{
    const auto it = std::find_if(m_documents.begin(), m_documents.end(),
                                 [session](const Tab& tab) { return tab.session == session; });
    return it == m_documents.end() ? -1 : static_cast<int>(it - m_documents.begin());
}

DocumentSession* MainWindow::currentSession()
{
    const int index = m_tabs->currentIndex();
    return index < 0 || index >= static_cast<int>(m_documents.size()) ? nullptr
                                                                      : m_documents[static_cast<std::size_t>(index)].session;
}

CanvasView* MainWindow::currentView() const
{
    const int index = m_tabs->currentIndex();
    return index < 0 || index >= static_cast<int>(m_documents.size()) ? nullptr
                                                                      : m_documents[static_cast<std::size_t>(index)].view;
}

void MainWindow::newDesign()
{
    NewDesignDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted)
        addDocument(dialog.createState(), tr("Untitled %1").arg(++m_untitledCount));
}

void MainWindow::openFiles()
{
    const QStringList images = availableImagePatterns();
    const QString filter = tr("All supported files (%1);;LoomPixel projects (*.loompixel);;Images (%2)")
                               .arg(u"*.loompixel "_s + images.join(u' '), images.join(u' '));
    openPaths(QFileDialog::getOpenFileNames(this, tr("Open"), lastDirectory(), filter));
}

void MainWindow::openPaths(const QStringList& paths)
{
    for (const QString& path : paths) {
        const QString absolute = QFileInfo(path).absoluteFilePath();
        rememberDirectory(absolute);
        if (const int existing = tabOfFile(absolute); existing >= 0) {
            m_tabs->setCurrentIndex(existing);
            continue;
        }
        if (m_opening.contains(absolute))
            continue;
        m_opening.insert(absolute);
        m_tasks.open(absolute, this, [this, absolute](Result<project::Loaded> result) {
            m_opening.remove(absolute);
            const QString name = QFileInfo(absolute).fileName();
            // Restoring after a crash may have opened it in the meantime.
            if (const int existing = tabOfFile(absolute); existing >= 0) {
                m_tabs->setCurrentIndex(existing);
                return;
            }
            if (!result) {
                showError(tr("“%1” could not be opened.").arg(name), message(result.error()));
                return;
            }
            project::Loaded loaded = std::move(result).value();
            addDocument(std::move(loaded.state), QFileInfo(absolute).completeBaseName(),
                        isProjectPath(absolute) ? absolute : QString());
            addRecentFile(absolute);
            if (!loaded.warnings.isEmpty())
                showError(tr("“%1” was opened with warnings.").arg(name), loaded.warnings.join(u'\n'));
        });
    }
}

void MainWindow::save(DocumentSession* session, std::function<void(bool)> done)
{
    if (!session)
        return;
    if (session->filePath().isEmpty())
        saveAs(session, std::move(done));
    else
        saveTo(session, session->filePath(), std::move(done));
}

void MainWindow::saveAs(DocumentSession* session, std::function<void(bool)> done)
{
    if (!session)
        return;
    const QPointer<DocumentSession> guard = session;
    const QString suggested = session->filePath().isEmpty()
        ? QDir(lastDirectory()).filePath(session->displayName() + u".loompixel"_s)
        : session->filePath();
    QString path = QFileDialog::getSaveFileName(this, tr("Save Project"), suggested,
                                                tr("LoomPixel projects (*.loompixel)"));
    if (path.isEmpty() || !guard) {
        if (done)
            done(false);
        return;
    }
    if (!isProjectPath(path)) {
        path += u".loompixel"_s;
        // The dialog only asked about the name without the extension.
        if (QFileInfo::exists(path)
            && QMessageBox::question(this, tr("Save Project"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes) {
            if (done)
                done(false);
            return;
        }
    }
    if (isOpenElsewhere(path, session)) {
        showError(tr("“%1” is open in another tab.").arg(QFileInfo(path).fileName()),
                  tr("Choose another name, or close that design first."));
        if (done)
            done(false);
        return;
    }
    rememberDirectory(path);
    saveTo(session, path, std::move(done));
}

void MainWindow::saveTo(DocumentSession* session, const QString& path, std::function<void(bool)> done)
{
    if (session->isSaving()) {
        statusBar()->showMessage(tr("This design is already being saved."), 4000);
        if (done)
            done(false);
        return;
    }
    commitPendingInput(session);
    m_tasks.setKeepBackup(Preferences::load().keepBackup);
    session->save(m_tasks, path, [this, path, done = std::move(done)](const Status& status) {
        if (status) {
            addRecentFile(path);
            statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(path).fileName()), 4000);
        } else {
            showError(tr("“%1” could not be saved.").arg(QFileInfo(path).fileName()), message(status.error()));
        }
        if (done)
            done(status.ok());
    });
}

void MainWindow::confirmClose(DocumentSession* session, std::function<void(bool)> done)
{
    commitPendingInput(session);
    if (session->isSaving()) {
        // Ask again when the running save has ended.
        connect(&m_tasks, &FileTasks::activityChanged, session,
                [this, session, done = std::move(done)] { confirmClose(session, done); },
                Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        return;
    }
    if (session->isBusy()) {
        // Its result belongs to the design, too. Cancel in the status bar works.
        showStatus(tr("Waiting for the running operation…"));
        connect(&m_operations, &OperationRunner::activityChanged, session,
                [this, session, done = std::move(done)] { confirmClose(session, done); },
                Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        return;
    }
    if (!session->document().isModified()) {
        done(true);
        return;
    }
    m_tabs->setCurrentIndex(tabOf(session));
    QMessageBox box(QMessageBox::Warning, tr("Unsaved Changes"),
                    tr("Save the changes to “%1” before closing?").arg(session->displayName()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setInformativeText(tr("Unsaved changes are lost if you do not save them."));
    box.setDefaultButton(QMessageBox::Save);
    switch (box.exec()) {
    case QMessageBox::Save:
        save(session, [this, session, done = std::move(done)](bool saved) {
            // The design stays editable while it is being saved. Check again,
            // which also ends a stroke that is still being drawn, rather than
            // lose the work done in the meantime.
            if (saved)
                confirmClose(session, done);
            else
                done(saved);
        });
        break;
    case QMessageBox::Discard: done(true); break;
    default: done(false); break;
    }
}

void MainWindow::closeTab(int index)
{
    if (index < 0 || index >= static_cast<int>(m_documents.size()))
        return;
    DocumentSession* session = m_documents[static_cast<std::size_t>(index)].session;
    confirmClose(session, [this, session](bool mayClose) {
        if (mayClose)
            removeTab(session);
    });
}

void MainWindow::removeTab(const DocumentSession* session)
{
    const int index = tabOf(session);
    if (index < 0)
        return;
    const Tab tab = m_documents[static_cast<std::size_t>(index)];
    m_documents.erase(m_documents.begin() + index);
    m_tabs->removeTab(index);
    onCurrentTabChanged();
    delete tab.view; // before the session it refers to
    tab.session->deleteLater(); // may be calling us from its own save callback
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_quitConfirmed) {
        saveSettings();
        event->accept();
        return;
    }
    event->ignore();
    if (!std::exchange(m_quitting, true))
        QTimer::singleShot(0, this, &MainWindow::continueQuit);
}

/// Asks about one document after another and closes nothing until every answer
/// is in, so "Cancel" leaves all of them open. Saves and exports run in the
/// background and resume here.
void MainWindow::continueQuit()
{
    if (!m_quitting)
        return;
    for (const Tab& tab : m_documents) {
        DocumentSession* session = tab.session;
        const auto decision = m_quitDecisions.constFind(session);
        if (decision != m_quitDecisions.constEnd() && decision.value() == session->document().stateId())
            continue;
        confirmClose(session, [this, session](bool mayClose) {
            if (!mayClose) {
                abortQuit();
                return;
            }
            m_quitDecisions.insert(session, session->document().stateId());
            QTimer::singleShot(0, this, &MainWindow::continueQuit);
        });
        return;
    }
    if (!findChildren<QMessageBox*>().isEmpty()) {
        abortQuit(); // an error message is waiting to be read
    } else if (m_tasks.isBusy()) {
        // An export is still running, and it may yet report an error.
        connect(&m_tasks, &FileTasks::activityChanged, this, &MainWindow::continueQuit,
                Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    } else {
        m_quitConfirmed = true;
        close();
    }
}

void MainWindow::abortQuit()
{
    m_quitting = false;
    m_quitDecisions.clear();
}

void MainWindow::commitPendingInput(DocumentSession* session)
{
    if (const int index = tabOf(session); index >= 0)
        m_documents[static_cast<std::size_t>(index)].view->viewport().finishInteraction();
    m_designPanel->commitPendingEdits();
    commitFocusedField(true);
}

void MainWindow::commitFocusedField(bool keepFocus)
{
    if (auto* box = qobject_cast<QAbstractSpinBox*>(QApplication::focusWidget())) {
        box->interpretText(); // emits valueChanged if the text is new
        if (!keepFocus)
            box->clearFocus();
        return;
    }
    if (const QPointer<QWidget> editor = QApplication::focusWidget();
        qobject_cast<QLineEdit*>(editor) || qobject_cast<QPlainTextEdit*>(editor)) {
        editor->clearFocus();
        if (keepFocus && editor && editor->isVisible())
            editor->setFocus();
    }
}

void MainWindow::exportDesign()
{
    DocumentSession* session = currentSession();
    if (!session)
        return;
    commitPendingInput(session);
    const QPointer<DocumentSession> guard = session; // dialogs let other events run

    struct Choice {
        ImageFormat format;
        QString filter;
        QString suffix;
    };
    QList<Choice> choices{{ImageFormat::Png, tr("PNG image (*.png)"), u".png"_s}};
    if (isImageFormatAvailable(ImageFormat::Tiff))
        choices.append({ImageFormat::Tiff, tr("TIFF image (*.tif *.tiff)"), u".tif"_s});
    choices.append({ImageFormat::Jpeg, tr("JPEG image (*.jpg *.jpeg)"), u".jpg"_s});
    choices.append({ImageFormat::Bmp, tr("BMP image (*.bmp)"), u".bmp"_s});
    QStringList filters;
    for (const Choice& choice : std::as_const(choices))
        filters << choice.filter;

    const QString base = QFileInfo(session->displayName()).completeBaseName();
    QString selected;
    QString path = QFileDialog::getSaveFileName(this, tr("Export Image"), QDir(lastDirectory()).filePath(base + u".png"_s),
                                                filters.join(u";;"_s), &selected);
    if (path.isEmpty() || !guard)
        return;

    ExportOptions options;
    if (const auto format = imageFormatFromPath(path)) {
        options.format = *format;
    } else {
        const Choice& choice = choices[std::max<qsizetype>(0, filters.indexOf(selected))];
        options.format = choice.format;
        path += choice.suffix;
        if (QFileInfo::exists(path)
            && QMessageBox::question(this, tr("Export Image"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    if (options.format == ImageFormat::Jpeg) {
        bool accepted = false;
        options.jpegQuality
            = QInputDialog::getInt(this, tr("JPEG Quality"),
                                   tr("Quality (1–100). JPEG changes colours slightly and adds new ones; use PNG or\n"
                                      "TIFF when exact colours matter."),
                                   options.jpegQuality, 1, 100, 1, &accepted);
        if (!accepted || !guard)
            return;
    }
    rememberDirectory(path);
    m_tasks.exportImage(session->document().snapshot(), path, options, this, [this, path](const Status& status) {
        const QString name = QFileInfo(path).fileName();
        if (status)
            statusBar()->showMessage(tr("Exported %1").arg(name), 4000);
        else
            showError(tr("“%1” could not be exported.").arg(name), message(status.error()));
    });
}

// ------------------------------------------------------------- feature host

CanvasViewport* MainWindow::currentViewport()
{
    CanvasView* view = currentView();
    return view ? &view->viewport() : nullptr;
}

QList<DocumentSession*> MainWindow::sessions()
{
    QList<DocumentSession*> list;
    for (const Tab& tab : m_documents)
        list << tab.session;
    return list;
}

void MainWindow::onSessionChanged(QObject* context, std::function<void(DocumentSession*)> callback)
{
    callback(currentSession());
    connect(this, &MainWindow::currentSessionChanged, context, std::move(callback));
}

void MainWindow::onDocumentChanged(QObject* context,
                                   std::function<void(DocumentSession&, const DocumentChange&)> callback)
{
    // One connection at a time, moved along with the current document.
    const auto connection = std::make_shared<QMetaObject::Connection>();
    onSessionChanged(context, [context, connection, callback = std::move(callback)](DocumentSession* session) {
        QObject::disconnect(*connection);
        if (session) {
            *connection = QObject::connect(session, &DocumentSession::changed, context,
                                           [session, callback](const DocumentChange& change) { callback(*session, change); });
        }
    });
}

QAction* MainWindow::addAction(MenuId menuId, const QString& id, const QString& text, std::function<void()> handler,
                               const QList<QKeySequence>& shortcuts, const QString& icon, bool needsDocument)
{
    QAction* action = m_actions->add(id, text, shortcuts, icon);
    connect(action, &QAction::triggered, this, [handler = std::move(handler)] { handler(); });
    menu(menuId)->addAction(action);
    if (needsDocument) {
        action->setEnabled(false);
        m_documentActions << action;
    }
    return action;
}

QAction* MainWindow::addOperationAction(MenuId menuId, const std::string& id, const QList<QKeySequence>& shortcuts,
                                        const QString& icon)
{
    const Operation* operation = m_operations.registry().find(id);
    Q_ASSERT(operation);
    const QString text = engineText(operation->label) + (operation->parameters.empty() ? u""_s : u"…"_s);
    return addAction(menuId, QString::fromStdString(id), text, [this, id] { askAndRunOperation(id); }, shortcuts, icon,
                     true);
}

void MainWindow::askAndRunOperation(const std::string& id)
{
    const QPointer<DocumentSession> session = currentSession();
    const Operation* operation = m_operations.registry().find(id);
    if (!session || !operation)
        return;
    commitPendingInput(session);
    if (operation->unavailable) {
        if (const auto reason = operation->unavailable(session->document().state())) {
            showStatus(engineText(*reason));
            return;
        }
    }
    ParamSet values = defaultParameters(operation->parameters);
    if (const auto last = m_lastParameters.find(id); last != m_lastParameters.end())
        values = last->second;
    if (operation->suggest)
        operation->suggest(session->document().state(), values);
    if (!operation->parameters.empty()) {
        OperationDialog dialog(m_operations, *session, *operation, values, this);
        if (dialog.exec() != QDialog::Accepted || !session)
            return;
        values = dialog.values();
        m_lastParameters[id] = values;
    }
    if (session == currentSession())
        runOperation(id, values);
}

void MainWindow::runOperation(const std::string& id, const ParamSet& parameters)
{
    DocumentSession* session = currentSession();
    const Operation* operation = m_operations.registry().find(id);
    if (!session || !operation)
        return;
    commitPendingInput(session);
    m_operations.run(*session, id, parameters, [this, name = engineText(operation->label)](const Status& status) {
        if (status.ok())
            return;
        if (status.error().code == ErrorCode::Cancelled)
            showStatus(tr("%1 was cancelled.").arg(name));
        else
            showError(tr("“%1” did not work.").arg(name), message(status.error()));
    });
}

void MainWindow::showStatus(const QString& text) { statusBar()->showMessage(text, 4000); }

// ----------------------------------------------------------------- commands

void MainWindow::editCanvasSize()
{
    const QPointer<DocumentSession> session = currentSession();
    if (!session)
        return;
    commitPendingInput(session);
    CanvasSizeDialog dialog(session->document().size(), this);
    if (dialog.exec() == QDialog::Accepted && session)
        session->document().resizeCanvas(dialog.newSize(), dialog.contentOffset());
}

void MainWindow::editGrid()
{
    GridSettingsDialog dialog(m_editor.viewStyle(), this);
    if (dialog.exec() == QDialog::Accepted)
        m_editor.setViewStyle(dialog.style());
}

void MainWindow::editShortcuts()
{
    ShortcutDialog dialog(*m_actions, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    QSettings settings;
    m_actions->saveShortcuts(settings);
    m_actions->loadShortcuts(settings); // refreshes tool tips
}

void MainWindow::showAbout()
{
    const QString backend = currentView() ? currentView()->viewport().backendName() : tr("no open design");
    QMessageBox::about(this, tr("About LoomPixel"),
                       tr("<h3>LoomPixel %1</h3><p>Textile, carpet, rug and Jacquard design.</p>"
                          "<p>Qt %2<br>Canvas drawing: %3</p>")
                           .arg(QStringLiteral(LOOM_VERSION), QLatin1StringView(qVersion()), backend));
}

void MainWindow::changeBrushSize(int direction)
{
    BrushTip tip = m_editor.brushTip();
    tip.size += direction * std::max(1, tip.size / 10);
    m_editor.setBrushTip(tip);
}

// ------------------------------------------------------------ recent, state

void MainWindow::addRecentFile(const QString& path)
{
    QSettings settings;
    QStringList recent = settings.value(u"recentFiles"_s).toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    settings.setValue(u"recentFiles"_s, recent.mid(0, kMaxRecentFiles));
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu()
{
    m_recentMenu->clear();
    const QStringList recent = QSettings().value(u"recentFiles"_s).toStringList();
    for (const QString& path : recent) {
        QString label = QFileInfo(path).fileName();
        label.replace(u'&', u"&&"_s);
        QAction* action = m_recentMenu->addAction(label, this, [this, path] { openPaths({path}); });
        action->setToolTip(QDir::toNativeSeparators(path));
    }
    m_recentMenu->setToolTipsVisible(true);
    if (!recent.isEmpty()) {
        m_recentMenu->addSeparator();
        // Queued: the handler clears the menu that is still on screen.
        connect(m_recentMenu->addAction(tr("&Clear List")), &QAction::triggered, this,
                [this] {
                    QSettings().remove(u"recentFiles"_s);
                    rebuildRecentMenu();
                },
                Qt::QueuedConnection);
    }
    m_recentMenu->setEnabled(!recent.isEmpty());
}

QString MainWindow::lastDirectory() const
{
    const QString stored = QSettings().value(u"lastDirectory"_s).toString();
    return !stored.isEmpty() && QDir(stored).exists()
        ? stored
        : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

void MainWindow::rememberDirectory(const QString& path)
{
    QSettings().setValue(u"lastDirectory"_s, QFileInfo(path).absolutePath());
}

void MainWindow::onCurrentTabChanged()
{
    // Before the panels turn to the other design: what was typed belongs to the
    // previous one. Without the focus, the field then shows the new design's text.
    commitFocusedField(false);
    DocumentSession* session = currentSession();
    Q_EMIT currentSessionChanged(session);
    m_colorPanel->setSession(session);
    m_designPanel->setSession(session);
    if (CanvasViewport* viewport = currentViewport())
        viewport->activateTool();
    updateHover(std::nullopt);
    updateTitles();
    updateActions();
    updateViewStatus();
}

void MainWindow::updateActions()
{
    const DocumentSession* session = currentSession();
    for (QAction* entry : std::as_const(m_documentActions))
        entry->setEnabled(session != nullptr);
    const auto action = [this](const char* id) {
        return findChild<QAction*>(QLatin1StringView(id), Qt::FindDirectChildrenOnly);
    };
    for (const char* id : {"file.close", "file.save", "file.saveAs", "file.export", "view.zoomIn", "view.zoomOut",
                           "view.zoomFit", "view.zoom100", "image.canvasSize", "colors.addToPalette"})
        action(id)->setEnabled(session != nullptr);
    for (const char* id : {"window.next", "window.previous"})
        action(id)->setEnabled(m_documents.size() > 1);

    QAction* undo = action("edit.undo");
    QAction* redo = action("edit.redo");
    // By name, not canUndo(): that is false during a stroke, and a cancelled
    // stroke sends no history change that would enable the actions again.
    undo->setEnabled(session && !session->document().undoName().empty());
    redo->setEnabled(session && !session->document().redoName().empty());
    undo->setText(undo->isEnabled() ? tr("&Undo %1").arg(engineText(session->document().undoName()))
                                    : tr("&Undo"));
    redo->setText(redo->isEnabled() ? tr("&Redo %1").arg(engineText(session->document().redoName()))
                                    : tr("&Redo"));
}

void MainWindow::updateTitles()
{
    for (std::size_t i = 0; i < m_documents.size() && static_cast<int>(i) < m_tabs->count(); ++i) {
        const DocumentSession& session = *m_documents[i].session;
        QString label = session.displayName();
        label.replace(u'&', u"&&"_s);
        m_tabs->setTabText(static_cast<int>(i), session.document().isModified() ? label + u" •"_s : label);
        m_tabs->setTabToolTip(static_cast<int>(i), QDir::toNativeSeparators(session.filePath()));
    }
    const DocumentSession* session = currentSession();
    setWindowFilePath(session ? session->filePath() : QString());
    setWindowTitle(session ? session->displayName() + u"[*] – LoomPixel"_s : u"LoomPixel"_s);
    setWindowModified(session && session->document().isModified());
}

void MainWindow::updateViewStatus()
{
    CanvasView* view = currentView();
    if (!view) {
        for (QLabel* label : {m_statusCanvas, m_statusZoom, m_statusBackend})
            label->clear();
        return;
    }
    const ViewTransform& transform = view->viewport().view();
    const double percent = transform.zoom() * 100.0;
    m_statusZoom->setText(QLocale().toString(percent, 'f', percent < 10.0 ? 1 : 0) + u" %"_s);
    m_statusCanvas->setText(tr("%1 × %2 px").arg(transform.canvas().width).arg(transform.canvas().height));
    m_statusBackend->setText(view->viewport().backendName());
}

void MainWindow::updateHover(std::optional<Point> pixel)
{
    m_statusPosition->setText(pixel ? tr("X %1  Y %2").arg(pixel->x).arg(pixel->y) : QString());
}

void MainWindow::showError(const QString& title, const QString& text)
{
    auto* box = new QMessageBox(QMessageBox::Warning, u"LoomPixel"_s, title, QMessageBox::Ok, this);
    box->setInformativeText(text);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open(); // non-blocking: several files may fail one after another
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event)
{
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && (isProjectPath(url.toLocalFile()) || imageFormatFromPath(url.toLocalFile())))
            paths << url.toLocalFile();
    }
    if (paths.isEmpty()) {
        statusBar()->showMessage(tr("Only LoomPixel projects and images can be opened."), 4000);
        return;
    }
    event->acceptProposedAction();
    openPaths(paths);
}

} // namespace loom::ui
