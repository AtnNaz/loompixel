#pragma once

#include "colorways/PaletteLibrary.h"
#include "ui/FeatureHost.h"

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QToolButton;

namespace loom::ui {

class SwatchGrid;

/// The user's palettes and colour books. Opens the library when it is first
/// needed.
class PaletteLibraryPanel final : public QWidget {
    Q_OBJECT

public:
    explicit PaletteLibraryPanel(FeatureHost& host, QWidget* parent = nullptr);

    // Commands, also in the Colours menu.
    void saveDesignPalette();
    void replaceDesignPalette();
    void appendToDesignPalette();
    void chooseAndImport();
    void chooseAndExport();

    /// Shows what is in the library now, also after changes by another window.
    void refresh() { reload(); }
    /// Reads the files on a worker thread and adds what is valid.
    void importFiles(const QStringList& paths);
    /// The format follows from the ending of the file name.
    void exportTo(const QString& path);

private:
    PaletteLibrary* library();
    bool report(const Status& status); ///< shows an error; returns true if there was none
    void reload(std::optional<std::int64_t> wanted = {});
    void showCurrent();
    void updateButtons();
    void updateClosest();
    void createPalette(bool isBook);
    void editCurrent();
    void renamePalette(std::int64_t id, const QString& name);
    void duplicateCurrent();
    void removeCurrent();
    void loadIntoDesign(bool append);

    FeatureHost& m_host;
    std::optional<PaletteLibrary> m_library;
    std::optional<LibraryPalette> m_current;
    std::vector<LibraryColor> m_books; ///< colours of all colour books, for the search
    std::vector<LibraryColor> m_matches;
    QTimer m_searchDelay;

    QLineEdit* m_search;
    QListWidget* m_list;
    QToolButton* m_edit;
    QToolButton* m_more;
    QAction* m_rename;
    QAction* m_duplicate;
    QAction* m_remove;
    QAction* m_export;
    SwatchGrid* m_swatches;
    QLabel* m_details;
    QToolButton* m_replace;
    QToolButton* m_append;
    QComboBox* m_scope;
    QListWidget* m_closest;
};

} // namespace loom::ui
