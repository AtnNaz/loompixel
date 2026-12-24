#include "ui/features/PileDialog.h"

#include "ui/ColorPanel.h"
#include "ui/EngineText.h"
#include "ui/GeneratedNames.h"
#include "ui/features/TextileWorkspace.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr double kMinScale = 1.0 / 64.0;
constexpr double kMaxScale = 48.0;
constexpr std::size_t kMaxListedGroups = 500;

enum ColorColumn { DesignColumn, YarnColumn, FrameColumn, PileColumn, HeightColumn, ColorColumns };
enum PileChoice { CutChoice, LoopChoice, NoPileChoice };

QString hexOf(Rgba8 color) { return QString::fromStdString(toHex(color)); }

QIcon swatch(Rgba8 color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(toQColor(color));
    return pixmap;
}

/// The colours of a frame side by side, as they lie across the carpet.
QIcon frameIcon(const PileFrame& frame)
{
    QPixmap pixmap(64, 16);
    QPainter painter(&pixmap);
    const int threads = std::max(1, sequenceLength(frame.colors));
    double x = 0.0;
    for (const ThreadGroup& group : frame.colors) {
        const double width = 64.0 * group.count / threads;
        painter.fillRect(QRectF(x, 0, width + 1.0, 16), toQColor(group.color));
        x += width;
    }
    return pixmap;
}

} // namespace

// ------------------------------------------------------------------- PileView

PileView::PileView(QWidget* parent) : QAbstractScrollArea(parent)
{
    setObjectName(u"pileView"_s);
    viewport()->setCursor(Qt::OpenHandCursor);
    setMinimumSize(260, 200);
}

void PileView::setCarpet(const DocumentState& design, const PileCarpet& carpet, PlanPtr plan)
{
    m_design = design;
    m_carpet = carpet;
    m_plan = std::move(plan);
    m_place.reset();
    if (m_fits)
        fit();
    updateBars();
    viewport()->update();
}

void PileView::setLook(PileLook look, int onlyFrame)
{
    m_look = look;
    m_onlyFrame = onlyFrame;
    viewport()->update();
}

double PileView::tuftHeight() const
{
    const DesignProperties& p = m_design.properties;
    const double aspect = p.pixelsPerInchX * m_carpet.tuftsPerPixelX / (p.pixelsPerInchY * m_carpet.tuftsPerPixelY);
    return m_scale * std::clamp(aspect, 0.05, 20.0);
}

void PileView::setScale(double scale)
{
    m_fits = false;
    zoomAt(QRectF(viewport()->rect()).center(), scale / m_scale);
}

void PileView::zoomAt(QPointF position, double factor)
{
    const double next = std::clamp(m_scale * factor, kMinScale, kMaxScale);
    const double applied = next / m_scale;
    const double x = (horizontalScrollBar()->value() + position.x()) * applied - position.x();
    const double y = (verticalScrollBar()->value() + position.y()) * applied - position.y();
    m_scale = next;
    updateBars();
    horizontalScrollBar()->setValue(static_cast<int>(std::lround(x)));
    verticalScrollBar()->setValue(static_cast<int>(std::lround(y)));
    viewport()->update();
}

void PileView::fit()
{
    m_fits = true;
    if (!m_plan)
        return;
    const double perTuft = tuftHeight() / m_scale;
    const Size tufts = m_plan->tufts();
    m_scale = std::clamp(std::min(double(viewport()->width()) / tufts.width, viewport()->height() / (tufts.height * perTuft)), kMinScale, kMaxScale);
    updateBars();
    viewport()->update();
}

void PileView::updateBars()
{
    if (!m_plan)
        return;
    const auto set = [](QScrollBar* bar, double content, int page) {
        bar->setPageStep(page);
        bar->setSingleStep(24);
        bar->setRange(0, std::max(0, static_cast<int>(std::ceil(content)) - page));
    };
    set(horizontalScrollBar(), m_plan->tufts().width * m_scale, viewport()->width());
    set(verticalScrollBar(), m_plan->tufts().height * tuftHeight(), viewport()->height());
}

void PileView::showPlace(const Rect& designPixels)
{
    if (!m_plan)
        return;
    m_place = designPixels;
    if (m_scale < 4.0) {
        m_fits = false;
        m_scale = 8.0;
        updateBars();
    }
    double x = (designPixels.x + designPixels.width / 2.0) * m_carpet.tuftsPerPixelX * m_scale;
    if (m_look == PileLook::Lower && m_onlyFrame == 0)
        x = m_plan->tufts().width * m_scale - x;
    const double y = (designPixels.y + designPixels.height / 2.0) * m_carpet.tuftsPerPixelY * tuftHeight();
    horizontalScrollBar()->setValue(static_cast<int>(x) - viewport()->width() / 2);
    verticalScrollBar()->setValue(static_cast<int>(y) - viewport()->height() / 2);
    viewport()->update();
}

void PileView::paintEvent(QPaintEvent*)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), palette().color(QPalette::Window));
    if (!m_plan)
        return;
    const Size tufts = m_plan->tufts();
    const double high = tuftHeight();
    // A carpet smaller than the view stands in its middle.
    const double left = std::max(0.0, (viewport()->width() - tufts.width * m_scale) / 2.0) - horizontalScrollBar()->value();
    const double top = std::max(0.0, (viewport()->height() - tufts.height * high) / 2.0) - verticalScrollBar()->value();
    const Rect area{std::clamp(static_cast<int>(-left / m_scale), 0, tufts.width - 1), std::clamp(static_cast<int>(-top / high), 0, tufts.height - 1), 0, 0};
    const int right = std::min(tufts.width, static_cast<int>(std::ceil((viewport()->width() - left) / m_scale)) + 1);
    const int bottom = std::min(tufts.height, static_cast<int>(std::ceil((viewport()->height() - top) / high)) + 1);
    // At small scales one tuft stands for its neighbours.
    const int stepX = std::max(1, static_cast<int>(1.0 / m_scale));
    const int stepY = std::max(1, static_cast<int>(1.0 / high));
    const int columns = (right - area.x + stepX - 1) / stepX;
    const int rows = (bottom - area.y + stepY - 1) / stepY;
    if (columns <= 0 || rows <= 0)
        return;
    QImage image(columns, rows, QImage::Format_RGBA8888);
    std::vector<Rgba8> line(static_cast<std::size_t>(right - area.x));
    for (int row = 0; row < rows; ++row) {
        renderPile(m_design, m_carpet, *m_plan, m_look, m_onlyFrame, {area.x, area.y + row * stepY, right - area.x, 1}, line.data(), right - area.x);
        auto* out = reinterpret_cast<Rgba8*>(image.scanLine(row));
        for (int column = 0; column < columns; ++column)
            out[column] = line[static_cast<std::size_t>(column) * static_cast<std::size_t>(stepX)];
    }
    painter.drawImage(QRectF(left + area.x * m_scale, top + area.y * high, columns * stepX * m_scale, rows * stepY * high), image);
    if (m_scale >= 8.0 && high >= 8.0) {
        painter.setPen(QPen(QColor(0, 0, 0, 60), 1));
        for (int x = area.x; x <= right; ++x)
            painter.drawLine(QPointF(left + x * m_scale, top + area.y * high), QPointF(left + x * m_scale, top + bottom * high));
        for (int y = area.y; y <= bottom; ++y)
            painter.drawLine(QPointF(left + area.x * m_scale, top + y * high), QPointF(left + right * m_scale, top + y * high));
    }
    if (m_place) {
        QRectF place(m_place->x * m_carpet.tuftsPerPixelX * m_scale, m_place->y * m_carpet.tuftsPerPixelY * high,
                     m_place->width * m_carpet.tuftsPerPixelX * m_scale, m_place->height * m_carpet.tuftsPerPixelY * high);
        if (m_look == PileLook::Lower && m_onlyFrame == 0)
            place.moveLeft(tufts.width * m_scale - place.right());
        place.translate(left, top);
        painter.setPen(QPen(Qt::black, 4));
        painter.drawRect(place.adjusted(-3, -3, 3, 3));
        painter.setPen(QPen(Qt::yellow, 2));
        painter.drawRect(place.adjusted(-3, -3, 3, 3));
    }
}

void PileView::resizeEvent(QResizeEvent* event)
{
    QAbstractScrollArea::resizeEvent(event);
    if (m_fits)
        fit();
    else
        updateBars();
}

void PileView::wheelEvent(QWheelEvent* event)
{
    m_fits = false;
    zoomAt(event->position(), std::pow(1.0015, event->angleDelta().y()));
    event->accept();
}

void PileView::mousePressEvent(QMouseEvent* event) { m_drag = event->position().toPoint(); }

void PileView::mouseMoveEvent(QMouseEvent* event)
{
    if (!event->buttons().testFlag(Qt::LeftButton))
        return;
    const QPoint now = event->position().toPoint();
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - (now - m_drag).x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() - (now - m_drag).y());
    m_drag = now;
    viewport()->update();
}

// ----------------------------------------------------------------- PileDialog

PileDialog::PileDialog(DocumentState design, PileCarpet carpet, QWidget* parent)
    : QDialog(parent), m_design(std::move(design)), m_carpet(std::move(carpet)), m_frames(new QListWidget), m_name(new QLineEdit),
      m_groups(new QListWidget), m_count(new QSpinBox), m_yarn(new QComboBox), m_colors(new QTableWidget(0, ColorColumns)), m_look(new QComboBox),
      m_view(new PileView), m_findings(new QListWidget), m_task(this), m_arrange(this)
{
    setObjectName(u"pileDialog"_s);
    setWindowTitle(tr("Pile Carpet"));
    auto* pages = new QTabWidget;
    m_pages = pages;
    pages->addTab(createFrames(), tr("Frames"));
    pages->addTab(createColors(), tr("Colours"));
    pages->addTab(createConstruction(), tr("Construction"));
    auto* columns = new QHBoxLayout;
    columns->addWidget(pages, 2);
    columns->addWidget(createPicture(), 3);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    QPushButton* without = buttons->addButton(tr("Without Frames"), QDialogButtonBox::ResetRole);
    without->setObjectName(u"pileNone"_s);
    without->setToolTip(tr("Removes the frames and everything set here from the design."));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(columns, 1);
    layout->addWidget(buttons);
    resize(1080, 720);

    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (const Status valid = checkPileCarpet(m_carpet); !valid) {
            showProblem(valid.error().message); // nothing that was entered is lost
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(without, &QPushButton::clicked, this, [this] {
        m_carpet = {};
        accept();
    });
    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, &PileDialog::calculate);
    showFrames(0);
    showLooks();
    calculate();
}

QWidget* PileDialog::createFrames()
{
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel(tr("A frame has one pile thread for every tuft across the carpet. The first frame with the right yarn makes a tuft; "
                               "the threads of the others lie dead in the ground there."));
    note->setWordWrap(true);
    layout->addWidget(note);
    m_frames->setObjectName(u"pileFrames"_s);
    m_frames->setIconSize({64, 16});
    layout->addWidget(m_frames, 1);

    auto* bar = new QHBoxLayout;
    const auto button = [&](QHBoxLayout* row, const QString& name, const QString& text, auto handler) {
        auto* created = new QPushButton(text);
        created->setObjectName(name);
        created->setAutoDefault(false);
        row->addWidget(created);
        connect(created, &QPushButton::clicked, this, handler);
        return created;
    };
    button(bar, u"pileFrameAdd"_s, tr("Add"), [this] {
        if (m_carpet.frames.size() >= PileCarpet::kMaxFrames)
            return;
        const int at = currentFrame() + 1;
        const std::vector<Rgba8> yarns = knownYarns();
        m_carpet.frames.insert(m_carpet.frames.begin() + at, PileFrame{{}, {{yarns.empty() ? kBlack : yarns.front(), 1}}});
        for (PileRule& rule : m_carpet.rules)
            rule.frame += rule.frame >= at ? 1 : 0;
        framesChanged(at);
    });
    button(bar, u"pileFrameRemove"_s, tr("Remove"), [this] {
        const int at = currentFrame();
        if (at < 0)
            return;
        m_carpet.frames.erase(m_carpet.frames.begin() + at);
        for (PileRule& rule : m_carpet.rules)
            rule.frame = rule.frame == at ? -1 : rule.frame > at ? rule.frame - 1 : rule.frame;
        framesChanged(at);
    });
    const auto move = [this](int by) {
        const int from = currentFrame();
        const int to = from + by;
        if (from < 0 || to < 0 || to >= static_cast<int>(m_carpet.frames.size()))
            return;
        std::swap(m_carpet.frames[static_cast<std::size_t>(from)], m_carpet.frames[static_cast<std::size_t>(to)]);
        // Rules that name a frame follow it.
        for (PileRule& rule : m_carpet.rules)
            rule.frame = rule.frame == from ? to : rule.frame == to ? from : rule.frame;
        framesChanged(to);
    };
    button(bar, u"pileFrameUp"_s, tr("Up"), [move] { move(-1); });
    button(bar, u"pileFrameDown"_s, tr("Down"), [move] { move(1); });
    layout->addLayout(bar);
    auto* arrange = new QHBoxLayout;
    button(arrange, u"pileFromDesign"_s, tr("Take Frames from the Design…"), [this] { framesFromDesign(); });
    button(arrange, u"pileJoin"_s, tr("Join Similar Yarns"), [this] {
        if (!m_plan)
            return;
        m_carpet = withJoinedYarns(m_carpet, *m_plan);
        framesChanged(m_frames->currentRow());
    })->setToolTip(tr("Colours that hardly differ, as a scan leaves them, get the yarn of the most frequent one. Then take the frames from the design again."));
    arrange->addStretch();
    layout->addLayout(arrange);

    m_frameEditor = new QWidget;
    auto* form = new QFormLayout(m_frameEditor);
    form->setContentsMargins(0, 0, 0, 0);
    m_name->setObjectName(u"pileFrameName"_s);
    m_name->setMaxLength(static_cast<int>(TextileData::kMaxNameLength));
    form->addRow(tr("Name:"), m_name);
    m_groups->setObjectName(u"pileGroups"_s);
    m_groups->setMinimumHeight(90);
    m_groups->setToolTip(tr("Colours of the threads from the left edge on. They are repeated across the carpet."));
    form->addRow(tr("Threads:"), m_groups);
    m_count->setObjectName(u"pileGroupCount"_s);
    m_count->setRange(1, LiftPlan::kMaxThreads);
    m_count->setKeyboardTracking(false);
    m_yarn->setObjectName(u"pileGroupYarn"_s);
    auto* group = new QHBoxLayout;
    group->addWidget(m_count);
    group->addWidget(m_yarn, 1);
    form->addRow(tr("Selected threads:"), group);
    auto* groupButtons = new QHBoxLayout;
    button(groupButtons, u"pileGroupAdd"_s, tr("Add Threads"), [this] {
        std::vector<ThreadGroup> groups = m_carpet.frames[static_cast<std::size_t>(currentFrame())].colors;
        const int row = std::clamp(m_groups->currentRow(), 0, static_cast<int>(groups.size()) - 1);
        groups.insert(groups.begin() + row + 1, groups[static_cast<std::size_t>(row)]);
        editGroups(std::move(groups), row + 1);
    });
    button(groupButtons, u"pileGroupRemove"_s, tr("Remove Threads"), [this] {
        std::vector<ThreadGroup> groups = m_carpet.frames[static_cast<std::size_t>(currentFrame())].colors;
        const int row = m_groups->currentRow();
        if (row < 0 || row >= static_cast<int>(groups.size()) || groups.size() < 2)
            return;
        groups.erase(groups.begin() + row);
        editGroups(std::move(groups), row);
    });
    form->addRow({}, groupButtons);
    layout->addWidget(m_frameEditor);

    connect(m_frames, &QListWidget::currentRowChanged, this, [this] { showFrame(); });
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString& text) {
        const int at = currentFrame();
        if (at < 0)
            return;
        m_carpet.frames[static_cast<std::size_t>(at)].name = boundedName(text).toStdString();
        showFrames(at);
        showLooks();
    });
    connect(m_groups, &QListWidget::currentRowChanged, this, [this](int row) {
        const int at = currentFrame();
        if (m_loading || at < 0 || row < 0 || row >= static_cast<int>(m_carpet.frames[static_cast<std::size_t>(at)].colors.size()))
            return;
        const ThreadGroup& chosen = m_carpet.frames[static_cast<std::size_t>(at)].colors[static_cast<std::size_t>(row)];
        const QSignalBlocker blocker(m_count);
        m_count->setValue(chosen.count);
        fillYarns(*m_yarn, chosen.color);
    });
    const auto editGroup = [this](auto change) {
        const int at = currentFrame();
        const int row = m_groups->currentRow();
        if (at < 0 || row < 0)
            return;
        std::vector<ThreadGroup> groups = m_carpet.frames[static_cast<std::size_t>(at)].colors;
        if (row >= static_cast<int>(groups.size()))
            return;
        change(groups[static_cast<std::size_t>(row)]);
        editGroups(std::move(groups), row);
    };
    connect(m_count, &QSpinBox::valueChanged, this, [editGroup](int value) { editGroup([value](ThreadGroup& g) { g.count = value; }); });
    connect(m_yarn, &QComboBox::activated, this, [this, editGroup](int index) {
        const std::optional<Rgba8> known = colorFromHex(m_yarn->itemData(index).toString().toStdString());
        editGroup([&](ThreadGroup& g) { g.color = known ? *known : askForYarn(g.color).value_or(g.color); });
    });
    return page;
}

int PileDialog::currentFrame() const
{
    const int row = m_frames->currentRow();
    return row < static_cast<int>(m_carpet.frames.size()) ? row : -1;
}

std::vector<Rgba8> PileDialog::knownYarns() const
{
    std::vector<Rgba8> yarns;
    const auto add = [&yarns](Rgba8 color) {
        if (yarns.size() < 256 && std::find(yarns.begin(), yarns.end(), color) == yarns.end())
            yarns.push_back(color);
    };
    for (const Rgba8 color : m_designColors)
        add(color);
    for (const PileRule& rule : m_carpet.rules) {
        if (rule.yarn)
            add(*rule.yarn);
    }
    for (const PileFrame& frame : m_carpet.frames) {
        for (const ThreadGroup& group : frame.colors)
            add(group.color);
    }
    return yarns;
}

std::optional<Rgba8> PileDialog::askForYarn(Rgba8 start)
{
    const QColor chosen = QColorDialog::getColor(toQColor(start), this, tr("Pile Yarn"));
    if (!chosen.isValid())
        return std::nullopt;
    return Rgba8{static_cast<std::uint8_t>(chosen.red()), static_cast<std::uint8_t>(chosen.green()), static_cast<std::uint8_t>(chosen.blue()), 255};
}

void PileDialog::fillYarns(QComboBox& box, std::optional<Rgba8> chosen) const
{
    const QSignalBlocker blocker(box);
    box.clear();
    for (const Rgba8 color : knownYarns())
        box.addItem(swatch(color), colorLabel(m_design.palette, color), hexOf(color));
    box.addItem(tr("Other colour…"));
    if (chosen)
        box.setCurrentIndex(box.findData(hexOf(*chosen)));
}

void PileDialog::showFrames(int row)
{
    {
        const QSignalBlocker blocker(m_frames);
        m_frames->clear();
        for (std::size_t i = 0; i < m_carpet.frames.size(); ++i) {
            const PileFrame& frame = m_carpet.frames[i];
            const QString number = tr("Frame %1").arg(i + 1);
            new QListWidgetItem(frameIcon(frame), frame.name.empty() ? number : u"%1 – %2"_s.arg(number, QString::fromStdString(frame.name)), m_frames);
        }
        m_frames->setCurrentRow(std::min(row, static_cast<int>(m_carpet.frames.size()) - 1));
    }
    showFrame();
}

void PileDialog::showFrame()
{
    const int at = currentFrame();
    m_frameEditor->setEnabled(at >= 0);
    m_loading = true;
    m_groups->clear();
    if (at < 0) {
        m_name->clear();
    } else {
        const PileFrame& frame = m_carpet.frames[static_cast<std::size_t>(at)];
        if (m_name->text() != QString::fromStdString(frame.name))
            m_name->setText(QString::fromStdString(frame.name));
        for (std::size_t i = 0; i < std::min(frame.colors.size(), kMaxListedGroups); ++i)
            new QListWidgetItem(swatch(frame.colors[i].color), tr("%1 × %2").arg(frame.colors[i].count).arg(colorLabel(m_design.palette, frame.colors[i].color)), m_groups);
        if (frame.colors.size() > kMaxListedGroups) {
            auto* more = new QListWidgetItem(tr("… and %1 more groups").arg(frame.colors.size() - kMaxListedGroups), m_groups);
            more->setFlags(Qt::NoItemFlags);
        }
    }
    m_loading = false;
    if (at >= 0)
        m_groups->setCurrentRow(0);
}

void PileDialog::editGroups(std::vector<ThreadGroup> groups, int row)
{
    const int at = currentFrame();
    if (at < 0)
        return;
    m_carpet.frames[static_cast<std::size_t>(at)].colors = std::move(groups);
    showFrames(at);
    m_groups->setCurrentRow(std::clamp(row, 0, m_groups->count() - 1));
    changed();
}

void PileDialog::framesFromDesign()
{
    QDialog question(this);
    question.setObjectName(u"pileArrange"_s);
    question.setWindowTitle(tr("Take Frames from the Design"));
    auto* frames = new QSpinBox;
    frames->setObjectName(u"arrangeFrames"_s);
    frames->setRange(1, static_cast<int>(PileCarpet::kMaxFrames));
    frames->setValue(m_carpet.machineFrames > 0 ? m_carpet.machineFrames : std::max<int>(1, static_cast<int>(m_carpet.frames.size())));
    auto* narrowest = new QSpinBox;
    narrowest->setObjectName(u"arrangeStripe"_s);
    narrowest->setRange(1, 1000);
    narrowest->setValue(m_narrowest);
    narrowest->setSuffix(tr(" threads"));
    auto* help = new QLabel(tr("If there are more yarns than frames, some frames change their yarn across the carpet. Wider stripes are easier to set up, "
                               "but leave more tufts without their yarn."));
    help->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &question, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &question, &QDialog::reject);
    auto* form = new QFormLayout(&question);
    form->addRow(tr("Frames that can be used:"), frames);
    form->addRow(tr("Narrowest stripe of one yarn:"), narrowest);
    form->addRow(help);
    form->addRow(buttons);
    if (question.exec() != QDialog::Accepted)
        return;
    const int most = frames->value();
    m_narrowest = narrowest->value();
    // Nothing may be changed meanwhile, or accepted without the result.
    m_pages->setEnabled(false);
    m_ok->setEnabled(false);
    m_findings->clear();
    m_findings->addItem(tr("Calculating…"));
    m_arrange.start<std::vector<PileFrame>>(
        [design = m_design, carpet = m_carpet, most, narrowest = m_narrowest](const OperationContext& context) {
            return framesForDesign(design, carpet, most, narrowest, context);
        },
        [this](Result<std::vector<PileFrame>> found) {
            m_pages->setEnabled(true);
            if (!found) {
                m_problem = found.error().message;
                calculate();
                return;
            }
            m_carpet.frames = std::move(found).value();
            for (PileRule& rule : m_carpet.rules)
                rule.frame = -1; // the numbers mean other frames now
            framesChanged(0);
        });
}

QWidget* PileDialog::createColors()
{
    m_colors->setObjectName(u"pileColors"_s);
    m_colors->setHorizontalHeaderLabels({tr("Colour of the design"), tr("Pile yarn"), tr("Frame"), tr("Pile"), tr("Height (mm)")});
    m_colors->setSelectionMode(QAbstractItemView::NoSelection);
    m_colors->verticalHeader()->hide();
    m_colors->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel(tr("A colour of the design is made by the pile yarn of the same colour unless something else is chosen here. A height "
                               "of its own is used for the consumption and the simulation."));
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addWidget(m_colors, 1);
    return page;
}

void PileDialog::showColors()
{
    m_colors->setRowCount(0);
    m_colors->setRowCount(static_cast<int>(m_designColors.size()));
    for (int row = 0; row < m_colors->rowCount(); ++row) {
        const Rgba8 design = m_designColors[static_cast<std::size_t>(row)];
        const PileRule rule = m_carpet.ruleFor(design);
        auto* name = new QTableWidgetItem(swatch(design), colorLabel(m_design.palette, design));
        name->setFlags(Qt::ItemIsEnabled);
        m_colors->setItem(row, DesignColumn, name);
        const auto edit = [this, design](auto change) {
            PileRule next = m_carpet.ruleFor(design);
            change(next);
            m_carpet.setRule(next);
            QMetaObject::invokeMethod(this, [this] { showColors(); }, Qt::QueuedConnection); // not while a box is in use
            changed();
        };
        auto* yarn = new QComboBox;
        yarn->setObjectName(u"pileYarn%1"_s.arg(row));
        fillYarns(*yarn, rule.yarn);
        yarn->setEnabled(rule.yarn.has_value());
        connect(yarn, &QComboBox::activated, this, [this, yarn, edit](int index) {
            if (const std::optional<Rgba8> known = colorFromHex(yarn->itemData(index).toString().toStdString())) {
                edit([&](PileRule& r) { r.yarn = *known; });
                return;
            }
            // Later: this box may be replaced while the colour dialog is open.
            QMetaObject::invokeMethod(this, [this, edit] {
                edit([this](PileRule& r) {
                    const Rgba8 before = r.yarn.value_or(r.design);
                    r.yarn = askForYarn(before).value_or(before);
                });
            }, Qt::QueuedConnection);
        });
        auto* frame = new QComboBox;
        frame->setObjectName(u"pileFrame%1"_s.arg(row));
        frame->addItem(tr("first that fits"), -1);
        for (std::size_t i = 0; i < std::max(m_carpet.frames.size(), static_cast<std::size_t>(rule.frame + 1)); ++i)
            frame->addItem(QString::number(i + 1), static_cast<int>(i));
        frame->setCurrentIndex(std::max(0, frame->findData(rule.frame)));
        frame->setEnabled(rule.yarn.has_value());
        connect(frame, &QComboBox::activated, this, [frame, edit] { edit([&](PileRule& r) { r.frame = frame->currentData().toInt(); }); });
        auto* pile = new QComboBox;
        pile->setObjectName(u"pileKind%1"_s.arg(row));
        pile->addItems({tr("Cut pile"), tr("Loop pile"), tr("No pile")});
        pile->setCurrentIndex(!rule.yarn ? NoPileChoice : rule.kind == PileKind::Loop ? LoopChoice : CutChoice);
        connect(pile, &QComboBox::activated, this, [edit](int index) {
            edit([index](PileRule& r) {
                if (index == NoPileChoice) {
                    r.yarn.reset();
                    return;
                }
                r.kind = index == LoopChoice ? PileKind::Loop : PileKind::Cut;
                r.yarn = r.yarn.value_or(r.design);
            });
        });
        auto* height = new QDoubleSpinBox;
        height->setObjectName(u"pileHeight%1"_s.arg(row));
        height->setRange(0.0, PileCarpet::kMaxHeight);
        height->setDecimals(1);
        height->setSingleStep(0.5);
        height->setKeyboardTracking(false);
        height->setSpecialValueText(tr("as the carpet"));
        height->setValue(rule.height.value_or(0.0));
        height->setEnabled(rule.yarn.has_value());
        connect(height, &QDoubleSpinBox::valueChanged, this, [this, design](double value) {
            PileRule next = m_carpet.ruleFor(design);
            next.height = value > 0.0 ? std::optional<double>(value) : std::nullopt;
            m_carpet.setRule(next);
            changed();
        });
        m_colors->setCellWidget(row, YarnColumn, yarn);
        m_colors->setCellWidget(row, FrameColumn, frame);
        m_colors->setCellWidget(row, PileColumn, pile);
        m_colors->setCellWidget(row, HeightColumn, height);
    }
}

QWidget* PileDialog::createConstruction()
{
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    const auto number = [&](const QString& name, int minimum, int maximum, int PileCarpet::*member) {
        auto* box = new QSpinBox;
        box->setObjectName(name);
        box->setRange(minimum, maximum);
        box->setValue(m_carpet.*member);
        connect(box, &QSpinBox::valueChanged, this, [this, member](int value) {
            m_carpet.*member = value;
            changed();
        });
        return box;
    };
    const auto check = [&](const QString& name, const QString& text, const QString& help, bool PileCarpet::*member) {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        box->setToolTip(help);
        box->setChecked(m_carpet.*member);
        connect(box, &QCheckBox::toggled, this, [this, member](bool on) {
            m_carpet.*member = on;
            showLooks();
            changed();
        });
        return box;
    };
    form->addRow(tr("Tufts across for one pixel:"), number(u"pileTuftsX"_s, 1, PileCarpet::kMaxTuftsPerPixel, &PileCarpet::tuftsPerPixelX));
    form->addRow(tr("Tufts along for one pixel:"), number(u"pileTuftsY"_s, 1, PileCarpet::kMaxTuftsPerPixel, &PileCarpet::tuftsPerPixelY));
    auto* kind = new QComboBox;
    kind->setObjectName(u"pileKind"_s);
    kind->addItems({tr("Cut pile"), tr("Loop pile")});
    kind->setCurrentIndex(m_carpet.kind == PileKind::Loop ? 1 : 0);
    connect(kind, &QComboBox::activated, this, [this](int index) {
        m_carpet.kind = index == 1 ? PileKind::Loop : PileKind::Cut;
        showColors();
        changed();
    });
    form->addRow(tr("Pile:"), kind);
    form->addRow({}, check(u"pileFaceToFace"_s, tr("Two carpets face to face"),
                           tr("Both are woven at once and the pile between them is cut. The lower one shows the design mirrored."), &PileCarpet::faceToFace));
    form->addRow({}, check(u"pileSubstitute"_s, tr("Take the most similar yarn where one is missing"),
                           tr("Otherwise such tufts are reported and shown in magenta."), &PileCarpet::substitute));
    QSpinBox* machine = number(u"pileMachineFrames"_s, 0, static_cast<int>(PileCarpet::kMaxFrames), &PileCarpet::machineFrames);
    machine->setSpecialValueText(tr("not entered"));
    form->addRow(tr("Frames of the machine:"), machine);
    auto* crimp = new QDoubleSpinBox;
    crimp->setObjectName(u"pileDeadCrimp"_s);
    crimp->setRange(-0.1, PileCarpet::kMaxDeadCrimp); // the lowest value means: not entered
    crimp->setDecimals(1);
    crimp->setSpecialValueText(tr("not entered"));
    crimp->setSuffix(u" %"_s);
    crimp->setValue(m_carpet.deadCrimp.value_or(-0.1));
    crimp->setToolTip(tr("How much longer the dead yarn is than the carpet. The consumption cannot be calculated without it."));
    connect(crimp, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        m_carpet.deadCrimp = value < 0.0 ? std::nullopt : std::optional<double>(value);
        changed();
    });
    form->addRow(tr("Crimp of the dead yarn:"), crimp);
    auto* note = new QLabel(tr("Pile height, yarn counts and prices are entered in the Production panel, which calculates the consumption with these "
                               "frames. The size of the tufts follows from the resolution of the design."));
    note->setWordWrap(true);
    form->addRow(note);
    return page;
}

QWidget* PileDialog::createPicture()
{
    auto* side = new QWidget;
    auto* layout = new QVBoxLayout(side);
    layout->setContentsMargins(0, 0, 0, 0);
    m_look->setObjectName(u"pileLook"_s);
    const auto button = [this](const QString& text, const QString& help, auto handler) {
        auto* created = new QToolButton;
        created->setText(text);
        created->setToolTip(help);
        connect(created, &QToolButton::clicked, this, handler);
        return created;
    };
    auto* bar = new QHBoxLayout;
    bar->addWidget(m_look, 1);
    bar->addWidget(button(u"−"_s, tr("Zoom out"), [this] { m_view->setScale(m_view->scale() / 1.5); }));
    bar->addWidget(button(u"+"_s, tr("Zoom in"), [this] { m_view->setScale(m_view->scale() * 1.5); }));
    bar->addWidget(button(tr("Fit"), tr("Show the whole carpet"), [this] { m_view->fit(); }));
    layout->addLayout(bar);
    layout->addWidget(m_view, 1);
    m_findings->setObjectName(u"pileFindings"_s);
    m_findings->setWordWrap(true);
    m_findings->setMaximumHeight(150);
    m_findings->setToolTip(tr("Click a finding to see its place."));
    layout->addWidget(m_findings);
    connect(m_look, &QComboBox::currentIndexChanged, this, [this] {
        const int choice = m_look->currentData().toInt();
        m_view->setLook(choice >= 0 ? PileLook::Upper : static_cast<PileLook>(-choice - 1), std::max(0, choice));
    });
    connect(m_findings, &QListWidget::itemClicked, this, [this](const QListWidgetItem* item) {
        if (const QVariant place = item->data(Qt::UserRole); place.isValid()) {
            const QRect rect = place.toRect();
            m_view->showPlace({rect.x(), rect.y(), rect.width(), rect.height()});
        }
    });
    return side;
}

void PileDialog::showLooks()
{
    // Negative: a PileLook; positive: a frame of its own.
    const QVariant before = m_look->currentData();
    {
        const QSignalBlocker blocker(m_look);
        m_look->clear();
        m_look->addItem(m_carpet.faceToFace ? tr("Upper carpet") : tr("Carpet"), -1 - static_cast<int>(PileLook::Upper));
        if (m_carpet.faceToFace)
            m_look->addItem(tr("Lower carpet (mirrored)"), -1 - static_cast<int>(PileLook::Lower));
        m_look->addItem(tr("Frames by colour"), -1 - static_cast<int>(PileLook::Frames));
        for (std::size_t i = 0; i < m_carpet.frames.size(); ++i) {
            const QString name = QString::fromStdString(m_carpet.frames[i].name);
            m_look->addItem(tr("Only frame %1 (black: makes the pile)").arg(i + 1) + (name.isEmpty() ? QString() : u" – "_s + name), static_cast<int>(i) + 1);
        }
        m_look->setCurrentIndex(std::max(0, m_look->findData(before)));
    }
    Q_EMIT m_look->currentIndexChanged(m_look->currentIndex());
}

void PileDialog::changed()
{
    m_problem.clear();
    if (m_look->count() != static_cast<int>(m_carpet.frames.size()) + (m_carpet.faceToFace ? 3 : 2))
        showLooks();
    m_delay.start();
}

void PileDialog::calculate()
{
    m_delay.stop();
    m_task.start<Outcome>(
        [design = m_design, carpet = m_carpet](const OperationContext& context) -> Result<Outcome> {
            Result<PilePlan> plan = PilePlan::build(design, carpet, context);
            if (!plan)
                return plan.error();
            Outcome outcome;
            outcome.plan = std::make_shared<const PilePlan>(std::move(plan).value());
            outcome.findings = checkPile(carpet, *outcome.plan);
            return outcome;
        },
        [this](Result<Outcome> outcome) {
            // Before that the data does not fit together or the design has too many colours.
            m_ok->setEnabled(outcome.ok() && !m_arrange.isRunning());
            if (outcome)
                showOutcome(std::move(outcome).value());
            else
                showProblem(outcome.error().message);
        });
}

void PileDialog::showProblem(const std::string& message)
{
    m_findings->clear();
    m_findings->addItem(new QListWidgetItem(style()->standardIcon(QStyle::SP_MessageBoxCritical), engineText(message)));
}

void PileDialog::framesChanged(int row)
{
    showFrames(row);
    showColors();
    changed();
}

void PileDialog::showOutcome(Outcome outcome)
{
    m_plan = outcome.plan;
    m_view->setCarpet(m_design, m_carpet, outcome.plan);
    if (m_designColors.empty()) {
        for (const PilePlan::DesignColor& color : outcome.plan->colors())
            m_designColors.push_back(color.rule.design);
        showColors();
        showFrame(); // whose list of yarns has the colours of the design now
    }
    m_findings->clear();
    if (!m_problem.empty())
        showProblem(m_problem);
    for (const Finding& finding : outcome.findings) {
        const auto icon = finding.severity == Severity::Error ? QStyle::SP_MessageBoxCritical
            : finding.severity == Severity::Warning           ? QStyle::SP_MessageBoxWarning
                                                              : QStyle::SP_MessageBoxInformation;
        auto* item = new QListWidgetItem(style()->standardIcon(icon), findingText(finding, &m_design.palette), m_findings);
        if (finding.place)
            item->setData(Qt::UserRole, QRect(finding.place->x, finding.place->y, finding.place->width, finding.place->height));
    }
}

} // namespace loom::ui
