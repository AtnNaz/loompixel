#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QList>
#include <QMarginsF>
#include <QPageLayout>
#include <QSizeF>
#include <QString>

namespace loom::reports {

enum class BlockType {
    Title,
    DesignPreview,
    RepeatPreview,
    Palette,
    ColorStatistics,
    Colorways,
    Dimensions,
    TechnicalSpecification,
    YarnConsumption,
    ProductionNotes,
    Metadata,
    FreeText,
    PageBreak,
};
[[nodiscard]] const QList<BlockType>& allBlockTypes();
[[nodiscard]] QString blockTypeName(BlockType type); ///< translated

/// One part of a report. Every block has all options; blockUses() tells which
/// ones matter for a type.
struct ReportBlock {
    BlockType type = BlockType::FreeText;
    bool showHeading = true;
    QString heading; ///< empty: the usual heading of the type
    QString text;    ///< FreeText, and the line below the title; may contain placeholders

    bool trueToScale = false; ///< DesignPreview: physical size instead of fitting the page
    double reduction = 1.0;   ///< DesignPreview true to scale: 2 prints 1:2
    double overlap = 0.0;     ///< mm by which neighbouring sheets overlap, for gluing
    double height = 0.0;      ///< mm at most for fitted pictures; 0: all the room there is
    int repeatsX = 3;         ///< RepeatPreview
    int repeatsY = 3;
    int columns = 4;          ///< Palette and Colorways
    int rows = 50;            ///< ColorStatistics: most used colours listed
    bool formulas = true;     ///< YarnConsumption: formulas and assumptions

    friend bool operator==(const ReportBlock&, const ReportBlock&) = default;
};

enum class BlockOption { Text, Scale, Height, Repeats, Columns, Rows, Formulas };
[[nodiscard]] bool blockUses(BlockType type, BlockOption option);

struct ReportTemplate {
    QString name;
    /// "A4", "A3", ... or "Custom". Always portrait here.
    QString pageSize = QStringLiteral("A4");
    QSizeF customSize{210.0, 297.0}; ///< mm, for "Custom"
    bool landscape = false;
    QMarginsF margins{15.0, 15.0, 15.0, 15.0}; ///< mm
    // Left, middle and right part, with {title} {author} {date} {file} {page} {pages}.
    QString header[3];
    QString footer[3];
    QList<ReportBlock> blocks;

    /// Paper size in mm, with the orientation taken into account.
    [[nodiscard]] QSizeF paperSize() const;
    [[nodiscard]] QPageLayout pageLayout() const; ///< without margins
    friend bool operator==(const ReportTemplate&, const ReportTemplate&) = default;
};

/// Names of the paper sizes offered, "Custom" last.
[[nodiscard]] QStringList paperSizes();

inline constexpr double kMinPaperSide = 50.0; ///< mm
inline constexpr double kMaxPaperSide = 5000.0;
inline constexpr double kMaxMargin = 100.0;
inline constexpr double kMinContentSide = 40.0; ///< left between the margins
inline constexpr qsizetype kMaxTemplateText = 100000;
inline constexpr qsizetype kMaxBlocks = 200;

/// Brings every value into its valid range; margins shrink when they leave no
/// room.
[[nodiscard]] ReportTemplate normalized(ReportTemplate report);

[[nodiscard]] QByteArray templateToJson(const ReportTemplate& report);
/// Untrusted data. Blocks of an unknown type are left out.
[[nodiscard]] Result<ReportTemplate> templateFromJson(const QByteArray& json);

/// The templates that come with the program, in the language in use.
[[nodiscard]] QList<ReportTemplate> builtInTemplates();

} // namespace loom::reports
