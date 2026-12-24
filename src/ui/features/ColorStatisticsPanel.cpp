#include "ui/features/ColorStatisticsPanel.h"

#include "files/SaveFile.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"

#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHelpEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QTableView>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QString hexOf(Rgba8 color) { return QString::fromStdString(toHex(color)); }

QString percent(std::uint64_t part, std::uint64_t total)
{
    const double value = total == 0 ? 0.0 : 100.0 * double(part) / double(total);
    const QLocale locale;
    return part > 0 && value < 0.01 ? u"< "_s + locale.toString(0.01, 'f', 2) + u" %"_s
                                    : locale.toString(value, 'f', 2) + u" %"_s;
}

/// Physical area of one pixel in the design's unit, squared.
double pixelArea(const DesignProperties& p)
{
    return pixelsToLength(1.0, p.pixelsPerInchX, p.unit) * pixelsToLength(1.0, p.pixelsPerInchY, p.unit);
}

QString squareUnit(LengthUnit unit)
{
    const std::string_view symbol = unitSymbol(unit);
    return QLatin1StringView(symbol.data(), static_cast<qsizetype>(symbol.size())) + QString(QChar(0x00B2));
}

} // namespace

// ---------------------------------------------------------- ColorTableModel

void ColorTableModel::setStatistics(const ColorStatistics* statistics)
{
    beginResetModel();
    m_rows.clear();
    m_total = 0;
    if (statistics) {
        const std::vector<ColorCount>& colors = statistics->counts.colors;
        m_total = statistics->counts.total();
        m_rows.reserve(std::min(colors.size(), kMaxRows));
        for (std::size_t i = 0; i < std::min(colors.size(), kMaxRows); ++i)
            m_rows.push_back({colors[i].color, colors[i].pixels, toLab(colors[i].color)});
        sortRows();
    }
    endResetModel();
}

void ColorTableModel::setProperties(const DesignProperties& properties)
{
    if (properties == m_properties)
        return;
    m_properties = properties;
    if (!m_rows.empty())
        Q_EMIT dataChanged(index(0, AreaColumn), index(rowCount() - 1, AreaColumn));
}

int ColorTableModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

int ColorTableModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant ColorTableModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
        return {};
    const Row& row = m_rows[static_cast<std::size_t>(index.row())];
    if (role == Qt::TextAlignmentRole && index.column() != ColorColumn && index.column() != LabColumn)
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    if (role == Qt::DecorationRole && index.column() == ColorColumn)
        return toQColor({row.color.r, row.color.g, row.color.b, 255});
    if (role != Qt::DisplayRole)
        return {};
    const QLocale locale;
    switch (index.column()) {
    case ColorColumn: return hexOf(row.color);
    case LabColumn:
        return u"%1 / %2 / %3"_s.arg(locale.toString(row.lab.l, 'f', 1), locale.toString(row.lab.a, 'f', 1),
                                     locale.toString(row.lab.b, 'f', 1));
    case PixelsColumn: return locale.toString(static_cast<qulonglong>(row.pixels));
    case ShareColumn: return percent(row.pixels, m_total);
    case AreaColumn:
        return u"%1 %2"_s.arg(locale.toString(double(row.pixels) * pixelArea(m_properties), 'f',
                                              m_properties.unit == LengthUnit::Meter ? 6 : 2),
                              squareUnit(m_properties.unit));
    default: return {};
    }
}

QVariant ColorTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case ColorColumn: return tr("Colour");
    case LabColumn: return tr("L / a / b");
    case PixelsColumn: return tr("Pixels");
    case ShareColumn: return tr("Share");
    case AreaColumn: return tr("Area");
    default: return {};
    }
}

void ColorTableModel::sort(int column, Qt::SortOrder order)
{
    m_sortColumn = column;
    m_sortOrder = order;
    beginResetModel();
    sortRows();
    endResetModel();
}

void ColorTableModel::sortRows()
{
    const auto arrange = [&](auto less) {
        std::stable_sort(m_rows.begin(), m_rows.end(), [&](const Row& x, const Row& y) {
            return m_sortOrder == Qt::AscendingOrder ? less(x, y) : less(y, x);
        });
    };
    if (m_sortColumn == ColorColumn)
        arrange([](const Row& x, const Row& y) { return toHex(x.color) < toHex(y.color); });
    else if (m_sortColumn == LabColumn)
        arrange([](const Row& x, const Row& y) { return x.lab.l < y.lab.l; });
    else
        arrange([](const Row& x, const Row& y) { return x.pixels < y.pixels; });
}

// --------------------------------------------------------- DominantColorBar

DominantColorBar::DominantColorBar(QWidget* parent) : QWidget(parent) { setFixedHeight(22); }

void DominantColorBar::setColors(const std::vector<ColorCount>& colors)
{
    m_colors = colors;
    m_total = 0;
    for (const ColorCount& entry : colors)
        m_total += entry.pixels;
    update();
}

int DominantColorBar::edge(std::size_t index) const
{
    std::uint64_t before = 0;
    for (std::size_t i = 0; i < index; ++i)
        before += m_colors[i].pixels;
    return m_total == 0 ? 0 : static_cast<int>(std::lround(double(before) / double(m_total) * width()));
}

const ColorCount* DominantColorBar::at(int x) const
{
    for (std::size_t i = 0; i < m_colors.size(); ++i) {
        if (x >= edge(i) && x < edge(i + 1))
            return &m_colors[i];
    }
    return nullptr;
}

bool DominantColorBar::event(QEvent* event)
{
    if (event->type() != QEvent::ToolTip)
        return QWidget::event(event);
    auto* help = static_cast<QHelpEvent*>(event);
    if (const ColorCount* entry = at(help->pos().x()))
        QToolTip::showText(help->globalPos(),
                           tr("%1 and similar colours: %2").arg(hexOf(entry->color), percent(entry->pixels, m_total)), this);
    else
        QToolTip::hideText();
    return true;
}

void DominantColorBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    for (std::size_t i = 0; i < m_colors.size(); ++i) {
        const Rgba8 color = m_colors[i].color;
        painter.fillRect(QRect(edge(i), 0, edge(i + 1) - edge(i), height()), toQColor({color.r, color.g, color.b, 255}));
    }
    painter.setPen(QWidget::palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void DominantColorBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (const ColorCount* entry = at(event->position().toPoint().x()))
        Q_EMIT picked(entry->color);
}

// ------------------------------------------------------------ HistogramView

HistogramView::HistogramView(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(56);
}

void HistogramView::setValues(std::vector<std::uint64_t> values, const QColor& color)
{
    m_values = std::move(values);
    m_color = color;
    update();
}

bool HistogramView::event(QEvent* event)
{
    if (event->type() != QEvent::ToolTip || m_values.empty())
        return QWidget::event(event);
    auto* help = static_cast<QHelpEvent*>(event);
    const auto bin = static_cast<std::size_t>(
        std::clamp(help->pos().x() * static_cast<int>(m_values.size()) / std::max(1, width()), 0,
                   static_cast<int>(m_values.size()) - 1));
    QToolTip::showText(help->globalPos(),
                       tr("Value %1: %2 pixels")
                           .arg(QString::number(bin), QLocale().toString(static_cast<qulonglong>(m_values[bin]))),
                       this);
    return true;
}

void HistogramView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QPalette colors = QWidget::palette();
    painter.fillRect(rect(), colors.color(QPalette::Base));
    const std::uint64_t highest = m_values.empty() ? 0 : *std::max_element(m_values.begin(), m_values.end());
    const double step = double(width()) / double(std::max<std::size_t>(1, m_values.size()));
    for (std::size_t i = 0; i < m_values.size(); ++i) {
        if (m_values[i] == 0)
            continue;
        // The square root keeps small areas visible beside a large ground.
        const double tall = std::max(1.0, std::sqrt(double(m_values[i]) / double(highest)) * (height() - 4));
        painter.fillRect(QRectF(double(i) * step, height() - 1 - tall, std::max(step, 1.0), tall), m_color);
    }
    painter.setPen(colors.color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

// ----------------------------------------------------- ColorStatisticsPanel

ColorStatisticsPanel::ColorStatisticsPanel(FeatureHost& host, ColorPanelActions actions, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_actions(std::move(actions))
    , m_model(new ColorTableModel(this))
    , m_source(new QComboBox)
    , m_summary(new QLabel)
    , m_dominant(new DominantColorBar)
    , m_table(new QTableView)
    , m_channel(new QComboBox)
    , m_histogram(new HistogramView)
    , m_export(new QToolButton)
    , m_replace(new QAction(tr("Replace…"), this))
    , m_select(new QAction(tr("Select in Design"), this))
    , m_count(this)
{
    m_source->setObjectName(u"colorStatistics.source"_s);
    m_source->addItem(tr("Whole design"), static_cast<int>(CountedPixels::Design));
    m_source->addItem(tr("Current layer"), static_cast<int>(CountedPixels::Layer));
    m_source->addItem(tr("Selection"), static_cast<int>(CountedPixels::Selection));
    m_summary->setObjectName(u"colorStatistics.summary"_s);
    m_summary->setWordWrap(true);
    m_channel->setObjectName(u"colorStatistics.channel"_s);
    m_channel->addItems({tr("Lightness"), tr("Red"), tr("Green"), tr("Blue")});
    m_histogram->setToolTip(tr("Pixels by value. The height follows the square root of the number."));
    m_export->setText(tr("Export CSV…"));

    m_table->setObjectName(u"colorStatistics.table"_s);
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(ColorTableModel::PixelsColumn, Qt::DescendingOrder);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 6);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setMinimumHeight(90);

    auto* copy = new QAction(tr("Copy Value"), this);
    m_replace->setObjectName(u"colorStatistics.replace"_s);
    m_select->setObjectName(u"colorStatistics.select"_s);
    copy->setObjectName(u"colorStatistics.copy"_s);
    m_table->addActions({m_replace, m_select, copy});
    m_table->setContextMenuPolicy(Qt::ActionsContextMenu);

    auto* top = new QHBoxLayout;
    top->addWidget(m_source, 1);
    top->addWidget(m_export);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_summary);
    layout->addWidget(m_dominant);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_channel);
    layout->addWidget(m_histogram);

    // Drawing goes on in quick strokes; count when there is a pause.
    m_delay.setSingleShot(true);
    m_delay.setInterval(250);
    connect(&m_delay, &QTimer::timeout, this, &ColorStatisticsPanel::refresh);
    connect(m_source, &QComboBox::currentIndexChanged, this, &ColorStatisticsPanel::refresh);
    connect(m_channel, &QComboBox::currentIndexChanged, this, &ColorStatisticsPanel::showHistogram);
    connect(m_export, &QToolButton::clicked, this, &ColorStatisticsPanel::askForCsvFile);
    connect(m_dominant, &DominantColorBar::picked, this, [this](Rgba8 color) { m_host.editor().setColor(color); });
    connect(m_table, &QTableView::clicked, this,
            [this](const QModelIndex& index) { m_host.editor().setColor(m_model->colorAt(index.row())); });
    connect(m_replace, &QAction::triggered, this, [this] {
        if (const std::vector<Rgba8> colors = selectedColors(); !colors.empty())
            m_actions.replace(colors, source());
    });
    connect(m_select, &QAction::triggered, this, [this] {
        if (const std::vector<Rgba8> colors = selectedColors(); !colors.empty())
            m_actions.select(colors.front());
    });
    connect(copy, &QAction::triggered, this, [this] {
        QStringList values;
        for (const Rgba8 color : selectedColors())
            values << hexOf(color);
        if (!values.isEmpty())
            QGuiApplication::clipboard()->setText(values.join(u'\n'));
    });

    m_host.onSessionChanged(this, [this](DocumentSession* session) {
        m_count.cancel();
        m_cache.clear();
        if (session)
            m_model->setProperties(session->document().state().properties);
        show(nullptr);
        refresh();
    });
    m_host.onDocumentChanged(this, [this](DocumentSession& session, const DocumentChange& change) {
        if (change.properties)
            m_model->setProperties(session.document().state().properties);
        if (!change.pixels.isEmpty() || change.canvasSize || change.layers || change.selection || change.history)
            m_delay.start();
    });
}

CountedPixels ColorStatisticsPanel::source() const { return static_cast<CountedPixels>(m_source->currentData().toInt()); }

std::vector<Rgba8> ColorStatisticsPanel::selectedColors() const
{
    std::vector<Rgba8> colors;
    for (const QModelIndex& index : m_table->selectionModel()->selectedRows())
        colors.push_back(m_model->colorAt(index.row()));
    return colors;
}

void ColorStatisticsPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    m_select->setVisible(m_actions.canSelect());
    refresh();
}

bool ColorStatisticsPanel::isUpToDate() const
{
    const DocumentSession* session = m_host.currentSession();
    const auto entry = m_cache.find(source());
    return session && m_shown && entry != m_cache.end() && entry->second.statistics == m_shown
        && entry->second.state == session->document().stateId()
        && entry->second.layer == session->document().state().activeLayer;
}

void ColorStatisticsPanel::refresh()
{
    DocumentSession* session = m_host.currentSession();
    if (!session || !isVisible() || session->document().isEditing())
        return; // comes back when shown, or when the stroke ends
    const Document& document = session->document();
    const CountedPixels wanted = source();
    CacheEntry entry{document.stateId(), document.state().activeLayer, nullptr};
    if (const auto known = m_cache.find(wanted);
        known != m_cache.end() && known->second.state == entry.state && known->second.layer == entry.layer) {
        m_count.cancel();
        show(known->second.statistics);
        return;
    }
    m_summary->setText(tr("Counting colours…"));
    using Shared = std::shared_ptr<const ColorStatistics>;
    m_count.start<Shared>(
        [state = document.snapshot(), wanted](const OperationContext& context) -> Result<Shared> {
            Result<ColorStatistics> result = analyzeColors(state, wanted, context);
            if (!result)
                return result.error();
            return Shared(std::make_shared<const ColorStatistics>(std::move(result).value()));
        },
        [this, wanted, entry](Result<Shared> result) mutable {
            if (!result) {
                show(nullptr);
                m_summary->setText(engineText(result.error().message));
                return;
            }
            entry.statistics = result.value();
            m_cache[wanted] = entry;
            show(entry.statistics);
        });
}

void ColorStatisticsPanel::show(std::shared_ptr<const ColorStatistics> statistics)
{
    if (statistics && statistics == m_shown) {
        // Only the summary may have been replaced by "Counting".
    } else {
        m_shown = std::move(statistics);
        m_model->setStatistics(m_shown.get());
        m_dominant->setColors(m_shown ? m_shown->dominant : std::vector<ColorCount>{});
        for (const int column : {ColorTableModel::ColorColumn, ColorTableModel::PixelsColumn, ColorTableModel::ShareColumn,
                                 ColorTableModel::AreaColumn})
            m_table->resizeColumnToContents(column);
        showHistogram();
    }
    m_export->setEnabled(m_shown && !m_exporting);
    if (!m_shown) {
        m_summary->setText(m_host.currentSession() ? QString() : tr("No document"));
        return;
    }
    const QLocale locale;
    const ColorCounts& counts = m_shown->counts;
    QStringList parts;
    parts << tr("Colours: %1").arg(locale.toString(static_cast<qulonglong>(counts.colors.size())))
          << tr("Pixels: %1").arg(locale.toString(static_cast<qulonglong>(counts.total())));
    if (counts.transparent > 0)
        parts << tr("Transparent: %1").arg(percent(counts.transparent, counts.total()));
    QString text = parts.join(u"   "_s);
    if (counts.colors.size() > ColorTableModel::kMaxRows)
        text += u'\n' + tr("The table shows the %1 most frequent ones.").arg(locale.toString(int(ColorTableModel::kMaxRows)));
    m_summary->setText(text);
}

void ColorStatisticsPanel::showHistogram()
{
    if (!m_shown) {
        m_histogram->setValues({}, {});
        return;
    }
    const auto draw = [this](const auto& values, const QColor& color) {
        m_histogram->setValues({values.begin(), values.end()}, color);
    };
    switch (m_channel->currentIndex()) {
    case 1: draw(m_shown->red, QColor(0xD0, 0x40, 0x40)); break;
    case 2: draw(m_shown->green, QColor(0x38, 0x98, 0x48)); break;
    case 3: draw(m_shown->blue, QColor(0x40, 0x68, 0xD8)); break;
    default: draw(m_shown->lightness, QWidget::palette().color(QPalette::Text)); break;
    }
}

void ColorStatisticsPanel::askForCsvFile()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export Colour Statistics"),
                                                      m_host.lastDirectory() + u"/colours.csv"_s,
                                                      tr("Comma-separated values (*.csv)"));
    if (path.isEmpty())
        return;
    m_host.rememberDirectory(path);
    exportCsv(path);
}

void ColorStatisticsPanel::exportCsv(const QString& path)
{
    const DocumentSession* session = m_host.currentSession();
    if (!m_shown || !session || m_exporting)
        return;
    m_export->setEnabled(false);
    m_exporting = true;
    m_host.fileTasks().runTask( // quitting waits for file tasks
        tr("Exporting %1").arg(QFileInfo(path).fileName()), this,
        [statistics = m_shown, properties = session->document().state().properties, path]() -> Status {
            SaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(statisticsCsv(statistics->counts, properties)) < 0
                || !file.commit())
                return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
            return okStatus();
        },
        [this, path](const Status& status) {
            m_exporting = false;
            m_export->setEnabled(m_shown != nullptr);
            const QString name = QFileInfo(path).fileName();
            if (status)
                m_host.showStatus(tr("Exported %1").arg(name));
            else
                m_host.showError(tr("“%1” could not be written.").arg(name), engineText(status.error().message));
        });
}

QByteArray statisticsCsv(const ColorCounts& counts, const DesignProperties& properties)
{
    const std::string_view unit = unitSymbol(properties.unit);
    const double area = pixelArea(properties);
    const double share = counts.total() == 0 ? 0.0 : 100.0 / double(counts.total());
    QByteArray text = "colour,red,green,blue,alpha,L,a,b,pixels,percent,area_";
    text.append(unit.data(), static_cast<qsizetype>(unit.size())).append("2\r\n");
    text.reserve(text.size() + static_cast<qsizetype>(counts.colors.size()) * 90);
    // QByteArray::number() does not depend on the locale: always a point.
    for (const ColorCount& entry : counts.colors) {
        const Rgba8 c = entry.color;
        const Lab lab = toLab(c);
        text += QByteArray::fromStdString(toHex(c));
        for (const int value : {int(c.r), int(c.g), int(c.b), int(c.a)})
            text.append(',').append(QByteArray::number(value));
        for (const double value : {lab.l, lab.a, lab.b})
            text.append(',').append(QByteArray::number(value, 'f', 3));
        text.append(',').append(QByteArray::number(static_cast<qulonglong>(entry.pixels)));
        text.append(',').append(QByteArray::number(double(entry.pixels) * share, 'f', 6));
        text.append(',').append(QByteArray::number(double(entry.pixels) * area, 'f', 6)).append("\r\n");
    }
    return text;
}

} // namespace loom::ui
