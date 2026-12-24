#include "ui/features/PaletteLibraryPanel.h"

#include "colorways/PaletteFile.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/features/ColorwaySwatches.h"
#include "ui/features/PaletteLibraryEditor.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr std::size_t kMatches = 5;

QToolButton* newButton(const QString& text, const QString& hint = {})
{
    auto* button = new QToolButton;
    button->setText(text);
    button->setToolTip(hint);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return button;
}

} // namespace

PaletteLibraryPanel::PaletteLibraryPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_search(new QLineEdit)
    , m_list(new QListWidget)
    , m_edit(newButton(tr("Edit…"), tr("Change the name and the colours of the chosen palette")))
    , m_more(newButton(tr("More")))
    , m_swatches(new SwatchGrid)
    , m_details(new QLabel)
    , m_replace(newButton(tr("Load into Design"), tr("Replace the palette of the design. Its pixels do not change.")))
    , m_append(newButton(tr("Append"), tr("Add the colours that the palette of the design does not have yet")))
    , m_scope(new QComboBox)
    , m_closest(new QListWidget)
{
    m_search->setObjectName(u"paletteSearch"_s);
    m_search->setPlaceholderText(tr("Search names, codes and values"));
    m_search->setClearButtonEnabled(true);
    m_list->setObjectName(u"paletteList"_s);
    m_list->setIconSize({72, 16});
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_list->setMinimumHeight(60);
    m_details->setWordWrap(true);
    m_details->setTextFormat(Qt::PlainText);
    m_scope->setObjectName(u"closestScope"_s);
    m_scope->addItem(tr("in this palette"));
    m_scope->addItem(tr("in all colour books"));
    m_closest->setObjectName(u"closestColors"_s);
    m_closest->setIconSize({28, 16});
    m_closest->setMinimumHeight(50);
    m_closest->setToolTip(tr("Colours most similar to the drawing colour, with the CIEDE2000 difference. Click to draw with one."));

    auto* create = newButton(tr("New"));
    auto* createMenu = new QMenu(create);
    createMenu->addAction(tr("Palette…"), this, [this] { createPalette(false); });
    createMenu->addAction(tr("Colour Book…"), this, [this] { createPalette(true); });
    createMenu->addAction(tr("From the Design's Palette…"), this, &PaletteLibraryPanel::saveDesignPalette);
    create->setMenu(createMenu);
    create->setPopupMode(QToolButton::InstantPopup);
    auto* moreMenu = new QMenu(m_more);
    m_rename = moreMenu->addAction(tr("Rename"), this, [this] {
        if (QListWidgetItem* item = m_list->currentItem())
            m_list->editItem(item);
    });
    m_duplicate = moreMenu->addAction(tr("Duplicate"), this, &PaletteLibraryPanel::duplicateCurrent);
    m_remove = moreMenu->addAction(tr("Delete…"), this, &PaletteLibraryPanel::removeCurrent);
    moreMenu->addSeparator();
    moreMenu->addAction(tr("Import…"), this, &PaletteLibraryPanel::chooseAndImport);
    m_export = moreMenu->addAction(tr("Export…"), this, &PaletteLibraryPanel::chooseAndExport);
    m_more->setMenu(moreMenu);
    m_more->setPopupMode(QToolButton::InstantPopup);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setMinimumHeight(60);
    scroll->setWidget(m_swatches);
    auto* libraryRow = new QHBoxLayout;
    libraryRow->setSpacing(4);
    libraryRow->addWidget(create);
    libraryRow->addWidget(m_edit);
    libraryRow->addWidget(m_more);
    auto* designRow = new QHBoxLayout;
    designRow->setSpacing(4);
    designRow->addWidget(m_replace);
    designRow->addWidget(m_append);
    auto* closestRow = new QHBoxLayout;
    closestRow->addWidget(new QLabel(tr("Closest")));
    closestRow->addWidget(m_scope, 1);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    layout->addWidget(m_list, 2);
    layout->addLayout(libraryRow);
    layout->addWidget(m_details);
    layout->addWidget(scroll, 2);
    layout->addLayout(designRow);
    layout->addLayout(closestRow);
    layout->addWidget(m_closest, 1);

    m_searchDelay.setSingleShot(true);
    m_searchDelay.setInterval(150);
    connect(&m_searchDelay, &QTimer::timeout, this, [this] { reload(); });
    connect(m_search, &QLineEdit::textChanged, &m_searchDelay, qOverload<>(&QTimer::start));
    connect(m_list, &QListWidget::currentItemChanged, this, &PaletteLibraryPanel::showCurrent);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &PaletteLibraryPanel::editCurrent);
    // Applied later: renaming rebuilds the list, which is still in use here.
    connect(m_list, &QListWidget::itemChanged, this, [this](const QListWidgetItem* item) {
        QMetaObject::invokeMethod(
            this, [this, id = item->data(Qt::UserRole).toLongLong(), name = item->text()] { renamePalette(id, name); },
            Qt::QueuedConnection);
    });
    connect(m_edit, &QToolButton::clicked, this, &PaletteLibraryPanel::editCurrent);
    connect(m_replace, &QToolButton::clicked, this, &PaletteLibraryPanel::replaceDesignPalette);
    connect(m_append, &QToolButton::clicked, this, &PaletteLibraryPanel::appendToDesignPalette);
    connect(m_swatches, &SwatchGrid::activated, this, [this](std::size_t index) {
        if (m_current && index < m_current->colors.size())
            m_host.editor().setColor(m_current->colors[index].color);
    });
    connect(m_closest, &QListWidget::itemClicked, this, [this](const QListWidgetItem* item) {
        const auto row = static_cast<std::size_t>(m_closest->row(item));
        if (row < m_matches.size())
            m_host.editor().setColor(m_matches[row].color);
    });
    connect(m_scope, &QComboBox::currentIndexChanged, this, &PaletteLibraryPanel::updateClosest);
    connect(&host.editor(), &EditorState::colorChanged, this, &PaletteLibraryPanel::updateClosest);
    host.onSessionChanged(this, [this](DocumentSession*) { updateButtons(); });
}

PaletteLibrary* PaletteLibraryPanel::library()
{
    if (!m_library) {
        Result<PaletteLibrary> opened = PaletteLibrary::open();
        if (!opened) {
            m_details->setText(tr("The palette library could not be opened. %1").arg(engineText(opened.error().message)));
            return nullptr;
        }
        m_library.emplace(std::move(opened).value());
    }
    return &*m_library;
}

bool PaletteLibraryPanel::report(const Status& status)
{
    if (!status)
        m_host.showError(tr("The palette library could not be changed."), engineText(status.error().message));
    return status.ok();
}

// ------------------------------------------------------------- what is shown

void PaletteLibraryPanel::reload(std::optional<std::int64_t> wanted)
{
    if (!library())
        return;
    if (wanted)
        m_search->clear(); // otherwise a new palette might be filtered out
    m_searchDelay.stop();
    if (!wanted && m_current)
        wanted = m_current->id;
    const auto list = m_library->list(m_search->text());
    if (!list) {
        report(list.error());
        return;
    }
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        for (const PaletteLibrary::Summary& summary : list.value()) {
            auto* item = new QListWidgetItem(colorStrip(summary.firstColors, m_list->iconSize(), *this), summary.name, m_list);
            item->setData(Qt::UserRole, static_cast<qlonglong>(summary.id));
            item->setFlags(item->flags() | Qt::ItemIsEditable);
            item->setToolTip(summary.isBook ? tr("Colour book, %n colour(s)", nullptr, summary.colorCount)
                                            : tr("Palette, %n colour(s)", nullptr, summary.colorCount));
            if (wanted == summary.id)
                m_list->setCurrentItem(item);
        }
        if (!m_list->currentItem() && m_list->count() > 0)
            m_list->setCurrentRow(0);
    }
    m_books.clear();
    const auto all = m_library->list();
    if (all) {
        for (const PaletteLibrary::Summary& summary : all.value()) {
            if (!summary.isBook)
                continue;
            if (const auto book = m_library->load(summary.id))
                m_books.insert(m_books.end(), book.value().colors.begin(), book.value().colors.end());
        }
    }
    showCurrent();
}

void PaletteLibraryPanel::showCurrent()
{
    m_current.reset();
    if (const QListWidgetItem* item = m_list->currentItem(); item && library()) {
        auto loaded = m_library->load(item->data(Qt::UserRole).toLongLong());
        if (loaded)
            m_current = std::move(loaded).value();
        else
            report(loaded.error());
    }
    m_swatches->setCurrent({});
    m_swatches->setPalette(m_current ? toDesignPalette(*m_current) : Palette{});
    if (m_current)
        m_details->setText(QString::fromStdString(m_current->notes).left(400));
    else
        m_details->setText(m_search->text().trimmed().isEmpty() ? tr("The library is empty. Make a palette or import one.")
                                                                : tr("Nothing found."));
    m_details->setVisible(!m_details->text().isEmpty());
    updateButtons();
    updateClosest();
}

void PaletteLibraryPanel::updateButtons()
{
    const bool chosen = m_current.has_value();
    m_edit->setEnabled(chosen);
    for (QAction* action : {m_rename, m_duplicate, m_remove})
        action->setEnabled(chosen);
    const bool hasColors = chosen && !m_current->colors.empty();
    m_export->setEnabled(hasColors);
    m_replace->setEnabled(hasColors && m_host.currentSession());
    m_append->setEnabled(hasColors && m_host.currentSession());
}

void PaletteLibraryPanel::updateClosest()
{
    static const std::vector<LibraryColor> nothing;
    const std::vector<LibraryColor>& colors
        = m_scope->currentIndex() == 1 ? m_books : m_current ? m_current->colors : nothing;
    m_closest->clear();
    m_matches.clear();
    for (const ColorMatch& match : closestColors(colors, m_host.editor().color(), kMatches)) {
        const LibraryColor& color = colors[match.index];
        m_matches.push_back(color);
        auto* item = new QListWidgetItem(
            colorIcon(color.color, *this),
            tr("%1  (ΔE %2)").arg(QString::fromStdString(displayName(color)), locale().toString(match.difference, 'f', 1)),
            m_closest);
        QStringList hints{QString::fromStdString(toHex(color.color))};
        for (const std::string& text : {color.supplier, color.notes}) {
            if (!text.empty())
                hints << QString::fromStdString(text).toHtmlEscaped();
        }
        item->setToolTip(hints.join(u"<br>"_s));
    }
}

// ------------------------------------------------------- library maintenance

void PaletteLibraryPanel::createPalette(bool isBook)
{
    if (!library())
        return;
    LibraryPalette palette;
    palette.isBook = isBook;
    palette.name = (isBook ? tr("New Colour Book") : tr("New Palette")).toStdString();
    PaletteLibraryEditor editor(palette, m_host.editor().color(), window());
    if (editor.exec() != QDialog::Accepted)
        return;
    const auto id = m_library->add(editor.result());
    if (report(id ? okStatus() : Status(id.error())))
        reload(id.value());
}

void PaletteLibraryPanel::editCurrent()
{
    if (!m_current || !library())
        return;
    PaletteLibraryEditor editor(*m_current, m_host.editor().color(), window());
    // Repeated until it works, so that a name which is taken loses no work.
    while (editor.exec() == QDialog::Accepted) {
        const Status status = m_library->update(editor.result());
        if (status) {
            reload();
            return;
        }
        QMessageBox::warning(window(), tr("Edit Palette"), engineText(status.error().message));
    }
}

void PaletteLibraryPanel::renamePalette(std::int64_t id, const QString& name)
{
    if (!library())
        return;
    if (name.trimmed().isEmpty()) {
        reload();
        return;
    }
    report(m_library->rename(id, name));
    reload();
}

void PaletteLibraryPanel::duplicateCurrent()
{
    if (!m_current || !library())
        return;
    const auto id = m_library->duplicate(m_current->id);
    if (report(id ? okStatus() : Status(id.error())))
        reload(id.value());
}

void PaletteLibraryPanel::removeCurrent()
{
    if (!m_current || !library())
        return;
    const std::int64_t id = m_current->id;
    if (QMessageBox::question(window(), tr("Delete Palette"),
                              tr("Delete “%1” from the library? This cannot be undone. Designs that use its colours do not change.")
                                  .arg(QString::fromStdString(m_current->name)))
        != QMessageBox::Yes)
        return;
    report(m_library->remove(id));
    reload();
}

// ----------------------------------------------------------------- the design

void PaletteLibraryPanel::saveDesignPalette()
{
    const QPointer<DocumentSession> session = m_host.currentSession();
    if (!session || !library())
        return;
    LibraryPalette palette = toLibraryPalette(session->document().state().palette);
    if (palette.colors.empty()) {
        m_host.showStatus(tr("The palette of the design has no colours."));
        return;
    }
    if (palette.colors.size() > kMaxLibraryColors) {
        m_host.showStatus(tr("A palette in the library can have up to %1 colours.").arg(kMaxLibraryColors));
        return;
    }
    bool accepted = false;
    const QString name = QInputDialog::getText(window(), tr("Save Palette to Library"), tr("Name in the library:"),
                                               QLineEdit::Normal, QString::fromStdString(palette.name), &accepted)
                             .trimmed();
    if (!accepted)
        return;
    palette.name = name.toStdString();

    const auto all = m_library->list();
    if (!all) {
        report(all.error());
        return;
    }
    const auto same = std::find_if(all.value().begin(), all.value().end(),
                                   [&name](const PaletteLibrary::Summary& s) { return s.name == name; });
    if (same != all.value().end()) {
        QMessageBox box(QMessageBox::Question, tr("Save Palette to Library"),
                        tr("The library already has a palette called “%1”.").arg(name), QMessageBox::Cancel, window());
        if (same->isBook)
            box.setInformativeText(tr("It is a colour book. Replacing it deletes its codes, suppliers and notes."));
        QPushButton* replace = box.addButton(tr("Replace"), QMessageBox::DestructiveRole);
        const QPushButton* keep = box.addButton(tr("Keep Both"), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() == replace) {
            palette.id = same->id;
            if (report(m_library->update(palette)))
                reload(palette.id);
            return;
        }
        if (box.clickedButton() != keep)
            return;
    }
    const auto id = m_library->add(palette);
    if (report(id ? okStatus() : Status(id.error()))) {
        reload(id.value());
        m_host.showStatus(tr("The palette was saved to the library."));
    }
}

void PaletteLibraryPanel::loadIntoDesign(bool append)
{
    DocumentSession* session = m_host.currentSession();
    if (!session)
        return;
    if (!m_library)
        reload(); // the panel has not been visible yet
    if (!m_current || m_current->colors.empty()) {
        m_host.showStatus(tr("Choose a palette with colours in the library first."));
        return;
    }
    session->prepareForEdit();
    Palette palette = toDesignPalette(*m_current);
    if (append)
        palette = appended(session->document().state().palette, palette);
    if (!session->document().setPalette(std::move(palette), append ? "Append Palette" : "Load Palette"))
        m_host.showStatus(tr("The palette of the design has these colours already."));
}

void PaletteLibraryPanel::replaceDesignPalette() { loadIntoDesign(false); }
void PaletteLibraryPanel::appendToDesignPalette() { loadIntoDesign(true); }

// ---------------------------------------------------------------------- files

void PaletteLibraryPanel::chooseAndImport()
{
    const QStringList paths = QFileDialog::getOpenFileNames(
        window(), tr("Import Palettes"), m_host.lastDirectory(),
        tr("Palettes (*.gpl *.ase *.act *.csv *.json)") + u";;"_s + tr("All files (*)"));
    if (paths.isEmpty())
        return;
    m_host.rememberDirectory(paths.front());
    importFiles(paths);
}

void PaletteLibraryPanel::importFiles(const QStringList& paths)
{
    for (const QString& path : paths) {
        const auto read = std::make_shared<LibraryPalette>();
        const QString file = QFileInfo(path).fileName();
        m_host.fileTasks().runTask(
            tr("Importing %1").arg(file), this,
            [path, read]() -> Status {
                Result<LibraryPalette> palette = readPaletteFile(path);
                if (!palette)
                    return palette.error();
                *read = std::move(palette).value();
                return okStatus();
            },
            [this, read, file](const Status& status) {
                if (!status) {
                    m_host.showError(tr("“%1” could not be imported.").arg(file), engineText(status.error().message));
                    return;
                }
                if (!library())
                    return;
                const auto id = m_library->add(*read);
                if (!report(id ? okStatus() : Status(id.error())))
                    return;
                reload(id.value());
                m_host.showStatus(tr("Imported %n colour(s) from “%1”.", nullptr, static_cast<int>(read->colors.size())).arg(file));
            });
    }
}

void PaletteLibraryPanel::chooseAndExport()
{
    if (!m_library)
        reload();
    if (!m_current || m_current->colors.empty()) {
        m_host.showStatus(tr("Choose a palette with colours in the library first."));
        return;
    }
    const QStringList filters{tr("LoomPixel palette (*.json)"), tr("GIMP palette (*.gpl)"),
                              tr("Adobe Swatch Exchange (*.ase)"), tr("Adobe colour table (*.act)"),
                              tr("Table with commas (*.csv)")};
    const QStringList suffixes{u".json"_s, u".gpl"_s, u".ase"_s, u".act"_s, u".csv"_s};
    QString name = QString::fromStdString(m_current->name);
    for (QChar& c : name) {
        if (u"<>:\"/\\|?*"_s.contains(c) || c.category() == QChar::Other_Control)
            c = u'_';
    }
    QString selected;
    QString path = QFileDialog::getSaveFileName(window(), tr("Export Palette"),
                                                QDir(m_host.lastDirectory()).filePath(name + suffixes.front()),
                                                filters.join(u";;"_s), &selected);
    if (path.isEmpty())
        return;
    if (!paletteFormatFromPath(path)) {
        path += suffixes[std::max<qsizetype>(0, filters.indexOf(selected))];
        if (QFileInfo::exists(path)
            && QMessageBox::question(window(), tr("Export Palette"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    m_host.rememberDirectory(path);
    exportTo(path);
}

void PaletteLibraryPanel::exportTo(const QString& path)
{
    const auto format = paletteFormatFromPath(path);
    if (!m_current || !format)
        return;
    const QString file = QFileInfo(path).fileName();
    m_host.fileTasks().runTask(
        tr("Exporting %1").arg(file), this,
        [palette = *m_current, path, format] { return writePaletteFile(palette, path, *format); },
        [this, file, loss = lossOnExport(*m_current, *format)](const Status& status) {
            if (!status)
                m_host.showError(tr("“%1” could not be exported.").arg(file), engineText(status.error().message));
            else
                m_host.showStatus(tr("Exported %1").arg(file) + (loss.empty() ? QString() : u". "_s + engineText(loss)));
        });
}

} // namespace loom::ui
