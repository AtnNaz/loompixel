#include "ui/features/Features.h"

#include "selection/Content.h"
#include "selection/Selection.h"
#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"

#include <QAction>
#include <QBuffer>
#include <QByteArray>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QKeySequence>
#include <QList>
#include <QMenu>
#include <QMetaType>
#include <QMimeData>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using selection::Clip;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Selection)
};

/// Where a copied image was in its design: "x y width height".
constexpr auto kOriginFormat = "application/x-loompixel-origin"_L1;
constexpr auto kImageFormat = "application/x-qt-image"_L1; // QMimeData::hasImage() looks for this
constexpr auto kPngFormat = "image/png"_L1;
/// Other programs get an ordinary image, which needs 4 bytes for each pixel.
constexpr std::int64_t kMaxImagePixels = 100'000'000;

QImage toImage(const Clip& clip)
{
    QImage image(clip.area.width, clip.area.height, QImage::Format_RGBA8888);
    if (!image.isNull()) {
        clip.pixels.readRect(clip.area, reinterpret_cast<Rgba8*>(image.bits()),
                             image.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    }
    return image;
}

/// Clipboard content that still shares its tiles with the design. The image for
/// other programs is made when one of them asks for it.
class ClipData final : public QMimeData {
public:
    explicit ClipData(Clip clip) : m_clip(std::move(clip)) {}
    [[nodiscard]] const Clip& clip() const { return m_clip; }
    [[nodiscard]] bool hasImageForOthers() const { return m_clip.area.size().area() <= kMaxImagePixels; }

    [[nodiscard]] QStringList formats() const override
    {
        QStringList list{kOriginFormat};
        if (hasImageForOthers())
            list << kPngFormat << kImageFormat;
        return list;
    }
    [[nodiscard]] bool hasFormat(const QString& format) const override { return formats().contains(format); }

protected:
    [[nodiscard]] QVariant retrieveData(const QString& format, QMetaType) const override
    {
        if (format == kOriginFormat) {
            const Point origin = m_clip.origin.value_or(Point{});
            return u"%1 %2 %3 %4"_s.arg(origin.x).arg(origin.y).arg(m_clip.area.width).arg(m_clip.area.height).toLatin1();
        }
        if (!hasImageForOthers())
            return {};
        if (format == kImageFormat)
            return toImage(m_clip);
        if (format == kPngFormat) {
            QByteArray bytes;
            QBuffer buffer(&bytes);
            buffer.open(QIODevice::WriteOnly);
            toImage(m_clip).save(&buffer, "PNG");
            return bytes;
        }
        return {};
    }

private:
    Clip m_clip;
};

/// The origin another LoomPixel wrote, if it belongs to an image of this size.
std::optional<Point> originFrom(const QByteArray& text, QSize size)
{
    const QList<QByteArray> parts = text.split(' ');
    if (parts.size() != 4)
        return std::nullopt;
    int values[4] = {};
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        values[i] = parts[i].toInt(&ok);
        if (!ok)
            return std::nullopt;
    }
    const auto inCanvas = [](int v) { return v >= 0 && v < kMaxCanvasDimension; };
    if (!inCanvas(values[0]) || !inCanvas(values[1]) || QSize(values[2], values[3]) != size)
        return std::nullopt;
    return Point{values[0], values[1]};
}

std::optional<Clip> clipFromClipboard()
{
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    if (!data)
        return std::nullopt;
    if (const auto* own = dynamic_cast<const ClipData*>(data))
        return own->clip();

    // PNG first: the image formats of some systems hold premultiplied colours,
    // which would lose the exact values of transparent pixels.
    QImage image;
    if (data->hasFormat(kPngFormat))
        image = QImage::fromData(data->data(kPngFormat), "PNG");
    if (image.isNull() && data->hasImage())
        image = qvariant_cast<QImage>(data->imageData());
    if (image.isNull())
        return std::nullopt;
    image.convertTo(QImage::Format_RGBA8888);
    if (image.isNull())
        return std::nullopt;
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<Rgba8*>(image.scanLine(y));
        std::replace_if(row, row + image.width(), [](Rgba8 c) { return c.a == 0; }, kTransparent);
    }
    Clip clip;
    clip.pixels = TileGrid({image.width(), image.height()});
    clip.area = clip.pixels.bounds();
    clip.pixels.writeRect(clip.area, reinterpret_cast<const Rgba8*>(image.constBits()),
                          image.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    if (data->hasFormat(kOriginFormat))
        clip.origin = originFrom(data->data(kOriginFormat), image.size());
    return clip;
}

/// The current document, ready for a change. Null, with a message, if an
/// operation is working on it.
DocumentSession* readySession(FeatureHost& host)
{
    DocumentSession* session = host.currentSession();
    if (!session)
        return nullptr;
    if (CanvasViewport* viewport = host.currentViewport())
        viewport->finishInteraction();
    if (session->isBusy()) {
        host.showStatus(Text::tr("Wait until the running operation has finished."));
        return nullptr;
    }
    return session;
}

enum class CopyMode { Copy, Cut, Merged };

void copyToClipboard(FeatureHost& host, CopyMode mode)
{
    DocumentSession* session = readySession(host);
    if (!session)
        return;
    const DocumentState& state = session->document().state();
    if (mode == CopyMode::Cut) {
        if (const std::optional<std::string> problem = activeLayerProblem(state)) {
            host.showStatus(engineText(*problem));
            return;
        }
    }
    Result<Clip> clip = selection::copySelected(state, mode == CopyMode::Merged);
    if (!clip) {
        host.showStatus(engineText(clip.error().message));
        return;
    }
    const Rect area = clip.value().area;
    auto* data = new ClipData(std::move(clip).value());
    const bool forOthers = data->hasImageForOthers();
    QGuiApplication::clipboard()->setMimeData(data); // takes ownership
    if (mode == CopyMode::Cut) {
        Result<DocumentState> cleared = selection::fillSelected(session->document().snapshot(), kTransparent);
        if (cleared)
            session->document().apply(std::move(cleared).value(), "Cut");
    }
    host.showStatus(forOthers
                        ? Text::tr("Copied %1 × %2 pixels.").arg(area.width).arg(area.height)
                        : Text::tr("Copied %1 × %2 pixels. This is too large for other programs; it can be pasted "
                                   "only here.").arg(area.width).arg(area.height));
}

void paste(FeatureHost& host)
{
    DocumentSession* session = readySession(host);
    if (!session)
        return;
    const std::optional<Clip> clip = clipFromClipboard();
    if (!clip) {
        host.showStatus(Text::tr("The clipboard holds no image."));
        return;
    }
    Result<DocumentState> next = selection::pasteAsLayer(session->document().snapshot(), *clip, "Pasted");
    if (!next) {
        host.showError(Text::tr("The image could not be pasted."), engineText(next.error().message));
        return;
    }
    session->document().apply(std::move(next).value(), "Paste");
    const Size canvas = session->document().size();
    if (clip->area.width > canvas.width || clip->area.height > canvas.height)
        host.showStatus(Text::tr("The pasted image is larger than the canvas, so its edges were cut off."));

    // Lets the user place what was pasted.
    if (host.editor().tool().id == "transform") {
        if (CanvasViewport* viewport = host.currentViewport())
            viewport->activateTool();
    } else {
        host.editor().setTool("transform"); // does nothing if there is no such tool
    }
}

} // namespace

void installSelectionFeature(FeatureHost& host)
{
    registerSelectionTools(host.editor().tools());
    registerSelectionOperations(host.operations().registry(), [&host] { return host.editor().color(); });

    const auto keys = [](std::initializer_list<QKeyCombination> combinations) {
        QList<QKeySequence> list;
        for (const QKeyCombination combination : combinations)
            list << QKeySequence(combination);
        return list;
    };

    // The clipboard commands belong directly below Undo and Redo.
    QMenu* edit = host.menu(MenuId::Edit);
    const QList<QAction*> existing = edit->actions();
    const auto shortcuts = std::find_if(existing.begin(), existing.end(),
                                        [](const QAction* action) { return action->objectName() == "edit.shortcuts"_L1; });
    QAction* const before = shortcuts == existing.end() ? nullptr : *shortcuts;
    const auto place = [&](QAction* action) {
        if (before)
            edit->insertAction(before, action); // moves it there
    };
    place(host.addAction(MenuId::Edit, u"edit.cut"_s, Text::tr("Cu&t"),
                         [&host] { copyToClipboard(host, CopyMode::Cut); }, QKeySequence::keyBindings(QKeySequence::Cut)));
    place(host.addAction(MenuId::Edit, u"edit.copy"_s, Text::tr("&Copy"),
                         [&host] { copyToClipboard(host, CopyMode::Copy); },
                         QKeySequence::keyBindings(QKeySequence::Copy)));
    place(host.addAction(MenuId::Edit, u"edit.copyMerged"_s, Text::tr("Copy &Merged"),
                         [&host] { copyToClipboard(host, CopyMode::Merged); },
                         keys({Qt::CTRL | Qt::SHIFT | Qt::Key_C})));
    place(host.addAction(MenuId::Edit, u"edit.paste"_s, Text::tr("&Paste"), [&host] { paste(host); },
                         QKeySequence::keyBindings(QKeySequence::Paste)));
    place(host.addOperationAction(MenuId::Edit, "selection.duplicate", keys({Qt::CTRL | Qt::ALT | Qt::Key_J})));
    if (before)
        edit->insertSeparator(before);

    QMenu* select = host.menu(MenuId::Select);
    place(select->menuAction());
    if (before)
        edit->insertSeparator(before);
    host.addOperationAction(MenuId::Select, "selection.all", QKeySequence::keyBindings(QKeySequence::SelectAll));
    host.addOperationAction(MenuId::Select, "selection.none", keys({Qt::CTRL | Qt::Key_D}));
    host.addOperationAction(MenuId::Select, "selection.inverse", keys({Qt::CTRL | Qt::SHIFT | Qt::Key_I}));
    select->addSeparator();
    host.addOperationAction(MenuId::Select, "selection.byColor");
    host.addOperationAction(MenuId::Select, "selection.growToContent");
    select->addSeparator();
    host.addOperationAction(MenuId::Select, "selection.feather", keys({Qt::SHIFT | Qt::Key_F6}));
    host.addOperationAction(MenuId::Select, "selection.expand");
    host.addOperationAction(MenuId::Select, "selection.contract");
    host.addOperationAction(MenuId::Select, "selection.border");
    select->addSeparator();
    host.addAction(MenuId::Select, u"selection.fillWithDrawingColor"_s, Text::tr("Fill with &Drawing Colour"),
                   [&host] {
                       ParamSet values;
                       values.setColor("color", host.editor().color());
                       host.runOperation("selection.fill", values);
                   },
                   keys({Qt::SHIFT | Qt::Key_Backspace}));
    host.addOperationAction(MenuId::Select, "selection.fill");
    // The Delete key of Mac keyboards is what Qt calls Backspace.
    host.addOperationAction(MenuId::Select, "selection.clear", keys({Qt::Key_Delete, Qt::Key_Backspace}));

    host.addOperationAction(MenuId::Image, "selection.crop");
}

} // namespace loom::ui
