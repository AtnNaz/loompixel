#include "ui/features/Examples.h"

#include "production/PileStorage.h"
#include "textile/CompoundWeave.h"
#include "textile/PileCarpet.h"
#include "textile/TextileData.h"
#include "textile/TextileJson.h"
#include "ui/FeatureHost.h"
#include "ui/features/Features.h"

#include <QCoreApplication>
#include <QString>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

QString text(const char* source) { return QCoreApplication::translate("Examples", source); }

constexpr Rgba8 kIvory{236, 226, 205, 255};
constexpr Rgba8 kNavy{28, 44, 80, 255};
constexpr Rgba8 kMadder{150, 38, 40, 255};
constexpr Rgba8 kGold{206, 160, 80, 255};
constexpr Rgba8 kForest{52, 98, 72, 255};
constexpr Rgba8 kSky{122, 160, 196, 255};

Palette paletteOf(std::initializer_list<PaletteEntry> entries)
{
    Palette palette;
    palette.name = "Example";
    palette.entries = entries;
    return palette;
}

/// Distance from a centre, which waves `petals` times around it.
double flower(double x, double y, int petals, double depth) { return std::hypot(x, y) * (1.0 + depth * std::cos(petals * std::atan2(y, x))); }

Rgba8 carpetColor(int x, int y, Size size)
{
    const int edge = std::min({x, y, size.width - 1 - x, size.height - 1 - y});
    if (edge < 6)
        return kNavy;
    if (edge < 9 || (edge >= 27 && edge < 30))
        return kGold;
    if (edge < 27) { // the border, with a row of diamonds
        const int along = edge == std::min(x, size.width - 1 - x) ? y : x;
        return std::abs(edge - 18) + std::abs(along % 20 - 10) < 7 ? kIvory : kMadder;
    }
    // Symmetrical in both directions.
    const double u = std::abs(x + 0.5 - size.width / 2.0);
    const double v = std::abs(y + 0.5 - size.height / 2.0);
    const double medallion = flower(u, v * 0.75, 8, 0.12);
    if (medallion < 12.0)
        return kGold;
    if (medallion < 26.0)
        return kForest;
    if (medallion < 30.0)
        return kIvory;
    if (medallion < 52.0)
        return kMadder;
    if (medallion < 56.0)
        return kGold;
    // In the corners, beside the green of the middle.
    const double corner = flower(u - (size.width / 2.0 - 48.0), v - (size.height / 2.0 - 48.0), 4, 0.25);
    if (corner < 6.0)
        return kGold;
    if (corner < 13.0)
        return kSky;
    if (corner < 15.0)
        return kIvory;
    return kNavy;
}

Rgba8 clothColor(int x, int y)
{
    // Half a repeat further down in every second column of figures.
    const double u = x % 120 - 59.5;
    const double v = (y + x / 120 * 60) % 120 - 59.5;
    const double distance = flower(u, v, 4, 0.25);
    return distance >= 14.0 && distance < 34.0 ? kMadder : kIvory;
}

template <typename Color>
DocumentState drawn(Size size, double pixelsPerCm, const Color& color)
{
    DocumentState state = DocumentState::create(size, kIvory);
    state.properties.pixelsPerInchX = state.properties.pixelsPerInchY = pixelsPerCm * 2.54;
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            state.layers.front().pixels.setPixel(x, y, color(x, y));
    }
    state.metadata.notes = text("An example to try the program with. Its densities, weaves and yarns come from no mill.").toStdString();
    return state;
}

} // namespace

DocumentState exampleCarpet()
{
    constexpr Size kSize{240, 360};
    DocumentState state = drawn(kSize, 4.0, [&](int x, int y) { return carpetColor(x, y, kSize); });
    state.palette = paletteOf({{kIvory, "Ivory"}, {kNavy, "Indigo"}, {kMadder, "Madder"}, {kGold, "Saffron"}, {kForest, "Forest"}, {kSky, "Sky"}});
    PileCarpet carpet;
    if (Result<std::vector<PileFrame>> frames = framesForDesign(state, carpet, 5, 10))
        carpet.frames = std::move(frames).value();
    production::setPileCarpet(state, carpet);
    return state;
}

DocumentState exampleDoubleCloth()
{
    DocumentState state = drawn({240, 240}, 10.0, clothColor);
    state.palette = paletteOf({{kIvory, "Ivory"}, {kMadder, "Madder"}, {kNavy, "Indigo"}});

    TextileData data = defaultTextileData(state);
    data.warp = {{kIvory, 1}};
    data.weft = {{kIvory, 1}};
    addWarpSystem(data, {text("Back warp").toStdString(), {{kNavy, 1}}});
    addWeftSystem(data, {text("Back weft").toStdString(), {{kMadder, 1}}});
    CompoundWeave ground = doubleCloth(DoubleCloth{}, 2, 2);
    ground.id = "example-ground";
    ground.name = text("Double cloth").toStdString();
    // In the figure the layer of the back comes to the face.
    CompoundWeave figure = doubleCloth(DoubleCloth{.faceWarp = 1, .faceWeft = 1, .backWarp = 0, .backWeft = 0, .faceWeave = "twill22s"}, 2, 2);
    figure.id = "example-figure";
    figure.name = text("Layers exchanged").toStdString();
    data.compounds = {ground, figure};
    data.groundWeave = ground.id;
    data.assign(kMadder, figure.id);
    state.extensions[kTextileExtension] = writeTextileData(data);
    return state;
}

void installExamplesFeature(FeatureHost& host)
{
    const auto add = [&host](const QString& id, const QString& label, const QString& name, DocumentState (*make)(), const QString& next) {
        host.addAction(
            MenuId::Help, id, label,
            [&host, name, make, next] {
                host.addDocument(make(), name);
                host.showStatus(next);
            },
            {}, {}, false);
    };
    add(u"help.exampleCarpet"_s, text("Example: &Carpet with Frames"), text("Example Carpet"), exampleCarpet,
        text("Look at it with Textile > Pile Carpet with Frames… and Simulate Carpet or Cloth…"));
    add(u"help.exampleCloth"_s, text("Example: &Double Cloth"), text("Example Cloth"), exampleDoubleCloth,
        text("Look at it with Textile > Cloth and Lift Plan Preview"));
}

} // namespace loom::ui
