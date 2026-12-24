#include "ui/features/MotifPanel.h"

#include "database/Database.h"
#include "fileio/ImageFile.h"
#include "motifs/Motif.h"
#include "motifs/MotifArrange.h"
#include "motifs/MotifPackage.h"
#include "motifs/MotifTool.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/OperationDialog.h"
#include "ui/features/MotifDialogs.h"
#include "ui/features/MotifModel.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProgressBar>
#include <QSignalBlocker>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

/// Shows a text while it is empty, and takes the Delete key before a shortcut of
/// the window can.
class MotifView final : public QListView {
public:
    std::function<void()> deletePressed;
    void setEmptyText(const QString& text)
    {
        m_emptyText = text;
        viewport()->update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QListView::paintEvent(event);
        if (m_emptyText.isEmpty() || model()->rowCount() > 0)
            return;
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::PlaceholderText));
        painter.drawText(viewport()->rect().adjusted(6, 4, -6, -4), Qt::AlignCenter | Qt::TextWordWrap, m_emptyText);
    }
    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent*>(event)->matches(QKeySequence::Delete)) {
            event->accept();
            return true;
        }
        return QListView::event(event);
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->matches(QKeySequence::Delete))
            deletePressed();
        else
            QListView::keyPressEvent(event);
    }

private:
    QString m_emptyText;
};

QStringList importablePatterns()
{
    QStringList patterns{u"*.loommotif"_s, u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.bmp"_s};
    if (isImageFormatAvailable(ImageFormat::Tiff))
        patterns << u"*.tif"_s << u"*.tiff"_s;
    return patterns;
}

QStringList importablePaths(const QMimeData& data)
{
    QStringList paths;
    for (const QUrl& url : data.urls()) {
        const QString path = url.toLocalFile();
        const std::optional<ImageFormat> format = imageFormatFromPath(path);
        if (!path.isEmpty() && (motif_package::isPackagePath(path) || (format && isImageFormatAvailable(*format))))
            paths << path;
    }
    return paths;
}

struct Loaded {
    QString name;
    PixelImage image;
};
Result<Loaded> load(const MotifLibrary& library, const QString& id)
{
    const Result<MotifInfo> info = library.info(id);
    if (!info)
        return info.error();
    Result<PixelImage> image = library.image(id);
    if (!image)
        return image.error();
    return Loaded{info.value().details.name, std::move(image).value()};
}

QString fileNameFor(QString name)
{
    // Not allowed in Windows file names.
    for (QChar& c : name) {
        if (u"<>:\"/\\|?*"_s.contains(c))
            c = u'-';
    }
    return name;
}

/// The first entry stands for "no filter". Keeps the choice if it still exists.
void fill(QComboBox& box, const QString& all, const QList<std::pair<QString, QVariant>>& entries)
{
    const QSignalBlocker blocker(&box);
    const QVariant chosen = box.currentData();
    box.clear();
    box.addItem(all);
    for (const auto& [label, value] : entries)
        box.addItem(label, value);
    box.setCurrentIndex(chosen.isValid() ? std::max(0, box.findData(chosen)) : 0);
}

} // namespace

MotifPanel::MotifPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_library(QDir(libraryDirectory()).filePath(u"motifs"_s))
    , m_model(new MotifModel(this))
    , m_search(new QLineEdit)
    , m_category(new QComboBox)
    , m_tag(new QComboBox)
    , m_collection(new QComboBox)
    , m_collectionMenu(new QMenu(this))
    , m_count(new QLabel)
    , m_busy(new QProgressBar)
    , m_buttons(new QWidget)
{
    setObjectName(u"MotifPanel"_s);
    setAcceptDrops(true);
    m_search->setObjectName(u"motifSearch"_s);
    m_search->setPlaceholderText(tr("Search motifs"));
    m_search->setClearButtonEnabled(true);
    m_category->setObjectName(u"motifCategory"_s);
    m_tag->setObjectName(u"motifTag"_s);
    m_collection->setObjectName(u"motifCollection"_s);
    for (QComboBox* box : {m_category, m_tag, m_collection}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(6);
    }
    auto* collectionButton = new QToolButton;
    collectionButton->setText(u"…"_s);
    collectionButton->setToolTip(tr("Create, rename and delete collections"));
    collectionButton->setPopupMode(QToolButton::InstantPopup);
    collectionButton->setMenu(m_collectionMenu);

    auto* view = new MotifView;
    view->deletePressed = [this] { deleteSelected(); };
    m_view = view;
    m_view->setObjectName(u"motifList"_s);
    m_view->setModel(m_model);
    m_view->setViewMode(QListView::IconMode);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setMovement(QListView::Static);
    m_view->setDragDropMode(QAbstractItemView::DragOnly); // after setMovement(), which turns it off
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setIconSize({MotifModel::kIconSide, MotifModel::kIconSide});
    m_view->setGridSize({MotifModel::kIconSide + 20, MotifModel::kIconSide + 14 + m_view->fontMetrics().height()});
    m_view->setUniformItemSizes(true);
    m_view->setTextElideMode(Qt::ElideRight);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setMinimumHeight(60);

    m_busy->setRange(0, 0);
    m_busy->setTextVisible(false);
    m_busy->setFixedHeight(4);
    QSizePolicy keepsPlace = m_busy->sizePolicy();
    keepsPlace.setRetainSizeWhenHidden(true);
    m_busy->setSizePolicy(keepsPlace);
    m_busy->hide();

    auto* filters = new QGridLayout;
    filters->addWidget(m_category, 0, 0);
    filters->addWidget(m_tag, 0, 1, 1, 2);
    filters->addWidget(m_collection, 1, 0, 1, 2);
    filters->addWidget(collectionButton, 1, 2);
    filters->setColumnStretch(0, 1);
    filters->setColumnStretch(1, 1);
    auto* buttonRow = new QHBoxLayout(m_buttons);
    buttonRow->setContentsMargins(0, 0, 0, 0);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    layout->addLayout(filters);
    layout->addWidget(m_busy);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_buttons);

    connect(m_search, &QLineEdit::textChanged, this, &MotifPanel::refresh);
    for (QComboBox* box : {m_category, m_tag, m_collection})
        connect(box, &QComboBox::currentIndexChanged, this, &MotifPanel::refresh);
    connect(&m_library, &MotifLibraryThread::busyChanged, m_busy, &QWidget::setVisible);
    connect(m_model, &MotifModel::thumbnailsNeeded, this, [this](const QStringList& ids) {
        run<QMap<QString, QImage>>(
            tr("The motifs could not be read."), [ids](MotifLibrary& library) { return library.thumbnails(ids); },
            [this](const QMap<QString, QImage>& images) { m_model->setThumbnails(images); });
    });
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, &MotifPanel::selectionChanged);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& current) {
        if (current.isValid())
            useMotif(current.data(MotifModel::IdRole).toString());
    });
    connect(m_view, &QListView::activated, this, [this] { m_host.editor().setTool("motif"); });
    connect(m_view, &QWidget::customContextMenuRequested, this, &MotifPanel::showContextMenu);
    connect(m_collectionMenu, &QMenu::aboutToShow, this, &MotifPanel::fillCollectionMenu);
    fill(*m_category, tr("All categories"), {});
    fill(*m_tag, tr("All tags"), {});
    fill(*m_collection, tr("All motifs"), {});
    refresh();
}

void MotifPanel::setActions(const QList<QAction*>& buttons, const QList<QAction*>& contextMenu)
{
    auto* row = static_cast<QHBoxLayout*>(m_buttons->layout());
    for (QAction* action : buttons) {
        auto* button = new QToolButton;
        button->setDefaultAction(action);
        button->setIconSize({20, 20});
        button->setAutoRaise(true);
        row->addWidget(button);
    }
    row->addStretch();
    row->addWidget(m_count);
    m_contextActions = contextMenu;
}

template <typename T>
void MotifPanel::run(const QString& title, std::function<Result<T>(MotifLibrary&)> work, std::function<void(T)> done,
                     std::function<void()> failed)
{
    m_library.run<T>(this, std::move(work),
                     [this, title, done = std::move(done), failed = std::move(failed)](Result<T> result) {
                         if (result) {
                             done(std::move(result).value());
                             return;
                         }
                         m_host.showError(title, engineText(result.error().message));
                         if (failed)
                             failed();
                     });
}

// ---------------------------------------------------------------- the list

QStringList MotifPanel::selectedIds() const
{
    QModelIndexList indexes = m_view->selectionModel()->selectedIndexes();
    std::sort(indexes.begin(), indexes.end());
    QStringList ids;
    for (const QModelIndex& index : std::as_const(indexes))
        ids << index.data(MotifModel::IdRole).toString();
    return ids;
}

QString MotifPanel::nameOf(const QString& id) const { return m_model->indexOf(id).data().toString(); }

QStringList MotifPanel::categories() const
{
    QStringList result;
    for (int i = 1; i < m_category->count(); ++i) // the first is "all"
        result << m_category->itemText(i);
    return result;
}

MotifFilter MotifPanel::filter() const
{
    MotifFilter result;
    result.text = m_search->text();
    if (const QVariant category = m_category->currentData(); category.isValid())
        result.category = category.toString();
    if (const QVariant tag = m_tag->currentData(); tag.isValid())
        result.tag = tag.toString();
    if (const QVariant collection = m_collection->currentData(); collection.isValid())
        result.collection = collection.toLongLong();
    return result;
}

void MotifPanel::clearFilter()
{
    const QSignalBlocker blockSearch(m_search);
    m_search->clear();
    for (QComboBox* box : {m_category, m_tag, m_collection}) {
        const QSignalBlocker blocker(box);
        box->setCurrentIndex(0);
    }
}

void MotifPanel::refresh()
{
    const int request = ++m_refreshes;
    m_library.run<Listing>(
        this,
        [wanted = filter()](MotifLibrary& library) -> Result<Listing> {
            Listing listing;
            Result<QList<MotifInfo>> motifs = library.find(wanted);
            if (!motifs)
                return motifs.error();
            const Result<QStringList> categories = library.categories();
            if (!categories)
                return categories.error();
            const Result<QStringList> tags = library.tags();
            if (!tags)
                return tags.error();
            const Result<QList<MotifCollection>> collections = library.collections();
            if (!collections)
                return collections.error();
            return Listing{std::move(motifs).value(), categories.value(), tags.value(), collections.value(),
                           library.repair().missing};
        },
        [this, request](const Result<Listing>& listing) {
            if (request != m_refreshes)
                return;
            if (listing)
                show(listing.value());
            else // in the panel: a message box at every start would be in the way
                static_cast<MotifView*>(m_view)->setEmptyText(engineText(listing.error().message));
        });
}

void MotifPanel::refreshAndSelect(const QStringList& ids)
{
    m_selectNext = ids;
    refresh();
}

void MotifPanel::show(const Listing& listing)
{
    const MotifFilter before = filter();
    QList<std::pair<QString, QVariant>> entries;
    for (const QString& category : listing.categories)
        entries.append({category, category});
    fill(*m_category, tr("All categories"), entries);
    entries.clear();
    for (const QString& tag : listing.tags)
        entries.append({tag, tag});
    fill(*m_tag, tr("All tags"), entries);
    entries.clear();
    for (const MotifCollection& collection : listing.collections)
        entries.append({tr("%1 (%2)").arg(collection.name).arg(collection.count), collection.id});
    fill(*m_collection, tr("All motifs"), entries);
    m_collections = listing.collections;

    const MotifFilter now = filter();
    const bool filterGone
        = now.category != before.category || now.tag != before.tag || now.collection != before.collection;
    const auto isListed = [&](const QString& id) {
        return std::any_of(listing.motifs.begin(), listing.motifs.end(), [&](const MotifInfo& m) { return m.id == id; });
    };
    const bool isFiltered = !now.text.isEmpty() || now.category || now.tag || now.collection;
    if (!m_selectNext.isEmpty() && isFiltered && !std::all_of(m_selectNext.begin(), m_selectNext.end(), isListed)) {
        clearFilter();
        refresh();
        return;
    }
    if (filterGone) {
        refresh();
        return;
    }

    const bool isNew = !m_selectNext.isEmpty();
    const QStringList selected = isNew ? m_selectNext : selectedIds();
    const QString current
        = isNew ? m_selectNext.constFirst() : m_view->currentIndex().data(MotifModel::IdRole).toString();
    m_selectNext.clear();
    m_model->setMotifs(listing.motifs);
    QItemSelection selection;
    for (const QString& id : selected) {
        if (const QModelIndex index = m_model->indexOf(id); index.isValid())
            selection.select(index, index);
    }
    if (const QModelIndex index = m_model->indexOf(current); index.isValid()) {
        m_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
        if (isNew)
            m_view->scrollTo(index);
    }
    m_view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    Q_EMIT selectionChanged(); // resetting the model does not

    m_count->setText(listing.motifs.size() == 1 ? tr("1 motif") : tr("%1 motifs").arg(listing.motifs.size()));
    static_cast<MotifView*>(m_view)->setEmptyText(
        isFiltered ? tr("No motif matches.") : tr("Create a motif from the design, or drop image files here."));
    if (listing.missing > 0 && !std::exchange(m_reportedMissing, true))
        m_host.showStatus(tr("Motifs hidden because their image files are missing: %1").arg(listing.missing));
}

// ------------------------------------------------------------- motif in use

void MotifPanel::useMotif(const QString& id)
{
    if (id == m_wanted)
        return;
    m_wanted = id;
    run<Loaded>(
        tr("The motif could not be read."),
        [id](MotifLibrary& library) { return load(library, id); },
        [this, id](Loaded loaded) {
            if (id != m_wanted)
                return;
            m_reference = {id.toStdString(), loaded.name.toStdString()};
            m_image = std::make_shared<const PixelImage>(std::move(loaded.image));
            m_host.editor().setMotif(m_image);
        },
        [this, id] {
            if (id != m_wanted)
                return;
            // Not the motif chosen before: the tool would place that one.
            m_wanted.clear();
            m_reference = {};
            m_image.reset();
            m_host.editor().setMotif(nullptr);
        });
}

void MotifPanel::motifsChanged(const QStringList& ids)
{
    for (const QString& id : ids)
        m_model->forgetThumbnail(id);
    if (ids.contains(m_wanted))
        useMotif(std::exchange(m_wanted, {}));
}

std::optional<MotifReference> MotifPanel::referenceFor(const PixelImagePtr& image) const
{
    return image && image == m_image ? std::optional(m_reference) : std::nullopt;
}

// ---------------------------------------------------------------- commands

void MotifPanel::createFromDesign()
{
    DocumentSession* session = m_host.currentSession();
    if (!session)
        return;
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    const QString title = tr("The motif could not be created.");
    run<PixelImage>(
        title, [state = session->document().snapshot()](MotifLibrary&) { return motifFromDesign(state); },
        [this, title](PixelImage image) {
            const MotifFilter shown = filter();
            MotifDetails details{tr("New motif"), shown.category.value_or(QString()), {}, {}};
            MotifDetailsDialog dialog(tr("Create Motif"), details, categories(), window());
            if (dialog.exec() != QDialog::Accepted)
                return;
            run<QString>(
                title,
                [image = std::move(image), details = dialog.details(),
                 collection = shown.collection](MotifLibrary& library) -> Result<QString> {
                    Result<QString> id = library.add(image, details);
                    if (id && collection) {
                        if (const Status added = library.addToCollection(*collection, {id.value()}); !added)
                            return added.error();
                    }
                    return id;
                },
                [this](const QString& id) { refreshAndSelect({id}); });
        });
}

void MotifPanel::importFiles()
{
    const QStringList paths = QFileDialog::getOpenFileNames(
        window(), tr("Import Motifs"), m_host.lastDirectory(),
        tr("Images and motif packages (%1)").arg(importablePatterns().join(u' ')));
    if (paths.isEmpty())
        return;
    m_host.rememberDirectory(paths.constFirst());
    importPaths(paths);
}

void MotifPanel::importPaths(const QStringList& paths)
{
    struct Report {
        QStringList added;
        int alreadyThere = 0;
        QStringList problems;
    };
    const QString problem = tr("%1: %2");
    run<Report>(
        tr("The motifs could not be imported."),
        [paths, problem, collection = filter().collection](MotifLibrary& library) -> Result<Report> {
            Report report;
            for (const QString& path : paths) {
                Error error;
                if (motif_package::isPackagePath(path)) {
                    const Result<motif_package::Imported> imported = motif_package::load(library, path);
                    if (imported) {
                        report.added << imported.value().added;
                        report.alreadyThere += imported.value().alreadyThere;
                        continue;
                    }
                    error = imported.error();
                } else {
                    const Result<QString> id = library.importImageFile(path);
                    if (id) {
                        report.added << id.value();
                        continue;
                    }
                    error = id.error();
                }
                report.problems << problem.arg(QFileInfo(path).fileName(), engineText(error.message));
            }
            if (collection && !report.added.isEmpty()) {
                if (const Status added = library.addToCollection(*collection, report.added); !added)
                    return added.error();
            }
            return report;
        },
        [this](const Report& report) {
            refreshAndSelect(report.added);
            QString text = report.added.size() == 1 ? tr("1 motif imported.")
                                                    : tr("%1 motifs imported.").arg(report.added.size());
            if (report.alreadyThere > 0)
                text += u' ' + tr("Already in the library: %1.").arg(report.alreadyThere);
            m_host.showStatus(text);
            if (!report.problems.isEmpty())
                m_host.showError(tr("Some files could not be imported."), report.problems.join(u'\n'));
        });
}

void MotifPanel::exportPng()
{
    const QStringList ids = selectedIds();
    if (ids.size() != 1)
        return;
    QString path = QFileDialog::getSaveFileName(
        window(), tr("Export Motif"), QDir(m_host.lastDirectory()).filePath(fileNameFor(nameOf(ids[0])) + u".png"_s),
        tr("PNG image (*.png)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(u".png"_s, Qt::CaseInsensitive)) {
        path += u".png"_s;
        if (QFileInfo::exists(path)
            && QMessageBox::question(window(), tr("Export Motif"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    m_host.rememberDirectory(path);
    run<std::monostate>(
        tr("The motif could not be exported."),
        [id = ids[0], path](MotifLibrary& library) { return library.exportPng(id, path); },
        [this, path](std::monostate) { m_host.showStatus(tr("Exported %1").arg(QFileInfo(path).fileName())); });
}

void MotifPanel::exportPackage()
{
    const QStringList ids = selectedIds();
    if (ids.isEmpty())
        return;
    const QString name = ids.size() == 1 ? fileNameFor(nameOf(ids[0])) : tr("Motifs");
    QString path = QFileDialog::getSaveFileName(window(), tr("Export Motifs"),
                                                QDir(m_host.lastDirectory()).filePath(name + u".loommotif"_s),
                                                tr("LoomPixel motif packages (*.loommotif)"));
    if (path.isEmpty())
        return;
    if (!motif_package::isPackagePath(path)) {
        path += u".loommotif"_s;
        if (QFileInfo::exists(path)
            && QMessageBox::question(window(), tr("Export Motifs"),
                                     tr("“%1” already exists. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    m_host.rememberDirectory(path);
    run<std::monostate>(
        tr("The motifs could not be exported."),
        [ids, path](MotifLibrary& library) { return motif_package::save(library, ids, path); },
        [this, path](std::monostate) { m_host.showStatus(tr("Exported %1").arg(QFileInfo(path).fileName())); });
}

void MotifPanel::editDetails()
{
    const QStringList ids = selectedIds();
    if (ids.size() != 1)
        return;
    const QString id = ids[0];
    const MotifInfo info = m_model->motifs()[m_model->indexOf(id).row()];
    MotifDetailsDialog dialog(tr("Motif Details"), info.details, categories(), window());
    if (dialog.exec() != QDialog::Accepted)
        return;
    run<std::monostate>(
        tr("The motif could not be changed."),
        [id, details = dialog.details()](MotifLibrary& library) { return library.setDetails(id, details); },
        [this, id, name = cleanMotifDetails(dialog.details()).name](std::monostate) {
            if (m_reference.id == id.toStdString())
                m_reference.name = name.toStdString();
            refreshAndSelect({id});
        });
}

void MotifPanel::duplicateSelected()
{
    QList<std::pair<QString, QString>> copies;
    for (const QString& id : selectedIds())
        copies.append({id, tr("%1 copy").arg(nameOf(id))});
    if (copies.isEmpty())
        return;
    run<QStringList>(
        tr("The motifs could not be duplicated."),
        [copies](MotifLibrary& library) -> Result<QStringList> {
            QStringList added;
            for (const auto& [id, name] : copies) {
                const Result<QString> copy = library.duplicate(id, name);
                if (!copy)
                    return copy.error();
                added << copy.value();
            }
            return added;
        },
        [this](const QStringList& ids) { refreshAndSelect(ids); });
}

void MotifPanel::transformSelected()
{
    const QStringList ids = selectedIds();
    if (ids.isEmpty())
        return;
    MotifTransformDialog dialog(static_cast<int>(ids.size()), window());
    if (dialog.exec() != QDialog::Accepted || dialog.transform() == MotifTransform{})
        return;
    QList<std::pair<QString, std::optional<QString>>> jobs;
    for (const QString& id : ids) {
        jobs.append({id, dialog.replacesOriginal() ? std::nullopt
                                                   : std::optional(tr("%1 transformed").arg(nameOf(id)))});
    }
    m_library.run<QStringList>(
        this,
        [jobs, change = dialog.transform()](MotifLibrary& library) -> Result<QStringList> {
            QStringList results;
            for (const auto& [id, name] : jobs) {
                const Result<QString> result = library.transform(id, change, name);
                if (!result)
                    return result.error();
                results << result.value();
            }
            return results;
        },
        [this, ids](const Result<QStringList>& results) {
            motifsChanged(ids); // some may have changed even if a later one failed
            if (results) {
                refreshAndSelect(results.value());
            } else {
                refresh();
                m_host.showError(tr("The motif could not be transformed."), engineText(results.error().message));
            }
        });
}

void MotifPanel::deleteSelected()
{
    const QStringList ids = selectedIds();
    if (ids.isEmpty())
        return;
    const QString question = ids.size() == 1 ? tr("Delete “%1” from the library?").arg(nameOf(ids[0]))
                                             : tr("Delete %1 motifs from the library?").arg(ids.size());
    if (QMessageBox::question(window(), tr("Delete Motifs"),
                              question + u"\n\n"_s
                                  + tr("This cannot be undone. Designs keep the motifs that were placed in them."),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes)
        return;
    run<std::monostate>(
        tr("The motifs could not be deleted."), [ids](MotifLibrary& library) { return library.remove(ids); },
        [this, ids](std::monostate) {
            if (ids.contains(m_wanted)) {
                m_wanted.clear();
                m_image.reset();
                m_host.editor().setMotif(nullptr);
            }
            refresh();
        });
}

void MotifPanel::arrangeInDesign()
{
    const QPointer<DocumentSession> session = m_host.currentSession();
    const Operation* operation = m_host.operations().registry().find("motif.arrange");
    if (!session || !operation)
        return;
    const PixelImagePtr image = m_host.editor().motif();
    if (!image) {
        m_host.showStatus(tr("Choose a motif in the Motifs panel first."));
        return;
    }
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    if (const std::optional<std::string> reason = operation->unavailable(session->document().state())) {
        m_host.showStatus(engineText(*reason));
        return;
    }
    run<std::string>(
        tr("The motif could not be arranged."),
        [image, reference = referenceFor(image).value_or(MotifReference{})](MotifLibrary&) {
            return encodeMotifText(reference, *image);
        },
        [this, session, operation](const std::string& motif) {
            // The dialog belongs to the design on screen, which may have changed.
            if (!session || session != m_host.currentSession())
                return;
            // The dialog shows every parameter but the encoded motif, which it
            // passes on unseen.
            Operation shown = *operation;
            std::erase_if(shown.parameters, [](const ParamSpec& spec) { return spec.id == "motif"; });
            ParamSet values = m_arrangement.values().empty() ? defaultParameters(operation->parameters) : m_arrangement;
            values.set("motif", motif);
            OperationDialog dialog(m_host.operations(), *session, shown, values, window());
            if (dialog.exec() != QDialog::Accepted || !session)
                return;
            m_arrangement = dialog.values();
            if (session == m_host.currentSession())
                m_host.runOperation("motif.arrange", m_arrangement);
        });
}

void MotifPanel::placeDropped(const QString& id, PointF position)
{
    const QPointer<DocumentSession> session = m_host.currentSession();
    const QPointer<CanvasViewport> viewport = m_host.currentViewport();
    if (!session || !viewport || !isMotifId(id))
        return;
    run<Loaded>(
        tr("The motif could not be placed."),
        [id](MotifLibrary& library) { return load(library, id); },
        [this, id, session, viewport, position](Loaded loaded) {
            if (!session || !viewport)
                return;
            if (session->isBusy()) {
                Q_EMIT viewport->busyRefused();
                return;
            }
            viewport->finishInteraction();
            const EditorState& editor = m_host.editor();
            const MotifReference reference{id.toStdString(), loaded.name.toStdString()};
            const ToolContext context{session->document(),
                                      editor.color(),
                                      editor.brushTip(),
                                      editor.toolOptions("motif"),
                                      std::make_shared<const PixelImage>(std::move(loaded.image)),
                                      {},
                                      1.0,
                                      {},
                                      [viewport](ToolRefusal reason) { Q_EMIT viewport->toolRefused(reason); },
                                      {}};
            PointerSample sample;
            sample.position = position;
            placeMotif(context, sample.pixel(), [&](const PixelImagePtr&) { return std::optional(reference); });
            viewport->activateTool();
        });
}

// -------------------------------------------------------------- collections

void MotifPanel::askForCollection(std::function<void(const QString& name)> use, const QString& title,
                                  const QString& name)
{
    bool accepted = false;
    const QString entered = QInputDialog::getText(window(), title, tr("Name:"), QLineEdit::Normal, name, &accepted);
    if (accepted)
        use(entered);
}

void MotifPanel::addSelectedToNewCollection()
{
    askForCollection(
        [this, ids = selectedIds()](const QString& name) {
            run<qint64>(
                tr("The collection could not be created."),
                [name, ids](MotifLibrary& library) -> Result<qint64> {
                    Result<qint64> collection = library.createCollection(name);
                    if (collection) {
                        if (const Status added = library.addToCollection(collection.value(), ids); !added)
                            return added.error();
                    }
                    return collection;
                },
                [this](qint64) { refresh(); });
        },
        tr("New Collection"), {});
}

void MotifPanel::renameCollection()
{
    const std::optional<qint64> id = filter().collection;
    const auto collection = std::find_if(m_collections.cbegin(), m_collections.cend(),
                                         [&](const MotifCollection& c) { return c.id == id; });
    if (collection == m_collections.cend())
        return;
    askForCollection(
        [this, id = *id](const QString& name) {
            run<std::monostate>(
                tr("The collection could not be renamed."),
                [id, name](MotifLibrary& library) { return library.renameCollection(id, name); },
                [this](std::monostate) { refresh(); });
        },
        tr("Rename Collection"), collection->name);
}

void MotifPanel::deleteCollection()
{
    const std::optional<qint64> id = filter().collection;
    if (!id
        || QMessageBox::question(window(), tr("Delete Collection"),
                                 tr("Delete the collection “%1”? Its motifs stay in the library.")
                                     .arg(m_collection->currentText()),
                                 QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes)
        return;
    run<std::monostate>(
        tr("The collection could not be deleted."),
        [id = *id](MotifLibrary& library) { return library.removeCollection(id); },
        [this](std::monostate) { refresh(); });
}

void MotifPanel::fillCollectionMenu()
{
    m_collectionMenu->clear();
    m_collectionMenu->addAction(tr("&New Collection…"), this, [this] {
        askForCollection(
            [this](const QString& name) {
                run<qint64>(
                    tr("The collection could not be created."),
                    [name](MotifLibrary& library) { return library.createCollection(name); },
                    [this](qint64) { refresh(); });
            },
            tr("New Collection"), {});
    });
    const bool chosen = filter().collection.has_value();
    m_collectionMenu->addAction(tr("&Rename…"), this, &MotifPanel::renameCollection)->setEnabled(chosen);
    m_collectionMenu->addAction(tr("&Delete…"), this, &MotifPanel::deleteCollection)->setEnabled(chosen);
}

void MotifPanel::showContextMenu(QPoint position)
{
    const QStringList ids = selectedIds();
    QMenu menu(this);
    menu.setObjectName(u"motifContextMenu"_s);
    if (!ids.isEmpty()) {
        menu.addAction(tr("&Place in Design"), this, [this] { m_host.editor().setTool("motif"); });
        QMenu* collections = menu.addMenu(tr("Add to &Collection"));
        for (const MotifCollection& collection : std::as_const(m_collections)) {
            QString label = collection.name;
            label.replace(u'&', u"&&"_s);
            collections->addAction(label, this, [this, ids, id = collection.id] {
                run<std::monostate>(
                    tr("The collection could not be changed."),
                    [ids, id](MotifLibrary& library) { return library.addToCollection(id, ids); },
                    [this](std::monostate) { refresh(); });
            });
        }
        if (!m_collections.isEmpty())
            collections->addSeparator();
        collections->addAction(tr("&New Collection…"), this, &MotifPanel::addSelectedToNewCollection);
        if (const std::optional<qint64> shown = filter().collection) {
            menu.addAction(tr("Re&move from This Collection"), this, [this, ids, id = *shown] {
                run<std::monostate>(
                    tr("The collection could not be changed."),
                    [ids, id](MotifLibrary& library) { return library.removeFromCollection(id, ids); },
                    [this](std::monostate) { refresh(); });
            });
        }
        menu.addSeparator();
    }
    menu.addActions(m_contextActions);
    menu.exec(m_view->viewport()->mapToGlobal(position));
}

// ------------------------------------------------------------ dropped files

void MotifPanel::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->source() != m_view && !importablePaths(*event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void MotifPanel::dropEvent(QDropEvent* event)
{
    const QStringList paths = importablePaths(*event->mimeData());
    if (paths.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    importPaths(paths);
}

} // namespace loom::ui
