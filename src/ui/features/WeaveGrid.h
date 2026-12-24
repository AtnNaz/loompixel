#pragma once

#include "pattern_fill/Weave.h"
#include "textile/TextileData.h"

#include <QWidget>

#include <vector>

namespace loom::ui {

/// Point paper: a cell per end and pick, black where the warp is up. Click or
/// drag to change cells; with the keyboard, arrow keys and the space bar.
class WeaveGrid final : public QWidget {
    Q_OBJECT

public:
    explicit WeaveGrid(QWidget* parent = nullptr);

    [[nodiscard]] const Weave& weave() const { return m_weave; }
    void setWeave(const Weave& weave);
    /// Marks floats over more threads than this in red; 0 marks none.
    void setFloatLimit(int limit);
    [[nodiscard]] QRect cellRect(int end, int pick) const;
    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    /// Before the first cell of a stroke changes.
    void aboutToEdit();
    void edited();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    [[nodiscard]] int cellSize() const;
    [[nodiscard]] bool cellAt(QPoint position, int& end, int& pick) const;
    void setCell(int end, int pick, bool up);
    void updateFloats();

    Weave m_weave = Weave::plain();
    std::vector<Float> m_floats;
    int m_limit = 0;
    int m_end = 0; ///< cell of the keyboard
    int m_pick = 0;
    bool m_drawing = false;
    bool m_drawUp = false;
};

/// The weave repeated over an area, as lift plan or in the thread colours.
class WeaveRepeatView final : public QWidget {
    Q_OBJECT

public:
    explicit WeaveRepeatView(QWidget* parent = nullptr);
    void setWeave(const Weave& weave);
    /// Null shows black for warp and white for weft.
    void setThreads(const TextileData* data);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Weave m_weave = Weave::plain();
    bool m_colored = false;
    std::vector<ThreadGroup> m_warp;
    std::vector<ThreadGroup> m_weft;
};

} // namespace loom::ui
