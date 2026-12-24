#pragma once

#include "textile/CrossSection.h"

#include <QWidget>

namespace loom::ui {

/// Draws a cut through the cloth: threads that are cut as circles, the others as
/// lines that pass over and under them. The face is at the top.
class SectionView final : public QWidget {
    Q_OBJECT

public:
    explicit SectionView(QWidget* parent = nullptr);
    void setSection(CrossSection section);
    [[nodiscard]] const CrossSection& section() const { return m_section; }
    [[nodiscard]] QSize sizeHint() const override { return {420, 150}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    CrossSection m_section;
};

} // namespace loom::ui
