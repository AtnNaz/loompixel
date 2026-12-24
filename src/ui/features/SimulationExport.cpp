#include "ui/features/SimulationExport.h"

#include "fileio/ImageFile.h"
#include "fileio/TiffCodec.h"
#include "files/SaveFile.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QImageWriter>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

constexpr int kBand = 128;            ///< rows drawn between two looks at the cancel button
constexpr double kDrawingShare = 0.9; ///< of the progress; the rest is writing the file

bool isWritableFormat(const QString& path)
{
    const auto format = imageFormatFromPath(path);
    return format && (*format == ImageFormat::Png || *format == ImageFormat::Tiff) && isImageFormatAvailable(*format);
}

} // namespace

Status exportSimulation(const SimulationExport& request, const OperationContext& context)
{
    if (request.area.isEmpty() || request.area.width > kMaxSimulationSide || request.area.height > kMaxSimulationSide
        || request.area.size().area() > kMaxSimulationPixels)
        return Error{ErrorCode::LimitExceeded, "The picture would be too large."};
    if (!isWritableFormat(request.path))
        return Error{ErrorCode::UnsupportedFormat, "This build cannot write that image format."};
    const auto cancelled = [&context] { return context.isCancelled(); };
    const auto drawing = request.design->simulation(request.settings, cancelled);
    if (cancelled())
        return cancelledError();
    QImage image(request.area.width, request.area.height, QImage::Format_RGBA8888);
    if (const std::string failure = drawing ? std::string() : request.design->failure(); !failure.empty())
        return Error{ErrorCode::InvalidArgument, failure};
    if (!drawing || image.isNull())
        return Error{ErrorCode::OutOfMemory, "There is not enough memory for the picture."};

    auto* pixels = reinterpret_cast<Rgba8*>(image.bits());
    const auto stride = static_cast<std::ptrdiff_t>(image.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    for (int top = 0; top < request.area.height; top += kBand) {
        const Rect band{request.area.x, request.area.y + top, request.area.width, std::min(kBand, request.area.height - top)};
        if (!drawing->render(band, request.scale, simulation::Rendering::Detailed, pixels + top * stride, stride, cancelled))
            return cancelledError();
        context.report(kDrawingShare * (top + band.height) / request.area.height);
    }
    bool opaque = true;
    for (int y = 0; y < request.area.height && opaque; ++y)
        opaque = std::all_of(pixels + y * stride, pixels + y * stride + request.area.width, [](Rgba8 c) { return c.a == 255; });
    if (opaque) {
        image.convertTo(QImage::Format_RGB888);
        if (image.isNull())
            return Error{ErrorCode::OutOfMemory, "There is not enough memory for the picture."};
    }
    const int dotsPerMeter = std::max(1, static_cast<int>(std::lround(std::min(1.0e6, request.scale * 1000.0))));
    image.setDotsPerMeterX(dotsPerMeter);
    image.setDotsPerMeterY(dotsPerMeter);

    SaveFile file(request.path);
    if (!file.open(QIODevice::WriteOnly))
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    const bool tiff = imageFormatFromPath(request.path) == ImageFormat::Tiff;
    if (tiff && tiff::isAvailable()) {
        if (Status written = tiff::write(image, file); !written)
            return written;
    } else {
        QImageWriter writer(&file, tiff ? "tiff" : "png");
        if (!writer.write(image))
            return Error{ErrorCode::WriteFailed, writer.errorString().toStdString()};
    }
    if (cancelled())
        return cancelledError(); // the file that was there before is kept
    if (!file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    context.report(1.0);
    return okStatus();
}

SimulationExportDialog::SimulationExportDialog(std::shared_ptr<const simulation::SurfaceSimulation> outline, const Rect& visible,
                                               double scale, const QString& path, QWidget* parent)
    : QDialog(parent)
    , m_outline(std::move(outline))
    , m_visible(visible)
    , m_visibleScale(scale)
    , m_part(new QComboBox)
    , m_scale(new QDoubleSpinBox)
    , m_width(new QSpinBox)
    , m_summary(new QLabel)
    , m_path(new QLineEdit(QDir::toNativeSeparators(path)))
{
    setWindowTitle(tr("Export Simulation"));
    m_part->setObjectName(QStringLiteral("exportPart"));
    m_part->addItem(tr("Everything"));
    m_part->addItem(tr("The part on screen"));
    m_scale->setObjectName(QStringLiteral("exportScale"));
    m_scale->setDecimals(3);
    m_scale->setRange(0.001, std::max(0.001, m_outline->maximumScale()));
    m_scale->setSuffix(tr(" pixels per mm"));
    m_width->setObjectName(QStringLiteral("exportWidth"));
    m_width->setRange(1, kMaxSimulationSide);
    m_width->setSuffix(tr(" px"));
    m_path->setObjectName(QStringLiteral("exportPath"));
    m_summary->setObjectName(QStringLiteral("exportSummary"));
    m_summary->setWordWrap(true);
    auto* browse = new QPushButton(tr("Browse…"));
    browse->setAutoDefault(false);
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);
    auto* form = new QFormLayout;
    form->addRow(tr("Show:"), m_part);
    form->addRow(tr("Resolution:"), m_scale);
    form->addRow(tr("Width:"), m_width);
    form->addRow(tr("File:"), pathRow);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_accept = buttons->button(QDialogButtonBox::Ok);
    m_accept->setText(tr("Export"));
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_summary);
    layout->addWidget(buttons);
    setMinimumWidth(480);

    // The whole carpet in the width of a large screen, or as it is shown now.
    const Rect whole = m_outline->pictureArea(1.0);
    m_scale->setValue(std::max(m_visibleScale, 3000.0 / std::max(1, std::max(whole.width, whole.height))));
    connect(m_part, &QComboBox::currentIndexChanged, this, [this] {
        if (m_part->currentIndex() == 1)
            m_scale->setValue(m_visibleScale);
        scaleEdited();
    });
    connect(m_scale, &QDoubleSpinBox::valueChanged, this, &SimulationExportDialog::scaleEdited);
    connect(m_width, &QSpinBox::valueChanged, this, &SimulationExportDialog::widthEdited);
    connect(m_path, &QLineEdit::textChanged, this, &SimulationExportDialog::updateSummary);
    connect(browse, &QPushButton::clicked, this, [this] {
        QString filter = tr("PNG image (*.png)");
        if (isImageFormatAvailable(ImageFormat::Tiff))
            filter += QStringLiteral(";;") + tr("TIFF image (*.tif *.tiff)");
        const QString chosen = QFileDialog::getSaveFileName(this, windowTitle(), m_path->text(), filter);
        if (chosen.isEmpty())
            return;
        m_confirmed = chosen;
        m_path->setText(QDir::toNativeSeparators(chosen));
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    scaleEdited();
}

Rect SimulationExportDialog::areaAt(double scale) const
{
    const Rect all = m_outline->pictureArea(scale);
    if (m_part->currentIndex() == 0)
        return all;
    const double factor = scale / m_visibleScale;
    return Rect::fromEdges(static_cast<int>(std::floor(m_visible.left() * factor)), static_cast<int>(std::floor(m_visible.top() * factor)),
                           static_cast<int>(std::ceil(m_visible.right() * factor)), static_cast<int>(std::ceil(m_visible.bottom() * factor)))
        .intersected(all);
}

void SimulationExportDialog::scaleEdited()
{
    const QSignalBlocker blocker(m_width);
    m_width->setValue(std::clamp(areaAt(m_scale->value()).width, 1, kMaxSimulationSide));
    updateSummary();
}

void SimulationExportDialog::widthEdited()
{
    const Rect now = areaAt(m_scale->value());
    if (now.width > 0) {
        const QSignalBlocker blocker(m_scale);
        m_scale->setValue(m_scale->value() * m_width->value() / now.width);
    }
    updateSummary();
}

void SimulationExportDialog::updateSummary()
{
    const Rect area = areaAt(m_scale->value());
    const std::int64_t count = area.size().area();
    const bool fits = !area.isEmpty() && count <= kMaxSimulationPixels && area.width <= kMaxSimulationSide && area.height <= kMaxSimulationSide;
    const bool named = !QFileInfo(m_path->text().trimmed()).completeBaseName().isEmpty() && isWritableFormat(m_path->text().trimmed());
    QString text = tr("%L1 × %L2 pixels, %L3 pixels for each tuft.")
                       .arg(area.width)
                       .arg(area.height)
                       .arg(m_scale->value() * std::min(m_outline->pitch().x, m_outline->pitch().y), 0, 'f', 1);
    if (!m_outline->showsTufts(m_scale->value()))
        text += u' ' + tr("Single tufts are too small to be shown at this size.");
    if (!fits)
        text = tr("The picture would be too large. Choose a lower resolution.");
    else if (!named)
        text = tr("Choose a file name that ends in .png or .tif.");
    m_summary->setText(text);
    m_accept->setEnabled(fits && named);
}

SimulationExport SimulationExportDialog::request() const
{
    SimulationExport result;
    result.scale = m_scale->value();
    result.area = areaAt(result.scale);
    result.path = QDir::fromNativeSeparators(m_path->text().trimmed());
    return result;
}

void SimulationExportDialog::done(int result)
{
    if (result == Accepted) {
        const QString path = request().path;
        if (!QFileInfo(path).dir().exists()) {
            QMessageBox::warning(this, windowTitle(), tr("The folder does not exist. Choose another one."));
            return;
        }
        if (path != m_confirmed && QFileInfo::exists(path)
            && QMessageBox::question(this, windowTitle(), tr("“%1” exists already. Replace it?").arg(QFileInfo(path).fileName()))
                != QMessageBox::Yes)
            return;
    }
    QDialog::done(result);
}

} // namespace loom::ui
