#pragma once

#include "reports/ReportContent.h"
#include "reports/ReportTemplate.h"

#include <QColor>
#include <QLineF>
#include <QList>
#include <QPageLayout>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

class QPainter;

namespace loom::reports {

/// Pages are laid out in dots of 1/1200 inch from the top left corner of the
/// paper. Screen, printer and PDF draw the same pages at different scales, so
/// lines break at the same places everywhere.
inline constexpr double kDotsPerInch = 1200.0;
[[nodiscard]] constexpr double dotsFromMm(double mm) { return mm * kDotsPerInch / 25.4; }

struct TextLine {
    QPointF baseline; ///< left end
    QString text;
    double points = 9.0;
    bool bold = false;
    QColor color = Qt::black;
};
struct Box {
    QRectF rect;
    QColor fill;   ///< invalid: none
    QColor border; ///< invalid: none
};
struct Stroke {
    QLineF line;
    QColor color = Qt::black;
};
struct Picture {
    PictureSource source;
    QRectF target; ///< where all of `source` goes
    QRectF clip;   ///< the part of it that is shown
};

struct ReportPage {
    QList<Box> boxes;
    QList<Picture> pictures;
    QList<Stroke> strokes;
    QList<TextLine> lines;
    [[nodiscard]] bool isEmpty() const { return boxes.isEmpty() && pictures.isEmpty() && strokes.isEmpty() && lines.isEmpty(); }
};

struct ReportDocument {
    QString title;
    QString author;
    QSizeF paper; ///< mm
    QPageLayout pageLayout;
    QList<ReportPage> pages; ///< at least one
    ReportContentPtr content;
};

inline constexpr qsizetype kMaxPages = 1000;

/// Can run on any thread. Fails when the report gets longer than kMaxPages.
[[nodiscard]] Result<ReportDocument> layoutReport(const ReportTemplate& report, ReportContentPtr content,
                                                  const OperationContext& context = {});

/// Draws one page. `scale` is the size of a dot in the painter's units.
/// Pictures get no more pixels than `pictureDpi` asks for. False if a picture
/// could not be drawn for lack of memory, or after cancelling.
[[nodiscard]] bool paintPage(QPainter& painter, const ReportDocument& document, qsizetype page, double scale,
                             double pictureDpi, const OperationContext& context = {});

/// The page as an image, null on failure.
[[nodiscard]] QImage pageImage(const ReportDocument& document, qsizetype page, double dpi,
                               const OperationContext& context = {});

} // namespace loom::reports
