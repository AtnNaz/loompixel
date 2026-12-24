#pragma once

#include "textile/Harness.h"
#include "textile/TextileData.h"

#include <QDialog>
#include <QTimer>

#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace loom::ui {

class TextileWorkspace;

/// A small picture of a harness: every end of the cloth from left to right over the
/// hook that lifts it.
class HarnessView final : public QWidget {
    Q_OBJECT

public:
    explicit HarnessView(QWidget* parent = nullptr);
    void setPlan(const HarnessPlan& plan);
    /// Marks a hook and all its ends; nothing marks none.
    void setMarkedHook(std::optional<int> hook);
    [[nodiscard]] QSize sizeHint() const override { return {520, 150}; }

Q_SIGNALS:
    void endClicked(int end);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    HarnessMap m_map{HarnessPlan{}};
    std::vector<HarnessSection::Kind> m_kinds;
    std::optional<int> m_marked;
};

/// Edits which hooks lift which ends, and looks them up in both directions.
class HarnessDialog final : public QDialog {
    Q_OBJECT

public:
    HarnessDialog(TextileWorkspace& workspace, int designEnds, QWidget* parent);

    /// Nothing if the design is to have no plan.
    [[nodiscard]] const std::optional<HarnessPlan>& plan() const { return m_result; }

private:
    [[nodiscard]] QWidget* createSections();
    [[nodiscard]] QWidget* createReserved();
    [[nodiscard]] QWidget* createLookup();
    void showSections();
    void showReserved();
    void showLibrary();
    void refresh();
    void lookUpEnd();
    void lookUpHook();
    void saveToLibrary();
    void deleteFromLibrary();

    TextileWorkspace& m_workspace;
    int m_designEnds;
    HarnessPlan m_plan;
    std::optional<HarnessPlan> m_result;

    QComboBox* m_library;
    QLineEdit* m_name;
    QSpinBox* m_hooks;
    QTableWidget* m_sections;
    QTableWidget* m_reserved;
    HarnessView* m_view;
    QSpinBox* m_end = nullptr;
    QSpinBox* m_hook = nullptr;
    QLabel* m_found = nullptr;
    QLabel* m_summary;
    QListWidget* m_findings;
    QPushButton* m_ok = nullptr;
    QTimer m_delay;
};

} // namespace loom::ui
