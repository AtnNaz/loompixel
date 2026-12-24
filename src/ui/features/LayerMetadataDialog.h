#pragma once

#include <QDialog>

#include <map>
#include <string>

class QDialogButtonBox;
class QLabel;
class QTableWidget;
class QToolButton;

namespace loom::ui {

/// Edits the free notes of a layer: a table of names and values.
class LayerMetadataDialog final : public QDialog {
    Q_OBJECT

public:
    using Metadata = std::map<std::string, std::string>;

    LayerMetadataDialog(const QString& layerName, const Metadata& metadata, QWidget* parent = nullptr);
    [[nodiscard]] Metadata metadata() const;

private:
    void addRow(const QString& key, const QString& value);
    void check();

    QTableWidget* m_table;
    QToolButton* m_remove;
    QLabel* m_problem;
    QDialogButtonBox* m_buttons;
};

} // namespace loom::ui
