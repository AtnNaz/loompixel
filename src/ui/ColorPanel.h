#pragma once

#include "application/DocumentSession.h"
#include "application/EditorState.h"

#include <QPointer>
#include <QWidget>

#include <optional>

class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;

namespace loom::ui {

/// Grid of palette colours. Click selects, double-click edits.
class SwatchGrid final : public QWidget {
    Q_OBJECT

public:
    explicit SwatchGrid(QWidget* parent = nullptr);

    void setPalette(const Palette& palette);
    void setCurrent(std::optional<std::size_t> index);
    [[nodiscard]] std::optional<std::size_t> current() const { return m_current; }

    [[nodiscard]] bool hasHeightForWidth() const override { return true; }
    [[nodiscard]] int heightForWidth(int width) const override;
    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    void activated(std::size_t index);
    void editRequested(std::size_t index);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    [[nodiscard]] int columns(int width) const;
    [[nodiscard]] QRect cellRect(std::size_t index) const;
    [[nodiscard]] std::optional<std::size_t> indexAt(QPoint position) const;

    Palette m_palette;
    std::optional<std::size_t> m_current;
};

/// Drawing colour and the palette of the current document.
class ColorPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ColorPanel(EditorState& editor, QWidget* parent = nullptr);

    void setSession(DocumentSession* session);
    void chooseColor();
    void addCurrentColor();

private:
    void updateColor();
    void updatePalette();
    void removeSelected();
    void editEntry(std::size_t index);

    EditorState& m_editor;
    QPointer<DocumentSession> m_session;
    QPushButton* m_colorButton;
    QLineEdit* m_hex;
    QLabel* m_paletteName;
    SwatchGrid* m_swatches;
    QToolButton* m_add;
    QToolButton* m_remove;
};

[[nodiscard]] QColor toQColor(Rgba8 color);
[[nodiscard]] Rgba8 fromQColor(const QColor& color);

} // namespace loom::ui
