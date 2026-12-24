#include "ui/features/YarnScanDialog.h"

#include "fileio/ImageFile.h"
#include "textile/YarnFiles.h"
#include "ui/ColorPanel.h"
#include "ui/EngineText.h"

#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr double kMillimetresPerInch = 25.4;
/// Programs write 72 or 96 when they do not know the resolution.
constexpr double kLowestScanResolution = 150.0;

} // namespace

QPixmap texturePicture(const YarnTexture& texture, QSize size)
{
    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QImage image = toImage(texture);
    const double width = std::max(1.0, static_cast<double>(texture.width) * size.height() / texture.height);
    for (double x = 0.0; x < size.width(); x += width)
        painter.drawImage(QRectF(x, 0.0, width, size.height()), image);
    return pixmap;
}

// ------------------------------------------------------------------- ScanView

ScanView::ScanView(QWidget* parent) : QWidget(parent)
{
    setObjectName(u"yarnScanView"_s);
    setCursor(Qt::CrossCursor);
    setMinimumSize(300, 200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setToolTip(tr("Drag a rectangle around a piece of the yarn. The wheel zooms, the right mouse button moves the picture."));
}

void ScanView::setImage(const QImage& image)
{
    m_image = image;
    m_fits = true;
    fit();
    setArea({0, 0, image.width(), image.height()});
}

void ScanView::setArea(const Rect& area)
{
    m_area = area.intersected({0, 0, m_image.width(), m_image.height()});
    update();
    Q_EMIT areaChanged();
}

void ScanView::fit()
{
    if (m_image.isNull())
        return;
    m_scale = std::min(static_cast<double>(width()) / m_image.width(), static_cast<double>(height()) / m_image.height());
    m_origin = {(width() - m_image.width() * m_scale) / 2.0, (height() - m_image.height() * m_scale) / 2.0};
}

void ScanView::resizeEvent(QResizeEvent*)
{
    if (m_fits)
        fit();
}

void ScanView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    if (m_image.isNull()) {
        painter.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, tr("Open the picture of a yarn on plain paper."));
        return;
    }
    // Only the visible part; scans are large.
    const QRectF visible = QRectF(pixelAt({0, 0}), pixelAt({static_cast<double>(width()), static_cast<double>(height())})).intersected(m_image.rect());
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_scale < 1.0);
    painter.drawImage(QRectF(positionOf(visible.topLeft()), visible.size() * m_scale), m_image, visible);
    const QRectF chosen(positionOf(QPointF(m_area.x, m_area.y)), QSizeF(m_area.width, m_area.height) * m_scale);
    QPainterPath shade;
    shade.addRect(rect());
    shade.addRect(chosen);
    painter.fillPath(shade, QColor(0, 0, 0, 110));
    painter.setPen(QPen(QColor(255, 200, 0), 1.5));
    painter.drawRect(chosen);
}

void ScanView::mousePressEvent(QMouseEvent* event)
{
    m_press = pixelAt(event->position());
    m_last = event->position();
}

void ScanView::mouseMoveEvent(QMouseEvent* event)
{
    if (m_image.isNull())
        return;
    if (event->buttons().testAnyFlags(Qt::RightButton | Qt::MiddleButton)) {
        m_fits = false;
        m_origin += event->position() - m_last;
        m_last = event->position();
        update();
    } else if (event->buttons().testFlag(Qt::LeftButton)) {
        const QRectF dragged = QRectF(m_press, pixelAt(event->position())).normalized().intersected(QRectF(m_image.rect()));
        const QRect whole = dragged.toAlignedRect().intersected(m_image.rect());
        if (whole.width() > 1 && whole.height() > 1) {
            m_area = {whole.x(), whole.y(), whole.width(), whole.height()};
            update();
        }
    }
}

void ScanView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && !m_image.isNull())
        Q_EMIT areaChanged();
}

void ScanView::wheelEvent(QWheelEvent* event)
{
    if (m_image.isNull())
        return;
    const QPointF place = pixelAt(event->position());
    m_scale = std::clamp(m_scale * std::pow(1.0015, event->angleDelta().y()), 0.01, 40.0);
    m_origin = event->position() - place * m_scale;
    m_fits = false;
    update();
    event->accept();
}

// ------------------------------------------------------------- YarnScanDialog

YarnScanDialog::YarnScanDialog(const QString& directory, QWidget* parent)
    : QDialog(parent), m_directory(directory), m_view(new ScanView), m_resolution(new QDoubleSpinBox), m_tolerance(new QSlider(Qt::Horizontal)),
      m_texture(new QLabel), m_values(new QLabel), m_load(this), m_task(this)
{
    setObjectName(u"yarnScanDialog"_s);
    setWindowTitle(tr("Yarn from a Scan"));
    auto* openButton = new QPushButton(tr("Open Picture…"));
    openButton->setObjectName(u"yarnScanOpen"_s);
    openButton->setAutoDefault(false);
    auto* hint = new QLabel(tr("Lay the yarn on plain paper that differs from its colour, scan it and draw a rectangle around a piece. The yarn must "
                               "leave the rectangle on two opposite sides, with paper on the other two."));
    hint->setWordWrap(true);
    auto* top = new QHBoxLayout;
    top->addWidget(openButton);
    top->addWidget(hint, 1);

    m_resolution->setObjectName(u"yarnScanResolution"_s);
    m_resolution->setRange(0.0, 100000.0);
    m_resolution->setDecimals(0);
    m_resolution->setSingleStep(100.0);
    m_resolution->setSuffix(tr(" pixels per inch"));
    m_resolution->setSpecialValueText(tr("not known"));
    m_resolution->setKeyboardTracking(false);
    m_resolution->setToolTip(tr("The resolution that was set on the scanner. Without it the diameter cannot be measured."));
    m_tolerance->setObjectName(u"yarnScanTolerance"_s);
    m_tolerance->setRange(0, 200);
    m_tolerance->setToolTip(tr("How different from the paper a pixel must be to belong to the yarn. All the way to the left it is found by itself."));
    m_texture->setObjectName(u"yarnScanTexture"_s);
    m_texture->setFixedHeight(56);
    m_values->setObjectName(u"yarnScanValues"_s);
    m_values->setWordWrap(true);
    auto* form = new QFormLayout;
    form->addRow(tr("Resolution:"), m_resolution);
    form->addRow(tr("Difference from the paper:"), m_tolerance);
    form->addRow(tr("Texture, repeated:"), m_texture);
    form->addRow(tr("Result:"), m_values);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setEnabled(false);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_view, 1);
    layout->addLayout(form);
    layout->addWidget(buttons);
    resize(760, 680);

    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, &YarnScanDialog::calculate);
    connect(openButton, &QPushButton::clicked, this, &YarnScanDialog::choosePicture);
    const auto changed = [this] {
        m_ok->setEnabled(false); // until the result belongs to these values
        m_task.cancel();
        m_delay.start();
    };
    connect(m_view, &ScanView::areaChanged, this, changed);
    connect(m_resolution, &QDoubleSpinBox::valueChanged, this, changed);
    connect(m_tolerance, &QSlider::valueChanged, this, changed);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        m_result.reset();
        reject();
    });
}

void YarnScanDialog::choosePicture()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Picture"), m_directory,
                                                      tr("Pictures") + u" (*.png *.jpg *.jpeg *.bmp *.tif *.tiff)"_s);
    if (!path.isEmpty())
        openPicture(path);
}

void YarnScanDialog::openPicture(const QString& path)
{
    m_directory = QFileInfo(path).absolutePath();
    m_values->setText(tr("Opening the picture…"));
    m_ok->setEnabled(false);
    struct Loaded {
        QImage image;
        std::shared_ptr<const YarnScan> scan;
        double resolution = 0.0;
    };
    m_load.start<Loaded>(
        [path](const OperationContext&) -> Result<Loaded> {
            const Result<DocumentState> design = importImage(path);
            if (!design)
                return design.error();
            Result<QImage> image = flattenToImage(design.value());
            if (!image)
                return image.error();
            Result<YarnScan> scan = toScan(image.value());
            if (!scan)
                return scan.error();
            return Loaded{std::move(image).value(), std::make_shared<const YarnScan>(std::move(scan).value()), design.value().properties.pixelsPerInchX};
        },
        [this](Result<Loaded> loaded) {
            if (!loaded) {
                m_values->setText(engineText(loaded.error().message));
                m_ok->setEnabled(false);
                return;
            }
            m_scan = loaded.value().scan;
            {
                const QSignalBlocker blocker(m_resolution);
                m_resolution->setValue(loaded.value().resolution >= kLowestScanResolution ? loaded.value().resolution : 0.0);
            }
            m_view->setImage(loaded.value().image);
        });
}

void YarnScanDialog::calculate()
{
    if (!m_scan)
        return;
    m_ok->setEnabled(false);
    const YarnScanOptions options{m_view->area(), m_resolution->value() / kMillimetresPerInch, static_cast<double>(m_tolerance->value())};
    m_task.start<ScannedYarn>([scan = m_scan, options](const OperationContext& context) { return scanYarn(*scan, options, context); },
                              [this](Result<ScannedYarn> yarn) {
                                  if (yarn) {
                                      showResult(yarn.value());
                                      m_result = std::move(yarn).value();
                                      m_ok->setEnabled(true);
                                      return;
                                  }
                                  m_result.reset();
                                  m_texture->setPixmap({});
                                  m_values->setText(engineText(yarn.error().message));
                              });
}

void YarnScanDialog::showResult(const ScannedYarn& yarn)
{
    m_texture->setPixmap(texturePicture(yarn.texture, {std::max(200, m_texture->width()), 48}));
    const QString hex = QString::fromStdString(toHex(yarn.color));
    QString text = tr("Mean colour: %1.").arg(u"<span style=\"background-color:%1\">&nbsp;&nbsp;&nbsp;&nbsp;</span> %1"_s.arg(hex)) + u' ';
    if (yarn.diameter)
        text += tr("Diameter: %1 mm. The texture is %2 mm long.").arg(locale().toString(*yarn.diameter, 'f', 2), locale().toString(yarn.texture.length, 'f', 1));
    else
        text += tr("Enter the resolution to measure the diameter.");
    m_values->setText(text);
}

} // namespace loom::ui
