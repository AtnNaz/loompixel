#pragma once

#include "textile/WifReader.h"

#include <QDialog>

#include <optional>

class QRadioButton;

namespace loom::ui {

/// Shows what a WIF file contains and asks what to make of it.
class WifImportDialog final : public QDialog {
    Q_OBJECT

public:
    WifImportDialog(const WifDraft& draft, QWidget* parent);

    /// The smallest repeat, if the draft is to become a weave; otherwise a new design is
    /// wanted.
    [[nodiscard]] std::optional<Weave> weave() const;

private:
    std::optional<Weave> m_repeat;
    QRadioButton* m_asWeave;
};

/// Text of a file whose character set is not stated.
[[nodiscard]] QString foreignText(const std::string& text);

} // namespace loom::ui
