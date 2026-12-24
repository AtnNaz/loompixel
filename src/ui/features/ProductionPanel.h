#pragma once

#include "production/ProductionAnalysis.h"
#include "production/ProductionData.h"
#include "ui/features/ColorTask.h"
#include "ui/features/ProductionProfiles.h"

#include <QList>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QTableWidget;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace loom {
class DocumentSession;
}

namespace loom::ui {

class FeatureHost;
class NumberEdit;

/// Construction, yarns and order of the current design, and the consumption
/// that follows from them. Every accepted input is one undo step.
class ProductionPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ProductionPanel(FeatureHost& host, QWidget* parent = nullptr);

    void askForCsvFile();
    void exportCsv(const QString& path);

    /// Whether the results belong to the present state of the design.
    [[nodiscard]] bool isUpToDate() const;
    [[nodiscard]] const production::ProductionResult& result() const { return m_result; }
    [[nodiscard]] const production::ProductionData& data() const { return m_data; }
    [[nodiscard]] const QList<ProductionProfile>& profiles() const { return m_profiles; }

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* createYarnPage();
    QWidget* createConstructionPage();
    QWidget* createResultPage();
    NumberEdit* createNumber(const char* key);
    void addNumber(QFormLayout& form, const char* key);
    QComboBox* addYarnChoice(QFormLayout& form, const QString& label, production::YarnId production::ProductionData::*member,
                             const char* undoName);

    /// Changes the data of the design as one undo step. `undoName` is English.
    void edit(const std::string& undoName, const std::function<void(production::ProductionData&)>& change);
    void setSession(DocumentSession* session);
    void refresh();
    void count();
    void showInputs();
    void showYarns();
    void showColors();
    void showResults();
    void showFormula();
    void yarnCellEdited(int row, int column);
    void addYarn();
    void removeYarn();
    void assignYarn(int row, production::YarnId yarn);
    void fillYarnChoice(QComboBox& box, const QString& none) const;

    void runOnProfiles(std::function<Status()> work, const QString& done);
    void rebuildProfileMenu();
    void saveAsProfile();

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    production::ProductionData m_data;
    std::optional<production::Measurement> m_measurement;
    production::ProductionResult m_result;
    bool m_stale = true;    ///< the pixels changed since the last count
    std::string m_countedPile; ///< the frames that m_measurement is about
    bool m_loading = false; ///< widgets are being filled
    std::vector<production::Yarn> m_shownYarns;
    std::vector<production::MeasuredColor> m_shownColors;
    QSet<QString> m_expanded; ///< groups open in the results

    QToolButton* m_profileButton = nullptr;
    QMenu* m_profileMenu = nullptr;
    QToolButton* m_export = nullptr;
    QLabel* m_problem = nullptr;
    QTabWidget* m_pages = nullptr;
    QTableWidget* m_yarns = nullptr;
    QToolButton* m_removeYarn = nullptr;
    QLineEdit* m_currency = nullptr;
    QTableWidget* m_colors = nullptr;
    QLabel* m_colorHint = nullptr;
    QFormLayout* m_form = nullptr;
    QComboBox* m_construction = nullptr;
    QComboBox* m_tuftSource = nullptr;
    QComboBox* m_tuftUnit = nullptr;
    QWidget* m_tuftRow = nullptr;
    QComboBox* m_lengthMethod = nullptr;
    QComboBox* m_warpYarn = nullptr;
    QComboBox* m_weftYarn = nullptr;
    QPlainTextEdit* m_notes = nullptr;
    std::map<std::string, NumberEdit*> m_numbers;
    QTreeWidget* m_results = nullptr;
    QLabel* m_formula = nullptr;
    QLabel* m_warnings = nullptr;

    QList<ProductionProfile> m_profiles;
    QTimer m_refreshSoon; ///< widgets cannot be replaced inside their own signals
    QTimer m_countSoon;
    ColorTask m_count;
    bool m_exporting = false;
    ColorTask m_files;
};

} // namespace loom::ui
