#include "ui/ColorPanel.h"

#include "ui/GeneratedNames.h"

#include <QColorDialog>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace loom::ui {
namespace {

constexpr int kCell = 26;
constexpr int kGap = 3;

} // namespace

QColor toQColor(Rgba8 color) { return {color.r, color.g, color.b, color.a}; }

Rgba8 fromQColor(const QColor& color)
{
    return {static_cast<std::uint8_t>(color.red()), static_cast<std::uint8_t>(color.green()),
            static_cast<std::uint8_t>(color.blue()), static_cast<std::uint8_t>(color.alpha())};
}

// --------------------------------------------------------------- SwatchGrid

SwatchGrid::SwatchGrid(QWidget* parent) : QWidget(parent)
{
    QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void SwatchGrid::setPalette(const Palette& palette)
{
    m_palette = palette;
    if (m_current && *m_current >= palette.entries.size())
        m_current.reset();
    updateGeometry();
    update();
}

void SwatchGrid::setCurrent(std::optional<std::size_t> index)
{
    if (index == m_current)
        return;
    m_current = index;
    update();
}

void SwatchGrid::setProtected(std::vector<Rgba8> colors)
{
    m_protected = std::move(colors);
    update();
}

int SwatchGrid::columns(int width) const { return std::max(1, (width - kGap) / (kCell + kGap)); }

int SwatchGrid::heightForWidth(int width) const
{
    const int count = static_cast<int>(m_palette.entries.size());
    const int rows = (count + columns(width) - 1) / columns(width);
    return kGap + std::max(1, rows) * (kCell + kGap);
}

QSize SwatchGrid::sizeHint() const
{
    constexpr int width = kGap + 8 * (kCell + kGap);
    return {width, heightForWidth(width)};
}

QRect SwatchGrid::cellRect(std::size_t index) const
{
    const int i = static_cast<int>(index);
    const int perRow = columns(width());
    return {kGap + (i % perRow) * (kCell + kGap), kGap + (i / perRow) * (kCell + kGap), kCell, kCell};
}

std::optional<std::size_t> SwatchGrid::indexAt(QPoint position) const
{
    for (std::size_t i = 0; i < m_palette.entries.size(); ++i) {
        if (cellRect(i).contains(position))
            return i;
    }
    return std::nullopt;
}

bool SwatchGrid::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        if (const auto index = indexAt(help->pos())) {
            const PaletteEntry& entry = m_palette.entries[*index];
            const QString hex = QString::fromStdString(toHex(entry.color));
            const QString name = QString::fromStdString(entry.name);
            QToolTip::showText(help->globalPos(),
                               name.isEmpty() || name == hex ? hex : QStringLiteral("%1\n%2").arg(name, hex), this,
                               cellRect(*index));
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    return QWidget::event(event);
}

void SwatchGrid::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QPalette colors = QWidget::palette();
    for (std::size_t i = 0; i < m_palette.entries.size(); ++i) {
        const QRect cell = cellRect(i);
        const QColor color = toQColor(m_palette.entries[i].color);
        if (color.alpha() != 255) {
            painter.fillRect(cell, Qt::white);
            painter.fillRect(cell, QBrush(QColor(0xC0, 0xC0, 0xC0), Qt::Dense4Pattern));
        }
        painter.fillRect(cell, color);
        painter.setPen(colors.color(QPalette::Mid));
        painter.drawRect(cell.adjusted(0, 0, -1, -1));
        if (std::find(m_protected.begin(), m_protected.end(), m_palette.entries[i].color) != m_protected.end()) {
            // A small padlock that shows on every colour.
            painter.setRenderHint(QPainter::Antialiasing);
            const QPointF at = cell.center() + QPointF(0.5, 2.0);
            for (const auto& [ink, width] : {std::pair{Qt::black, 3.5}, std::pair{Qt::white, 1.5}}) {
                painter.setPen(QPen(ink, width));
                painter.setBrush(Qt::NoBrush);
                painter.drawArc(QRectF(at.x() - 3, at.y() - 8, 6, 9), 0, 180 * 16);
                painter.setBrush(ink);
                painter.drawRect(QRectF(at.x() - 4.5, at.y() - 2.5, 9, 6));
            }
            painter.setBrush(Qt::NoBrush);
            painter.setRenderHint(QPainter::Antialiasing, false);
        }
        if (m_current == i) {
            painter.setPen(QPen(colors.color(QPalette::Highlight), 2));
            painter.drawRect(cell);
        }
    }
}

void SwatchGrid::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    if (const auto index = indexAt(event->position().toPoint())) {
        setCurrent(index);
        Q_EMIT activated(*index);
    }
}

void SwatchGrid::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (const auto index = indexAt(event->position().toPoint()); index && event->button() == Qt::LeftButton)
        Q_EMIT editRequested(*index);
}

// --------------------------------------------------------------- ColorPanel

ColorPanel::ColorPanel(EditorState& editor, QWidget* parent)
    : QWidget(parent)
    , m_editor(editor)
    , m_colorButton(new QPushButton)
    , m_hex(new QLineEdit)
    , m_paletteName(new QLabel)
    , m_swatches(new SwatchGrid)
    , m_add(new QToolButton)
    , m_remove(new QToolButton)
    , m_protect(new QToolButton)
    , m_protectedNote(new QLabel)
    , m_unprotect(new QToolButton)
    , m_protectedRow(new QWidget)
{
    m_colorButton->setFixedSize(44, 32);
    m_colorButton->setToolTip(tr("Choose the drawing colour"));
    m_hex->setMaxLength(9);
    m_hex->setToolTip(tr("Drawing colour as #RRGGBB or #RRGGBBAA"));
    m_add->setText(tr("Add"));
    m_add->setToolTip(tr("Add the drawing colour to the palette"));
    m_remove->setText(tr("Remove"));
    m_remove->setToolTip(tr("Remove the selected colour from the palette. The design does not change."));

    m_protect->setText(tr("Protect"));
    m_protect->setCheckable(true);
    m_protect->setObjectName(QStringLiteral("protectColor"));
    m_protect->setToolTip(tr("Drawing leaves this colour alone where the current layer has it. Choose a colour and press the button; "
                             "several colours can be protected."));
    m_protectedNote->setObjectName(QStringLiteral("protectedNote"));
    m_unprotect->setText(tr("Protect None"));
    m_unprotect->setObjectName(QStringLiteral("protectNone"));
    auto* protectedLayout = new QHBoxLayout(m_protectedRow);
    protectedLayout->setContentsMargins(0, 0, 0, 0);
    protectedLayout->addWidget(m_protectedNote, 1);
    protectedLayout->addWidget(m_unprotect);

    auto* colorRow = new QHBoxLayout;
    colorRow->addWidget(m_colorButton);
    colorRow->addWidget(m_hex, 1);
    colorRow->addWidget(m_protect);
    auto* paletteRow = new QHBoxLayout;
    paletteRow->addWidget(m_paletteName, 1);
    paletteRow->addWidget(m_add);
    paletteRow->addWidget(m_remove);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(m_swatches);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(colorRow);
    layout->addWidget(m_protectedRow);
    layout->addLayout(paletteRow);
    layout->addWidget(scroll, 1);

    connect(&editor, &EditorState::colorChanged, this, &ColorPanel::updateColor);
    connect(m_colorButton, &QPushButton::clicked, this, &ColorPanel::chooseColor);
    connect(m_hex, &QLineEdit::editingFinished, this, [this] {
        if (const auto color = colorFromHex(m_hex->text().trimmed().toStdString()))
            m_editor.setColor(*color);
        updateColor(); // normalises valid text, restores the value otherwise
    });
    connect(m_add, &QToolButton::clicked, this, &ColorPanel::addCurrentColor);
    connect(m_remove, &QToolButton::clicked, this, &ColorPanel::removeSelected);
    connect(m_protect, &QToolButton::clicked, this, &ColorPanel::toggleProtection);
    connect(m_unprotect, &QToolButton::clicked, this, [this] {
        if (m_session)
            m_session->document().setProtectedColors({});
        updateProtection();
    });
    connect(m_swatches, &SwatchGrid::activated, this, [this](std::size_t index) {
        if (m_session)
            m_editor.setColor(m_session->document().state().palette.entries[index].color);
        updateColor();
    });
    connect(m_swatches, &SwatchGrid::editRequested, this, &ColorPanel::editEntry);
    updateColor();
    updatePalette();
}

void ColorPanel::setSession(DocumentSession* session)
{
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (session) {
        connect(session, &DocumentSession::changed, this, [this](const DocumentChange& change) {
            if (change.palette)
                updatePalette();
        });
    }
    updatePalette();
}

void ColorPanel::updateColor()
{
    const Rgba8 color = m_editor.color();
    QPixmap swatch(32, 20);
    swatch.fill(toQColor({color.r, color.g, color.b, 255}));
    m_colorButton->setIcon(swatch);
    m_colorButton->setIconSize(swatch.size());
    m_hex->setText(QString::fromStdString(toHex(color)));

    // Keep the clicked swatch when a palette contains the same colour twice.
    if (m_session) {
        const Palette& palette = m_session->document().state().palette;
        const auto current = m_swatches->current();
        if (!current || *current >= palette.entries.size() || palette.entries[*current].color != color)
            m_swatches->setCurrent(palette.indexOf(color));
    }
    m_remove->setEnabled(m_session && m_swatches->current().has_value());
    updateProtection();
}

void ColorPanel::toggleProtection()
{
    if (!m_session)
        return;
    std::vector<Rgba8> colors = m_session->document().protectedColors();
    const Rgba8 color = m_editor.color();
    if (std::erase(colors, color) == 0)
        colors.push_back(color);
    m_session->document().setProtectedColors(std::move(colors));
    updateProtection();
}

void ColorPanel::updateProtection()
{
    const std::vector<Rgba8> colors = m_session ? m_session->document().protectedColors() : std::vector<Rgba8>{};
    m_protect->setEnabled(m_session);
    const bool isProtected = std::find(colors.begin(), colors.end(), m_editor.color()) != colors.end();
    m_protect->setChecked(isProtected);
    m_protect->setText(isProtected ? QStringLiteral("✓ ") + tr("Protect") : tr("Protect")); // some styles hardly show a pressed button
    m_swatches->setProtected(colors);
    m_protectedRow->setVisible(!colors.empty());
    QStringList names;
    for (const Rgba8 color : colors)
        names << QString::fromStdString(toHex(color));
    m_protectedNote->setText(tr("Protected: %1").arg(names.size() > 3 ? QString::number(names.size()) : names.join(QStringLiteral(", "))));
    m_protectedNote->setToolTip(names.join(u'\n'));
}

void ColorPanel::updatePalette()
{
    m_add->setEnabled(m_session);
    m_swatches->setPalette(m_session ? m_session->document().state().palette : Palette{});
    m_paletteName->setText(m_session ? shownName(m_session->document().state().palette.name)
                                     : tr("No document"));
    updateColor();
}

void ColorPanel::chooseColor()
{
    const QColor chosen = QColorDialog::getColor(toQColor(m_editor.color()), window(), tr("Drawing Colour"),
                                                 QColorDialog::ShowAlphaChannel);
    if (chosen.isValid())
        m_editor.setColor(fromQColor(chosen));
}

void ColorPanel::addCurrentColor()
{
    if (!m_session)
        return;
    m_session->prepareForEdit();
    const Rgba8 color = m_editor.color();
    Palette palette = m_session->document().state().palette;
    if (!palette.indexOf(color)) {
        palette.entries.push_back({color, toHex(color)});
        m_session->document().setPalette(std::move(palette), "Add Palette Colour");
    }
}

void ColorPanel::removeSelected()
{
    const auto index = m_swatches->current();
    if (!m_session || !index)
        return;
    m_session->prepareForEdit();
    Palette palette = m_session->document().state().palette;
    palette.entries.erase(palette.entries.begin() + static_cast<std::ptrdiff_t>(*index));
    m_session->document().setPalette(std::move(palette), "Remove Palette Colour");
}

void ColorPanel::editEntry(std::size_t index)
{
    if (!m_session)
        return;
    const QPointer<DocumentSession> session = m_session;
    const PaletteEntry before = session->document().state().palette.entries[index];
    const QColor chosen
        = QColorDialog::getColor(toQColor(before.color), window(), tr("Edit Palette Colour"), QColorDialog::ShowAlphaChannel);
    if (!chosen.isValid() || !session)
        return;
    session->prepareForEdit();
    Palette palette = session->document().state().palette;
    if (index >= palette.entries.size())
        return;
    PaletteEntry& entry = palette.entries[index];
    const bool namedByValue = entry.name == toHex(entry.color);
    entry.color = fromQColor(chosen);
    if (namedByValue)
        entry.name = toHex(entry.color);
    m_editor.setColor(entry.color);
    session->document().setPalette(std::move(palette), "Edit Palette Colour");
}

} // namespace loom::ui
