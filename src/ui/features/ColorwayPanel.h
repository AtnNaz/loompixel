#pragma once

#include "colorways/Colorway.h"
#include "ui/FeatureHost.h"

#include <QPointer>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QToolButton;
class QTreeWidget;

namespace loom::ui {

class ColorwayCompareWindow;
class ColorwayPreview;

/// The colourways of the current design and everything one can do with them.
class ColorwayPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ColorwayPanel(FeatureHost& host, QWidget* parent = nullptr);
    ~ColorwayPanel() override;

    // Commands, also in the Colours menu.
    void createFromPalette();
    void createFromDesign();
    void generate();
    void setPreviewed(bool on);
    void applyToDesign();
    void compare();
    void exportPictures();

    [[nodiscard]] bool isPreviewed() const;
    [[nodiscard]] const Colorway* current() const;

Q_SIGNALS:
    void previewChanged(bool on);

private:
    void setSession(DocumentSession* session);
    void refresh();
    void refreshColors();
    void updateButtons();
    void select(std::uint64_t id);

    void duplicateCurrent();
    void removeCurrent();
    void rename(std::uint64_t id, const QString& name);
    void editNotes();
    void editColor(std::size_t index);
    void useDrawingColor();
    void resetColors();
    void addDrawingColor();
    void removeColors();

    /// One undo step that changes colourways only.
    bool change(const std::string& undoName, const std::function<void(DocumentState&)>& edit);
    void changeMappings(const std::string& undoName, const std::function<void(std::vector<ColorMapping>&)>& edit);
    void add(Colorway colorway, const std::string& undoName);
    /// Counts on a worker thread, then calls `use` if the document is still open.
    void withDesignColors(std::function<void(const std::vector<Rgba8>&)> use);
    void askAndGenerate(const std::vector<ColorMapping>& base, const QString& baseName);
    [[nodiscard]] std::vector<std::size_t> selectedColors() const;

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    ColorwayPreview* m_preview;
    QPointer<ColorwayCompareWindow> m_compare;
    std::shared_ptr<std::atomic<bool>> m_exportCancelled; ///< set while an export runs

    QListWidget* m_list;
    QTreeWidget* m_colors;
    QLabel* m_notes;
    QToolButton* m_create;
    QToolButton* m_duplicate;
    QToolButton* m_remove;
    QToolButton* m_editNotes;
    QToolButton* m_editColor;
    QToolButton* m_useDrawing;
    QToolButton* m_reset;
    QToolButton* m_addColor;
    QToolButton* m_removeColor;
    QToolButton* m_show;
    QToolButton* m_compareButton;
    QToolButton* m_apply;
    QWidget* m_exportRow;
    QProgressBar* m_exportProgress;
};

} // namespace loom::ui
