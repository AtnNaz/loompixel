#pragma once

#include "motifs/MotifLibraryThread.h"
#include "ui/FeatureHost.h"

#include <QList>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QListView;
class QMenu;
class QProgressBar;

namespace loom::ui {

class MotifModel;

/// Shows the motif library and carries out the commands of the Motifs menu.
///
/// Everything that touches the library runs on its own thread; the panel is
/// refreshed afterwards.
class MotifPanel final : public QWidget {
    Q_OBJECT

public:
    explicit MotifPanel(FeatureHost& host, QWidget* parent = nullptr);

    /// The buttons below the list, and the context menu.
    void setActions(const QList<QAction*>& buttons, const QList<QAction*>& contextMenu);

    [[nodiscard]] QStringList selectedIds() const;
    /// The library motif these pixels belong to, if it is the one in use.
    [[nodiscard]] std::optional<MotifReference> referenceFor(const PixelImagePtr& image) const;

    void createFromDesign();
    void importFiles();
    void importPaths(const QStringList& paths);
    void exportPng();
    void exportPackage();
    void editDetails();
    void duplicateSelected();
    void transformSelected();
    void deleteSelected();
    void arrangeInDesign();
    /// Places a motif with the settings of the Motif tool.
    void placeDropped(const QString& id, PointF position);

Q_SIGNALS:
    void selectionChanged();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Listing {
        QList<MotifInfo> motifs;
        QStringList categories;
        QStringList tags;
        QList<MotifCollection> collections;
        int missing = 0;
    };

    /// Runs `work` on the library, reports an error under `title`, or else calls
    /// `done` with the result. `failed` is called after the report.
    template <typename T>
    void run(const QString& title, std::function<Result<T>(MotifLibrary&)> work, std::function<void(T)> done,
             std::function<void()> failed = {});

    [[nodiscard]] MotifFilter filter() const;
    void clearFilter();
    void refresh();
    void show(const Listing& listing);
    /// Refreshes, then selects these motifs even if the filter has to go.
    void refreshAndSelect(const QStringList& ids);
    void useMotif(const QString& id);
    void motifsChanged(const QStringList& ids); ///< their pixels
    void showContextMenu(QPoint position);
    void fillCollectionMenu();
    void askForCollection(std::function<void(const QString& name)> use, const QString& title, const QString& name);
    void addSelectedToNewCollection();
    void renameCollection();
    void deleteCollection();
    [[nodiscard]] QString nameOf(const QString& id) const;
    [[nodiscard]] QStringList categories() const;

    FeatureHost& m_host;
    MotifLibraryThread m_library;
    MotifModel* m_model;
    QLineEdit* m_search;
    QComboBox* m_category;
    QComboBox* m_tag;
    QComboBox* m_collection;
    QMenu* m_collectionMenu;
    QListView* m_view;
    QLabel* m_count;
    QProgressBar* m_busy;
    QWidget* m_buttons;
    QList<QAction*> m_contextActions;
    QList<MotifCollection> m_collections;

    int m_refreshes = 0; ///< answers to older requests are dropped
    QStringList m_selectNext;
    bool m_reportedMissing = false;

    QString m_wanted; ///< id of the motif in use, perhaps still being loaded
    MotifReference m_reference;
    PixelImagePtr m_image;
    ParamSet m_arrangement; ///< values of the last time
};

} // namespace loom::ui
