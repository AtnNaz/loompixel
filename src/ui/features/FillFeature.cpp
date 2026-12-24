// Pattern and weave fills, the current pattern and the library of patterns.

#include "application/Background.h"
#include "ui/features/Features.h"

#include "database/Database.h"
#include "files/SaveFile.h"
#include "pattern_fill/PatternOperations.h"
#include "pattern_fill/PatternTile.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/OperationDialog.h"

#include <QAction>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QThreadPool>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

struct Fill {
    Q_DECLARE_TR_FUNCTIONS(Fill)
};

constexpr int kThumbnail = 48;
constexpr int kMaxNameLength = 100;
constexpr qint64 kMaxFileSize = 16 * 1024 * 1024; // the largest pattern needs about 7 MB

// ------------------------------------------------------------------ library

struct SavedPattern {
    QString file; ///< name within the library folder
    QString name;
    PixelImagePtr image;
};

// Called on a worker thread, one after another.

QDir patternDirectory()
{
    QDir directory(libraryDirectory());
    directory.mkpath(u"patterns"_s);
    directory.cd(u"patterns"_s);
    return directory;
}

QList<SavedPattern> loadPatterns()
{
    QList<SavedPattern> patterns;
    const QDir directory = patternDirectory();
    for (const QString& entry : directory.entryList({u"*.json"_s}, QDir::Files)) {
        QFile file(directory.filePath(entry));
        if (file.size() > kMaxFileSize || !file.open(QIODevice::ReadOnly)) {
            qWarning("The pattern file %s cannot be read.", qUtf8Printable(entry));
            continue;
        }
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        const QString name = root.value("name"_L1).toString().trimmed().left(kMaxNameLength);
        Result<PixelImage> image = Error{ErrorCode::UnsupportedVersion, "Unknown version."};
        if (root.value("format"_L1).toString() == "loompixel-pattern"_L1 && root.value("version"_L1).toInt() == 1)
            image = decodePattern(root.value("pattern"_L1).toString().toStdString());
        if (!image || name.isEmpty()) {
            qWarning("The pattern file %s is not valid.", qUtf8Printable(entry));
            continue;
        }
        patterns.append({entry, name, std::make_shared<const PixelImage>(std::move(image).value())});
    }
    std::sort(patterns.begin(), patterns.end(),
              [](const SavedPattern& a, const SavedPattern& b) { return a.name.localeAwareCompare(b.name) < 0; });
    return patterns;
}

bool savePattern(const SavedPattern& pattern)
{
    const Result<std::string> data = encodePattern(*pattern.image);
    if (!data)
        return false;
    const QJsonObject root{{u"format"_s, u"loompixel-pattern"_s},
                           {u"version"_s, 1},
                           {u"name"_s, pattern.name},
                           {u"pattern"_s, QString::fromStdString(data.value())}};
    SaveFile file(patternDirectory().filePath(pattern.file));
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(root).toJson());
    return file.commit();
}

// ------------------------------------------------------------------- images

QImage toQImage(const PixelImage& image)
{
    return QImage(reinterpret_cast<const uchar*>(image.pixels.data()), image.size.width, image.size.height,
                  qsizetype{image.size.width} * 4, QImage::Format_RGBA8888)
        .copy();
}

/// The pattern repeated over an area. Small tiles are enlarged by whole numbers,
/// and those larger than the area are reduced.
void paintPattern(QPainter& painter, const QRect& area, const QImage& tile)
{
    painter.fillRect(area, Qt::white);
    painter.fillRect(area, QBrush(QColor(0xC0, 0xC0, 0xC0), Qt::Dense4Pattern));
    const int side = std::max(tile.width(), tile.height());
    const int room = std::min(area.width(), area.height());
    QImage shown = tile;
    if (side > room)
        shown = tile.scaled(room, room, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    else if (const int factor = std::min(8, room / (2 * side)); factor > 1)
        shown = tile.scaled(tile.size() * factor);
    painter.drawTiledPixmap(area, QPixmap::fromImage(shown));
}

class PatternView final : public QWidget {
public:
    PatternView() { setFixedHeight(96); }
    void setPattern(const PixelImagePtr& pattern)
    {
        m_tile = pattern ? toQImage(*pattern) : QImage();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        if (m_tile.isNull())
            painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                             Fill::tr("Select an area and choose “Define Pattern”."));
        else
            paintPattern(painter, rect(), m_tile);
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    QImage m_tile;
};

// --------------------------------------------------------------- controller

/// Connects the panel, the menu and the current pattern. Owned by the window.
class FillController final : public QObject {
public:
    explicit FillController(FeatureHost& host) : QObject(host.window()), m_host(host)
    {
        registerPatternOperations(host.operations().registry());
        m_files.setMaxThreadCount(1); // keeps saving, deleting and loading in order

        host.menu(MenuId::Design)->addSeparator();
        host.addOperationAction(MenuId::Design, kFillStructureOperation, {}, u"pattern"_s);
        host.addOperationAction(MenuId::Design, kFillWeaveOperation);
        host.addOperationAction(MenuId::Design, kFillGradientOperation);
        QAction* fill = host.addAction(MenuId::Design, QLatin1StringView(kFillPatternOperation),
                                       Fill::tr("Fill with &Pattern…"), [this] { fillWithPattern(); });
        QAction* define = host.addAction(MenuId::Design, u"fill.definePattern"_s, Fill::tr("&Define Pattern"),
                                         [this] { definePattern(); });

        auto* panel = new QWidget;
        m_view = new PatternView;
        m_caption = new QLabel;
        m_caption->setObjectName(u"patternCaption"_s);
        auto* defineButton = new QToolButton;
        defineButton->setDefaultAction(define);
        auto* fillButton = new QToolButton;
        fillButton->setDefaultAction(fill);
        m_save = new QPushButton(Fill::tr("Save…"));
        m_save->setObjectName(u"patternSave"_s);
        m_delete = new QPushButton(Fill::tr("Delete"));
        m_delete->setObjectName(u"patternDelete"_s);
        m_list = new QListWidget;
        m_list->setObjectName(u"patternList"_s);
        m_list->setIconSize({kThumbnail, kThumbnail});
        auto* top = new QHBoxLayout;
        top->addWidget(defineButton);
        top->addWidget(fillButton);
        top->addStretch();
        auto* bottom = new QHBoxLayout;
        bottom->addWidget(m_save);
        bottom->addWidget(m_delete);
        bottom->addStretch();
        auto* layout = new QVBoxLayout(panel);
        layout->addWidget(m_view);
        layout->addWidget(m_caption);
        layout->addLayout(top);
        layout->addWidget(new QLabel(Fill::tr("Saved patterns:")));
        layout->addWidget(m_list, 1);
        layout->addLayout(bottom);
        m_dock = host.addPanel(u"panel.pattern"_s, Fill::tr("Pattern"), panel, false, u"design"_s);

        connect(m_save, &QPushButton::clicked, this, &FillController::saveCurrent);
        connect(m_delete, &QPushButton::clicked, this, &FillController::deleteSelected);
        connect(m_list, &QListWidget::itemClicked, this, &FillController::useItem);
        connect(m_list, &QListWidget::itemActivated, this, &FillController::useItem);
        connect(m_list, &QListWidget::itemSelectionChanged, this,
                [this] { m_delete->setEnabled(!m_list->selectedItems().isEmpty()); });
        connect(&host.editor(), &EditorState::patternChanged, this, &FillController::showCurrent);
        showCurrent();
        m_delete->setEnabled(false);
        reload();
    }

private:
    void showCurrent()
    {
        const PixelImagePtr pattern = m_host.editor().pattern();
        m_view->setPattern(pattern);
        m_save->setEnabled(pattern != nullptr);
        if (!pattern) {
            m_caption->setText(Fill::tr("No pattern"));
            return;
        }
        const auto saved = std::find_if(m_saved.cbegin(), m_saved.cend(),
                                        [&](const SavedPattern& item) { return item.image == pattern; });
        m_caption->setText(Fill::tr("%1, %2 × %3 px")
                               .arg(saved == m_saved.cend() ? Fill::tr("Not saved") : saved->name)
                               .arg(pattern->size.width)
                               .arg(pattern->size.height));
    }

    void definePattern()
    {
        DocumentSession* session = m_host.currentSession();
        if (!session)
            return;
        if (CanvasViewport* viewport = m_host.currentViewport())
            viewport->finishInteraction();
        Result<PixelImage> pattern = patternFromDesign(session->document().state());
        if (!pattern) {
            m_host.showError(Fill::tr("The pattern could not be defined."), engineText(pattern.error().message));
            return;
        }
        m_host.editor().setPattern(std::make_shared<const PixelImage>(std::move(pattern).value()));
        m_list->clearSelection();
        m_dock->show();
        m_dock->raise();
    }

    void fillWithPattern()
    {
        const QPointer<DocumentSession> session = m_host.currentSession();
        if (!session)
            return;
        const PixelImagePtr pattern = m_host.editor().pattern();
        if (!pattern) {
            m_host.showStatus(Fill::tr("Define a pattern first."));
            return;
        }
        if (CanvasViewport* viewport = m_host.currentViewport())
            viewport->finishInteraction();
        // The dialog shows every parameter but the pattern itself, whose text
        // nobody wants to read. It passes the value on unchanged.
        Operation shown = *m_host.operations().registry().find(kFillPatternOperation);
        if (const auto reason = shown.unavailable(session->document().state())) {
            m_host.showStatus(engineText(*reason));
            return;
        }
        const Result<std::string> encoded = encodePattern(*pattern);
        if (!encoded) {
            m_host.showError(Fill::tr("This pattern cannot be used for filling."), engineText(encoded.error().message));
            return;
        }
        ParamSet values = m_lastFill.values().empty() ? defaultParameters(shown.parameters) : m_lastFill;
        values.set("pattern", encoded.value());
        std::erase_if(shown.parameters, [](const ParamSpec& spec) { return spec.id == "pattern"; });
        OperationDialog dialog(m_host.operations(), *session, shown, values, m_host.window());
        if (dialog.exec() != QDialog::Accepted || !session || session != m_host.currentSession())
            return;
        m_lastFill = dialog.values();
        m_host.runOperation(kFillPatternOperation, m_lastFill);
    }

    /// Runs `work` in the background and calls `done` with its result here.
    template <typename Work, typename Done>
    void inBackground(Work work, Done done)
    {
        runInBackground(&m_files, this, std::move(work), std::move(done));
    }

    void reload()
    {
        inBackground(loadPatterns, [this](const QList<SavedPattern>& patterns) {
            // Keep the current pattern recognisable: loading made new copies.
            const PixelImagePtr current = m_host.editor().pattern();
            m_saved = patterns;
            m_list->clear();
            for (SavedPattern& item : m_saved) {
                if (current && item.file == m_currentFile && *item.image == *current)
                    item.image = current;
                QPixmap thumbnail(kThumbnail, kThumbnail);
                QPainter painter(&thumbnail);
                paintPattern(painter, thumbnail.rect(), toQImage(*item.image));
                painter.end();
                auto* entry = new QListWidgetItem(QIcon(thumbnail), item.name, m_list);
                entry->setToolTip(Fill::tr("%1 × %2 px").arg(item.image->size.width).arg(item.image->size.height));
            }
            m_delete->setEnabled(false);
            showCurrent();
        });
    }

    void saveCurrent()
    {
        const PixelImagePtr pattern = m_host.editor().pattern();
        if (!pattern)
            return;
        bool accepted = false;
        const QString name = QInputDialog::getText(m_host.window(), Fill::tr("Save Pattern"), Fill::tr("Name:"),
                                                   QLineEdit::Normal, {}, &accepted)
                                 .trimmed()
                                 .left(kMaxNameLength);
        if (!accepted || name.isEmpty())
            return;
        QString file = QUuid::createUuid().toString(QUuid::WithoutBraces) + u".json"_s;
        const auto existing = std::find_if(m_saved.cbegin(), m_saved.cend(), [&](const SavedPattern& item) {
            return item.name.compare(name, Qt::CaseInsensitive) == 0;
        });
        if (existing != m_saved.cend()) {
            const QString replaced = existing->file; // the list may change while the question is open
            if (QMessageBox::question(m_host.window(), Fill::tr("Save Pattern"),
                                      Fill::tr("“%1” already exists. Replace it?").arg(existing->name))
                != QMessageBox::Yes)
                return;
            file = replaced;
        }
        const SavedPattern saved{file, name, pattern};
        inBackground([saved] { return savePattern(saved); }, [this, saved](bool success) {
            if (!success) {
                m_host.showError(Fill::tr("“%1” could not be saved.").arg(saved.name),
                                 Fill::tr("The library folder may be full or write-protected, or the pattern too large."));
                return;
            }
            m_currentFile = saved.file;
            reload();
        });
    }

    void deleteSelected()
    {
        const int row = m_list->currentRow();
        if (row < 0 || row >= m_saved.size())
            return;
        const SavedPattern pattern = m_saved[row];
        if (QMessageBox::question(m_host.window(), Fill::tr("Delete Pattern"),
                                  Fill::tr("Delete “%1” from the library? This cannot be undone.").arg(pattern.name))
            != QMessageBox::Yes)
            return;
        inBackground([file = pattern.file] { return patternDirectory().remove(file); },
                     [this, name = pattern.name](bool success) {
                         if (!success)
                             m_host.showError(Fill::tr("“%1” could not be deleted.").arg(name), {});
                         reload();
                     });
    }

    void useItem(const QListWidgetItem* item)
    {
        const int row = m_list->row(item);
        if (row < 0 || row >= m_saved.size())
            return;
        m_currentFile = m_saved[row].file;
        m_host.editor().setPattern(m_saved[row].image);
    }

    FeatureHost& m_host;
    QDockWidget* m_dock = nullptr;
    PatternView* m_view = nullptr;
    QLabel* m_caption = nullptr;
    QListWidget* m_list = nullptr;
    QPushButton* m_save = nullptr;
    QPushButton* m_delete = nullptr;
    QList<SavedPattern> m_saved; ///< in the order of the list
    QString m_currentFile;       ///< library file of the current pattern, if it has one
    ParamSet m_lastFill;
    QThreadPool m_files; ///< last member: waits for its tasks before the rest goes
};

} // namespace

void installFillFeature(FeatureHost& host) { new FillController(host); }

} // namespace loom::ui
