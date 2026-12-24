#pragma once

#include "textile/PileCarpet.h"
#include "ui/features/ColorTask.h"

#include <QAbstractScrollArea>
#include <QDialog>
#include <QTimer>

#include <memory>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace loom::ui {

/// Shows the tufts of a carpet. Draws only what is visible, straight from the design.
class PileView final : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit PileView(QWidget* parent = nullptr);

    using PlanPtr = std::shared_ptr<const PilePlan>;
    void setCarpet(const DocumentState& design, const PileCarpet& carpet, PlanPtr plan);
    void setLook(PileLook look, int onlyFrame);
    /// Pixels of the widget for the width of one tuft.
    [[nodiscard]] double scale() const { return m_scale; }
    void setScale(double scale);
    void fit();
    /// Marks an area of the design and brings it into view.
    void showPlace(const Rect& designPixels);

    [[nodiscard]] QSize sizeHint() const override { return {520, 420}; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] double tuftHeight() const; ///< in pixels of the widget
    void updateBars();
    void zoomAt(QPointF position, double factor);

    DocumentState m_design;
    PileCarpet m_carpet;
    PlanPtr m_plan;
    PileLook m_look = PileLook::Upper;
    int m_onlyFrame = 0;
    double m_scale = 4.0;
    bool m_fits = true; ///< follows the size of the widget
    std::optional<Rect> m_place;
    QPoint m_drag;
};

/// Frames, colours and construction of a pile carpet with a live view and checks.
class PileDialog final : public QDialog {
    Q_OBJECT

public:
    PileDialog(DocumentState design, PileCarpet carpet, QWidget* parent);

    [[nodiscard]] const PileCarpet& carpet() const { return m_carpet; }

private:
    struct Outcome {
        PileView::PlanPtr plan;
        std::vector<Finding> findings;
    };
    [[nodiscard]] QWidget* createFrames();
    [[nodiscard]] QWidget* createColors();
    [[nodiscard]] QWidget* createConstruction();
    [[nodiscard]] QWidget* createPicture();
    [[nodiscard]] int currentFrame() const;
    [[nodiscard]] std::vector<Rgba8> knownYarns() const;
    /// Asks for a yarn colour; nothing if the user gives up.
    [[nodiscard]] std::optional<Rgba8> askForYarn(Rgba8 start);
    void fillYarns(QComboBox& box, std::optional<Rgba8> chosen) const;
    void showFrames(int row);
    void showFrame();
    void editGroups(std::vector<ThreadGroup> groups, int row);
    void showColors();
    void showLooks();
    void framesFromDesign();
    void changed();
    /// Also refills the boxes that offer the frames.
    void framesChanged(int row);
    void calculate();
    void showProblem(const std::string& message);
    void showOutcome(Outcome outcome);

    DocumentState m_design;
    PileCarpet m_carpet;
    PileView::PlanPtr m_plan; ///< the last one that was calculated
    std::vector<Rgba8> m_designColors; ///< most used first
    bool m_loading = false;
    int m_narrowest = 1; ///< stripe when frames are taken from the design

    QWidget* m_pages = nullptr;
    QListWidget* m_frames;
    QLineEdit* m_name;
    QListWidget* m_groups;
    QSpinBox* m_count;
    QComboBox* m_yarn;
    QWidget* m_frameEditor = nullptr;
    QTableWidget* m_colors;
    QComboBox* m_look;
    PileView* m_view;
    QListWidget* m_findings;
    QPushButton* m_ok = nullptr;
    QTimer m_delay;
    std::string m_problem; ///< of the last attempt to arrange the frames; shown until something changes
    ColorTask m_task;
    ColorTask m_arrange;
};

} // namespace loom::ui
