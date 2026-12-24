#pragma once

#include "color_operations/ColorCounting.h"
#include "colors/ColorScience.h"
#include "document/Document.h"
#include "ui/features/ColorTask.h"

#include <QAbstractTableModel>
#include <QTimer>
#include <QWidget>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

class QAction;
class QComboBox;
class QLabel;
class QTableView;
class QToolButton;

namespace loom::ui {

class FeatureHost;

/// The most frequent colours of a design. Sorting is done here: a proxy model
/// would be slow for thousands of rows.
class ColorTableModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { ColorColumn, PixelsColumn, ShareColumn, AreaColumn, LabColumn, ColumnCount };
    /// A table longer than this is of no use to anybody. The CSV file has all.
    static constexpr std::size_t kMaxRows = 10000;

    using QAbstractTableModel::QAbstractTableModel;

    void setStatistics(const ColorStatistics* statistics);
    void setProperties(const DesignProperties& properties);
    [[nodiscard]] Rgba8 colorAt(int row) const { return m_rows[static_cast<std::size_t>(row)].color; }

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    void sort(int column, Qt::SortOrder order) override;

private:
    struct Row {
        Rgba8 color;
        std::uint64_t pixels = 0;
        Lab lab;
    };
    void sortRows();

    std::vector<Row> m_rows;
    std::uint64_t m_total = 0;
    DesignProperties m_properties;
    int m_sortColumn = PixelsColumn;
    Qt::SortOrder m_sortOrder = Qt::DescendingOrder;
};

/// The dominant colours as one bar. Click picks a colour.
class DominantColorBar final : public QWidget {
    Q_OBJECT

public:
    explicit DominantColorBar(QWidget* parent = nullptr);
    void setColors(const std::vector<ColorCount>& colors);
    [[nodiscard]] const std::vector<ColorCount>& colors() const { return m_colors; }

Q_SIGNALS:
    void picked(loom::Rgba8 color);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    /// Left edge of a segment; that of the one after the last is the width.
    [[nodiscard]] int edge(std::size_t index) const;
    [[nodiscard]] const ColorCount* at(int x) const;

    std::vector<ColorCount> m_colors;
    std::uint64_t m_total = 0;
};

class HistogramView final : public QWidget {
    Q_OBJECT

public:
    explicit HistogramView(QWidget* parent = nullptr);
    void setValues(std::vector<std::uint64_t> values, const QColor& color);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    std::vector<std::uint64_t> m_values;
    QColor m_color;
};

/// What to do with colours chosen in the table.
struct ColorPanelActions {
    std::function<void(const std::vector<Rgba8>&, CountedPixels)> replace;
    std::function<void(Rgba8)> select;
    std::function<bool()> canSelect;
};

/// Counts the colours of the current design whenever it is visible and the
/// design has changed.
class ColorStatisticsPanel final : public QWidget {
    Q_OBJECT

public:
    ColorStatisticsPanel(FeatureHost& host, ColorPanelActions actions, QWidget* parent = nullptr);

    /// Null while there is no document or the first result is not there yet.
    [[nodiscard]] const ColorStatistics* statistics() const { return m_shown.get(); }
    [[nodiscard]] bool isUpToDate() const;
    /// Writes all colours in the background.
    void exportCsv(const QString& path);

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct CacheEntry {
        UndoStack::StateId state = 0;
        LayerId layer = 0;
        std::shared_ptr<const ColorStatistics> statistics;
    };

    [[nodiscard]] CountedPixels source() const;
    [[nodiscard]] std::vector<Rgba8> selectedColors() const;
    void refresh();
    void show(std::shared_ptr<const ColorStatistics> statistics);
    void showHistogram();
    void askForCsvFile();

    FeatureHost& m_host;
    ColorPanelActions m_actions;
    ColorTableModel* m_model;
    QComboBox* m_source;
    QLabel* m_summary;
    DominantColorBar* m_dominant;
    QTableView* m_table;
    QComboBox* m_channel;
    HistogramView* m_histogram;
    QToolButton* m_export;
    QAction* m_replace;
    QAction* m_select;
    std::shared_ptr<const ColorStatistics> m_shown;
    std::map<CountedPixels, CacheEntry> m_cache; ///< of the current document
    QTimer m_delay;
    ColorTask m_count;
    bool m_exporting = false;
};

/// All colours as comma-separated values with a header line.
[[nodiscard]] QByteArray statisticsCsv(const ColorCounts& counts, const DesignProperties& properties);

} // namespace loom::ui
