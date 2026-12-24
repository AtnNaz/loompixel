#include "ui/features/ColorwayPanel.h"

#include "colorways/PaletteLibrary.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/features/ColorwayCompare.h"
#include "ui/features/ColorwayDialogs.h"
#include "ui/features/ColorwayPreview.h"
#include "ui/features/ColorwaySwatches.h"

#include <QColorDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// The colourway last chosen in a document, kept with its session.
constexpr const char* kCurrentProperty = "loomCurrentColorway";
constexpr std::size_t kMaxColorways = 500;

QToolButton* newButton(const QString& text, const QString& hint)
{
    auto* button = new QToolButton;
    button->setText(text);
    button->setToolTip(hint);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return button;
}

} // namespace

ColorwayPanel::ColorwayPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_preview(new ColorwayPreview(this))
    , m_list(new QListWidget)
    , m_colors(new QTreeWidget)
    , m_notes(new QLabel)
    , m_create(newButton(tr("New"), tr("Make a new colourway. The design itself does not change.")))
    , m_duplicate(newButton(tr("Duplicate"), tr("Copy the chosen colourway")))
    , m_remove(newButton(tr("Delete"), tr("Delete the chosen colourway")))
    , m_editNotes(newButton(tr("Notes…"), tr("Write notes about this colourway")))
    , m_editColor(newButton(tr("Edit…"), tr("Choose the new colour for the marked row")))
    , m_useDrawing(newButton(tr("Use Drawing Colour"), tr("Give the marked rows the current drawing colour")))
    , m_reset(newButton(tr("Reset"), tr("Give the marked rows back the colour of the design")))
    , m_addColor(newButton(tr("Add Colour"), tr("Add the current drawing colour to the colours that this colourway changes")))
    , m_removeColor(newButton(tr("Remove Colour"), tr("Take the marked rows out. Their colours then stay as in the design.")))
    , m_show(newButton(tr("Show on Canvas"), tr("Show the design in these colours without changing it")))
    , m_compareButton(newButton(tr("Compare…"), tr("Show several colourways side by side")))
    , m_apply(newButton(tr("Apply…"), tr("Recolour the design. This changes its pixels and can be undone.")))
    , m_exportRow(new QWidget)
    , m_exportProgress(new QProgressBar)
{
    m_list->setObjectName(u"colorwayList"_s);
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::DoubleClicked);
    m_list->setIconSize({72, 16});
    m_list->setMinimumHeight(60);
    m_colors->setObjectName(u"colorwayColors"_s);
    m_colors->setHeaderLabels({tr("Design"), tr("Colourway")});
    m_colors->setRootIsDecorated(false);
    m_colors->setUniformRowHeights(true);
    m_colors->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_colors->setIconSize({28, 16});
    m_colors->setMinimumHeight(80);
    m_colors->header()->setSectionResizeMode(QHeaderView::Stretch);
    m_colors->setToolTip(tr("Double-click the right side to change a colour, the left side to draw with it."));
    m_notes->setWordWrap(true);
    m_notes->setTextFormat(Qt::PlainText);
    m_show->setCheckable(true);
    m_show->setObjectName(u"colorwayShow"_s);

    auto* createMenu = new QMenu(m_create);
    createMenu->addAction(tr("From the Colours of the Design"), this, &ColorwayPanel::createFromDesign);
    createMenu->addAction(tr("From the Current Palette"), this, &ColorwayPanel::createFromPalette);
    createMenu->addAction(tr("Generate Several…"), this, &ColorwayPanel::generate);
    m_create->setMenu(createMenu);
    m_create->setPopupMode(QToolButton::InstantPopup);

    auto* cancelExport = new QPushButton(tr("Cancel"));
    auto* exportLayout = new QHBoxLayout(m_exportRow);
    exportLayout->setContentsMargins(0, 0, 0, 0);
    exportLayout->addWidget(new QLabel(tr("Exporting")));
    exportLayout->addWidget(m_exportProgress, 1);
    exportLayout->addWidget(cancelExport);
    m_exportRow->hide();

    const auto row = [](std::initializer_list<QToolButton*> buttons) {
        auto* layout = new QHBoxLayout;
        layout->setSpacing(4);
        for (QToolButton* button : buttons)
            layout->addWidget(button);
        return layout;
    };
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(row({m_create, m_duplicate, m_remove, m_editNotes}));
    layout->addWidget(m_list, 1);
    layout->addWidget(m_notes);
    layout->addWidget(m_colors, 2);
    layout->addLayout(row({m_editColor, m_useDrawing, m_reset}));
    layout->addLayout(row({m_addColor, m_removeColor}));
    layout->addLayout(row({m_show, m_compareButton, m_apply}));
    layout->addWidget(m_exportRow);

    connect(m_duplicate, &QToolButton::clicked, this, &ColorwayPanel::duplicateCurrent);
    connect(m_remove, &QToolButton::clicked, this, &ColorwayPanel::removeCurrent);
    connect(m_editNotes, &QToolButton::clicked, this, &ColorwayPanel::editNotes);
    connect(m_editColor, &QToolButton::clicked, this, [this] {
        if (const auto rows = selectedColors(); !rows.empty())
            editColor(rows.front());
    });
    connect(m_useDrawing, &QToolButton::clicked, this, &ColorwayPanel::useDrawingColor);
    connect(m_reset, &QToolButton::clicked, this, &ColorwayPanel::resetColors);
    connect(m_addColor, &QToolButton::clicked, this, &ColorwayPanel::addDrawingColor);
    connect(m_removeColor, &QToolButton::clicked, this, &ColorwayPanel::removeColors);
    connect(m_show, &QToolButton::clicked, this, &ColorwayPanel::setPreviewed);
    connect(m_compareButton, &QToolButton::clicked, this, &ColorwayPanel::compare);
    connect(m_apply, &QToolButton::clicked, this, &ColorwayPanel::applyToDesign);
    connect(cancelExport, &QPushButton::clicked, this, [this] {
        if (m_exportCancelled)
            *m_exportCancelled = true;
    });
    connect(m_list, &QListWidget::currentItemChanged, this, [this](const QListWidgetItem* item) {
        if (!m_session || !item)
            return;
        const auto id = item->data(Qt::UserRole).toULongLong();
        m_session->setProperty(kCurrentProperty, id);
        refreshColors();
        // The canvas follows the list, so one can step through the colourways.
        if (isPreviewed())
            m_preview->show(*m_session, *m_host.currentViewport(), id);
    });
    // Applied later: the change rebuilds the list, which is still in use here.
    connect(m_list, &QListWidget::itemChanged, this, [this](const QListWidgetItem* item) {
        QMetaObject::invokeMethod(
            this, [this, id = item->data(Qt::UserRole).toULongLong(), name = item->text()] { rename(id, name); },
            Qt::QueuedConnection);
    });
    connect(m_colors, &QTreeWidget::itemSelectionChanged, this, &ColorwayPanel::updateButtons);
    connect(m_colors, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        const auto index = static_cast<std::size_t>(m_colors->indexOfTopLevelItem(item));
        const Colorway* colorway = current();
        if (!colorway || index >= colorway->mappings.size())
            return;
        if (column == 0)
            m_host.editor().setColor(colorway->mappings[index].from);
        else
            editColor(index);
    });
    connect(m_preview, &ColorwayPreview::changed, this, [this](const QString& reason) {
        if (!reason.isEmpty())
            m_host.showStatus(reason);
        updateButtons();
        Q_EMIT previewChanged(isPreviewed());
    });
    host.onSessionChanged(this, [this](DocumentSession* session) { setSession(session); });
    host.onDocumentChanged(this, [this](DocumentSession&, const DocumentChange& documentChange) {
        if (documentChange.colorways)
            refresh();
    });
}

ColorwayPanel::~ColorwayPanel()
{
    if (m_exportCancelled)
        *m_exportCancelled = true;
}

// ------------------------------------------------------------- what is shown

void ColorwayPanel::setSession(DocumentSession* session)
{
    m_session = session;
    refresh();
    Q_EMIT previewChanged(isPreviewed());
}

const Colorway* ColorwayPanel::current() const
{
    const QListWidgetItem* item = m_list->currentItem();
    return m_session && item ? findColorway(m_session->document().state(), item->data(Qt::UserRole).toULongLong()) : nullptr;
}

void ColorwayPanel::refresh()
{
    {
        const QSignalBlocker blocker(m_list);
        const int previousRow = m_list->currentRow();
        m_list->clear();
        const qulonglong wanted = m_session ? m_session->property(kCurrentProperty).toULongLong() : 0;
        if (m_session) {
            for (const Colorway& colorway : m_session->document().state().colorways) {
                std::vector<Rgba8> colors;
                for (const ColorMapping& mapping : colorway.mappings)
                    colors.push_back(mapping.to);
                auto* item = new QListWidgetItem(colorStrip(colors, m_list->iconSize(), *this),
                                                 QString::fromStdString(colorway.name), m_list);
                item->setData(Qt::UserRole, static_cast<qulonglong>(colorway.id));
                item->setToolTip(QString::fromStdString(colorway.notes).toHtmlEscaped());
                item->setFlags(item->flags() | Qt::ItemIsEditable);
                if (colorway.id == wanted)
                    m_list->setCurrentItem(item);
            }
        }
        if (!m_list->currentItem() && m_list->count() > 0) {
            m_list->setCurrentRow(std::clamp(previousRow, 0, m_list->count() - 1));
            m_session->setProperty(kCurrentProperty, m_list->currentItem()->data(Qt::UserRole));
        }
    }
    refreshColors();
    // The canvas shows what is chosen in the list, also after undo or deleting.
    if (const Colorway* colorway = current(); colorway && isPreviewed() && m_host.currentViewport())
        m_preview->show(*m_session, *m_host.currentViewport(), colorway->id);
}

void ColorwayPanel::refreshColors()
{
    const Colorway* colorway = current();
    const std::vector<std::size_t> selected = selectedColors();
    {
        const QSignalBlocker blocker(m_colors);
        m_colors->clear();
        QList<QTreeWidgetItem*> items;
        if (colorway) {
            const Palette& palette = m_session->document().state().palette;
            for (const ColorMapping& mapping : colorway->mappings) {
                auto* item = new QTreeWidgetItem(
                    {QString::fromStdString(toHex(mapping.from)), QString::fromStdString(toHex(mapping.to))});
                for (const auto& [column, color] : {std::pair(0, mapping.from), std::pair(1, mapping.to)}) {
                    item->setIcon(column, colorIcon(color, *this));
                    if (const auto entry = palette.indexOf(color))
                        item->setToolTip(column, QString::fromStdString(palette.entries[*entry].name).toHtmlEscaped());
                }
                items << item;
            }
        }
        m_colors->addTopLevelItems(items);
        for (const std::size_t index : selected) {
            if (index < static_cast<std::size_t>(items.size()))
                items[static_cast<qsizetype>(index)]->setSelected(true);
        }
    }
    m_notes->setText(colorway ? QString::fromStdString(colorway->notes).left(400) : QString());
    m_notes->setVisible(colorway && !colorway->notes.empty());
    updateButtons();
}

void ColorwayPanel::updateButtons()
{
    const bool chosen = current() != nullptr;
    const bool marked = chosen && !m_colors->selectedItems().isEmpty();
    m_create->setEnabled(m_session);
    for (QToolButton* button : {m_duplicate, m_remove, m_editNotes, m_addColor, m_show, m_compareButton, m_apply})
        button->setEnabled(chosen);
    for (QToolButton* button : {m_editColor, m_useDrawing, m_reset, m_removeColor})
        button->setEnabled(marked);
    m_show->setChecked(isPreviewed());
}

void ColorwayPanel::select(std::uint64_t id)
{
    for (int row = 0; row < m_list->count(); ++row) {
        if (m_list->item(row)->data(Qt::UserRole).toULongLong() == id)
            m_list->setCurrentRow(row);
    }
}

std::vector<std::size_t> ColorwayPanel::selectedColors() const
{
    std::vector<std::size_t> rows;
    const QList<QTreeWidgetItem*> items = m_colors->selectedItems();
    for (QTreeWidgetItem* item : items)
        rows.push_back(static_cast<std::size_t>(m_colors->indexOfTopLevelItem(item)));
    std::sort(rows.begin(), rows.end());
    return rows;
}

// ------------------------------------------------------------------- editing

bool ColorwayPanel::change(const std::string& undoName, const std::function<void(DocumentState&)>& edit)
{
    if (!m_session)
        return false;
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    DocumentState next = m_session->document().snapshot();
    edit(next);
    return m_session->document().apply(std::move(next), undoName);
}

void ColorwayPanel::changeMappings(const std::string& undoName,
                                   const std::function<void(std::vector<ColorMapping>&)>& edit)
{
    const Colorway* colorway = current();
    if (!colorway)
        return;
    change(undoName, [&edit, id = colorway->id](DocumentState& state) {
        for (Colorway& candidate : state.colorways) {
            if (candidate.id == id)
                edit(candidate.mappings);
        }
    });
}

void ColorwayPanel::add(Colorway colorway, const std::string& undoName)
{
    if (!m_session)
        return;
    const DocumentState& state = m_session->document().state();
    if (state.colorways.size() >= kMaxColorways) {
        m_host.showStatus(tr("A design can have up to %1 colourways.").arg(kMaxColorways));
        return;
    }
    const std::uint64_t id = colorway.id = nextColorwayId(state);
    colorway.name = freeColorwayName(state, colorway.name);
    m_session->setProperty(kCurrentProperty, static_cast<qulonglong>(id));
    change(undoName, [&](DocumentState& next) { next.colorways.push_back(std::move(colorway)); });
    select(id);
}

void ColorwayPanel::createFromPalette()
{
    if (!m_session)
        return;
    std::vector<Rgba8> colors;
    for (const PaletteEntry& entry : m_session->document().state().palette.entries)
        colors.push_back(entry.color);
    Colorway colorway = unchangedColorway(colors, tr("Colourway").toStdString());
    if (colorway.mappings.empty()) {
        m_host.showStatus(tr("The palette has no colours."));
        return;
    }
    add(std::move(colorway), "New Colourway");
}

void ColorwayPanel::withDesignColors(std::function<void(const std::vector<Rgba8>&)> use)
{
    if (!m_session)
        return;
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    const auto found = std::make_shared<DesignColors>();
    m_host.fileTasks().runTask(
        tr("Counting colours"), this,
        [found, state = m_session->document().snapshot()]() -> Status {
            Result<DesignColors> result = designColors(state);
            if (!result)
                return result.error();
            *found = std::move(result).value();
            return okStatus();
        },
        [this, found, session = m_session, use = std::move(use)](const Status& counted) {
            if (!session || session != m_session)
                return; // another design is in front now
            if (!counted) {
                m_host.showError(tr("The colours of the design could not be listed."), engineText(counted.error().message));
                return;
            }
            if (found->colors.empty()) {
                m_host.showStatus(tr("The design has no colours yet."));
                return;
            }
            if (found->distinct > found->colors.size()) {
                m_host.showStatus(tr("The design has %L1 colours. Only the %L2 most used are listed; the others stay as they are.")
                                      .arg(found->distinct)
                                      .arg(found->colors.size()));
            }
            std::vector<Rgba8> colors;
            for (const DesignColor& entry : found->colors)
                colors.push_back(entry.color);
            use(colors);
        });
}

void ColorwayPanel::createFromDesign()
{
    withDesignColors([this](const std::vector<Rgba8>& colors) {
        add(unchangedColorway(colors, tr("Colourway").toStdString()), "New Colourway");
    });
}

void ColorwayPanel::generate()
{
    if (const Colorway* colorway = current()) {
        askAndGenerate(colorway->mappings, tr("the colourway “%1”").arg(QString::fromStdString(colorway->name)));
        return;
    }
    withDesignColors([this](const std::vector<Rgba8>& colors) {
        askAndGenerate(unchangedColorway(colors, {}).mappings, tr("the colours of the design"));
    });
}

void ColorwayPanel::askAndGenerate(const std::vector<ColorMapping>& base, const QString& baseName)
{
    const QPointer<DocumentSession> session = m_session; // the dialog lets other events run
    std::vector<Palette> palettes;
    if (const Palette& own = session->document().state().palette; !own.entries.empty()) {
        palettes.push_back(own);
        palettes.back().name = tr("Palette of this design").toStdString();
    }
    // Without a readable library the design's own palette is still there.
    if (const Result<PaletteLibrary> library = PaletteLibrary::open()) {
        if (const auto list = library.value().list()) {
            for (const PaletteLibrary::Summary& summary : list.value()) {
                const auto palette = summary.colorCount > 0 ? library.value().load(summary.id)
                                                            : Result<LibraryPalette>(Error{});
                if (palette)
                    palettes.push_back(toDesignPalette(palette.value()));
            }
        }
    }
    ColorwayGenerateDialog dialog(base, baseName, std::move(palettes), window());
    if (dialog.exec() != QDialog::Accepted || !session || session != m_session)
        return;
    const auto& results = dialog.results();
    const DocumentState& state = session->document().state();
    if (state.colorways.size() + results.size() > kMaxColorways) {
        m_host.showStatus(tr("A design can have up to %1 colourways.").arg(kMaxColorways));
        return;
    }
    const std::uint64_t firstId = nextColorwayId(state);
    session->setProperty(kCurrentProperty, static_cast<qulonglong>(firstId));
    change("Generate Colourways", [&](DocumentState& next) {
        for (const std::vector<ColorMapping>& mappings : results) {
            const std::uint64_t id = nextColorwayId(next);
            next.colorways.push_back({id, freeColorwayName(next, tr("Colourway").toStdString()), {}, mappings});
        }
    });
    select(firstId);
}

void ColorwayPanel::duplicateCurrent()
{
    if (const Colorway* colorway = current())
        add(*colorway, "Duplicate Colourway");
}

void ColorwayPanel::removeCurrent()
{
    if (const Colorway* colorway = current()) {
        change("Delete Colourway", [id = colorway->id](DocumentState& state) {
            std::erase_if(state.colorways, [id](const Colorway& c) { return c.id == id; });
        });
    }
}

void ColorwayPanel::rename(std::uint64_t id, const QString& name)
{
    const std::string wanted = name.simplified().toStdString();
    const Colorway* colorway = m_session ? findColorway(m_session->document().state(), id) : nullptr;
    if (!colorway)
        return;
    const bool changed = !wanted.empty() && wanted != colorway->name
        && change("Rename Colourway", [&](DocumentState& state) {
               for (Colorway& candidate : state.colorways) {
                   if (candidate.id == id)
                       candidate.name = wanted;
               }
           });
    if (!changed)
        refresh(); // shows the old name again
}

void ColorwayPanel::editNotes()
{
    const Colorway* colorway = current();
    if (!colorway)
        return;
    const QPointer<DocumentSession> session = m_session;
    const std::uint64_t id = colorway->id;
    bool accepted = false;
    const QString text = QInputDialog::getMultiLineText(window(), tr("Colourway Notes"),
                                                        tr("Notes about “%1”:").arg(QString::fromStdString(colorway->name)),
                                                        QString::fromStdString(colorway->notes), &accepted);
    if (!accepted || !session || session != m_session)
        return;
    change("Edit Colourway Notes", [&](DocumentState& state) {
        for (Colorway& candidate : state.colorways) {
            if (candidate.id == id)
                candidate.notes = text.trimmed().toStdString();
        }
    });
}

void ColorwayPanel::editColor(std::size_t index)
{
    const Colorway* colorway = current();
    if (!colorway || index >= colorway->mappings.size())
        return;
    const QPointer<DocumentSession> session = m_session;
    const std::uint64_t id = colorway->id;
    const ColorMapping before = colorway->mappings[index];
    const Palette& palette = session->document().state().palette;
    for (int i = 0; i < QColorDialog::customCount() && i < static_cast<int>(palette.entries.size()); ++i)
        QColorDialog::setCustomColor(i, toQColor(palette.entries[static_cast<std::size_t>(i)].color));
    const QColor chosen = QColorDialog::getColor(toQColor(before.to), window(), tr("Colour in the Colourway"),
                                                 QColorDialog::ShowAlphaChannel);
    colorway = session ? current() : nullptr; // the dialog lets other events run
    if (!chosen.isValid() || !colorway || colorway->id != id || index >= colorway->mappings.size()
        || colorway->mappings[index] != before)
        return;
    changeMappings("Change Colourway Colour", [&](std::vector<ColorMapping>& mappings) {
        mappings[index].to = fromQColor(chosen);
    });
}

void ColorwayPanel::useDrawingColor()
{
    changeMappings("Change Colourway Colour",
                   [rows = selectedColors(), color = m_host.editor().color()](std::vector<ColorMapping>& mappings) {
                       for (const std::size_t row : rows)
                           mappings[row].to = color;
                   });
}

void ColorwayPanel::resetColors()
{
    changeMappings("Reset Colourway Colours", [rows = selectedColors()](std::vector<ColorMapping>& mappings) {
        for (const std::size_t row : rows)
            mappings[row].to = mappings[row].from;
    });
}

void ColorwayPanel::addDrawingColor()
{
    const Colorway* colorway = current();
    if (!colorway)
        return;
    const Rgba8 color = m_host.editor().color();
    const bool listed = std::any_of(colorway->mappings.begin(), colorway->mappings.end(),
                                    [color](const ColorMapping& m) { return m.from == color; });
    if (color.a == 0 || listed) {
        m_host.showStatus(listed ? tr("This colour is in the list already.") : tr("The drawing colour is transparent."));
        return;
    }
    if (colorway->mappings.size() >= kMaxColorwayColors) {
        m_host.showStatus(tr("A colourway can change up to %1 colours.").arg(kMaxColorwayColors));
        return;
    }
    changeMappings("Add Colourway Colour",
                   [color](std::vector<ColorMapping>& mappings) { mappings.push_back({color, color}); });
}

void ColorwayPanel::removeColors()
{
    changeMappings("Remove Colourway Colour", [rows = selectedColors()](std::vector<ColorMapping>& mappings) {
        for (auto row = rows.rbegin(); row != rows.rend(); ++row)
            mappings.erase(mappings.begin() + static_cast<std::ptrdiff_t>(*row));
    });
}

// ------------------------------------------------------------------- results

bool ColorwayPanel::isPreviewed() const { return m_session && m_preview->shownFor(m_session).has_value(); }

void ColorwayPanel::setPreviewed(bool on)
{
    const Colorway* colorway = current();
    CanvasViewport* viewport = m_host.currentViewport();
    if (!on) {
        m_preview->end();
    } else if (colorway && viewport) {
        viewport->finishInteraction();
        m_preview->show(*m_session, *viewport, colorway->id);
    } else {
        m_host.showStatus(tr("Create a colourway first."));
    }
    updateButtons();
    Q_EMIT previewChanged(isPreviewed()); // the menu entry may have toggled itself
}

void ColorwayPanel::applyToDesign()
{
    const Colorway* colorway = current();
    if (!colorway) {
        m_host.showStatus(tr("Create a colourway first."));
        return;
    }
    if (ColorMap(colorway->mappings).isIdentity()) {
        m_host.showStatus(tr("This colourway does not change any colour yet."));
        return;
    }
    if (colorway->mappings.size() > kMaxColorwayColors) {
        m_host.showStatus(tr("A colourway can change up to %1 colours.").arg(kMaxColorwayColors));
        return;
    }
    const DocumentState& state = m_session->document().state();
    ParamSet parameters = colorwayParameters(*colorway, false);
    if (std::any_of(state.layers.begin(), state.layers.end(), [&](const Layer& layer) { return state.isLocked(layer); })) {
        const QPointer<DocumentSession> session = m_session;
        const auto answer = QMessageBox::question(window(), tr("Apply Colourway"),
                                                  tr("Some layers are locked. Recolour them, too?"),
                                                  QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel || !session || session != m_session)
            return;
        parameters.set("includeLocked", ParamValue(answer == QMessageBox::Yes));
    }
    m_host.runOperation("colorway.apply", parameters);
}

void ColorwayPanel::compare()
{
    if (!m_session)
        return;
    if (m_compare && m_compare->session() == m_session) {
        m_compare->show();
        m_compare->raise();
        m_compare->activateWindow();
        return;
    }
    if (m_compare)
        m_compare->close();
    m_compare = new ColorwayCompareWindow(*m_session, m_host.window());
    m_compare->show();
}

void ColorwayPanel::exportPictures()
{
    if (!m_session)
        return;
    if (m_exportCancelled) {
        m_host.showStatus(tr("Another export of colourways is still running."));
        return;
    }
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    const QPointer<DocumentSession> session = m_session;
    // What the dialog lists is what is exported, even if the design changes.
    DocumentState state = session->document().snapshot();
    ColorwayExportDialog dialog(state, QFileInfo(session->displayName()).completeBaseName(), m_host.lastDirectory(), window());
    if (dialog.exec() != QDialog::Accepted)
        return;
    ColorwayExport request = dialog.request();
    request.state = std::move(state);
    const QStringList files = colorwayFiles(request);
    m_host.rememberDirectory(files.front());

    const auto cancelled = m_exportCancelled = std::make_shared<std::atomic<bool>>(false);
    m_exportProgress->setRange(0, 1000);
    m_exportProgress->setValue(0);
    m_exportRow->show();
    OperationContext context;
    context.cancelled = [cancelled] { return cancelled->load(); };
    // The main window waits for file tasks before it deletes its panels.
    context.progress = [this](double fraction) {
        QMetaObject::invokeMethod(
            this, [this, fraction] { m_exportProgress->setValue(static_cast<int>(fraction * 1000.0)); },
            Qt::QueuedConnection);
    };
    m_host.fileTasks().runTask(
        tr("Exporting colourways"), this,
        [request = std::move(request), context, cancelled]() -> Status {
            Status result = exportColorways(request, context);
            // Stopping on request is not a failure that belongs in the log.
            return !result && *cancelled ? okStatus() : result;
        },
        [this, cancelled, count = files.size()](const Status& status) {
            m_exportCancelled.reset();
            m_exportRow->hide();
            if (!status)
                m_host.showError(tr("The colourways could not be exported."), engineText(status.error().message));
            else if (*cancelled)
                m_host.showStatus(tr("The export was stopped. Pictures that were finished are kept."));
            else
                m_host.showStatus(tr("Exported %n file(s).", nullptr, static_cast<int>(count)));
        });
}

} // namespace loom::ui
