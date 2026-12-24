// Prints how long the surface simulation takes, as a Markdown table. Like
// loom_benchmark it measures and never fails. With a folder as its argument it
// also writes sample pictures there, for judging the look of the materials.

#include "core/Parallel.h"
#include "simulation/SurfaceSimulation.h"

#include <QDir>
#include <QImage>
#include <QString>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using namespace loom::simulation;

namespace {

/// A rug with a border and a medallion, at `pitch` mm per tuft.
DocumentState rug(Size size, double pitchX, double pitchY)
{
    constexpr Rgba8 kNavy{30, 42, 78, 255};
    constexpr Rgba8 kRed{152, 32, 38, 255};
    constexpr Rgba8 kCream{232, 220, 192, 255};
    constexpr Rgba8 kGold{196, 148, 62, 255};
    constexpr Rgba8 kGreen{74, 96, 70, 255};
    DocumentState state = DocumentState::create(size, kRed);
    state.properties.pixelsPerInchX = 25.4 / pitchX;
    state.properties.pixelsPerInchY = 25.4 / pitchY;
    TileGrid& pixels = state.layers.front().pixels;
    const double unit = std::min(size.width, size.height) / 100.0;
    for (int y = 0; y < size.height; ++y) {
        int start = 0;
        Rgba8 current = kRed;
        for (int x = 0; x <= size.width; ++x) {
            Rgba8 color = current;
            if (x < size.width) {
                const double edge = std::min({x, y, size.width - 1 - x, size.height - 1 - y}) / unit;
                const double dx = std::abs(x - size.width / 2.0) / unit;
                const double dy = std::abs(y - size.height / 2.0) / unit * size.width / size.height;
                const double diamond = dx + dy;
                const double wave = std::abs(std::fmod((x + y) / unit, 8.0) - 4.0) + std::abs(std::fmod((x - y) / unit + 800.0, 8.0) - 4.0);
                color = kRed;
                if (edge < 2.0)
                    color = kNavy;
                else if (edge < 3.0)
                    color = kGold;
                else if (edge < 12.0)
                    color = wave < 2.2 ? kGold : wave < 3.4 ? kRed : kNavy;
                else if (edge < 13.0)
                    color = kCream;
                else if (diamond < 6.0)
                    color = kCream;
                else if (diamond < 9.0)
                    color = kGreen;
                else if (diamond < 22.0)
                    color = std::fmod(diamond, 4.0) < 1.0 ? kGold : kNavy;
                else if (diamond < 24.0)
                    color = kCream;
                else if (std::fmod(diamond, 9.0) < 1.0)
                    color = kGold;
            }
            if (x == 0)
                current = color;
            if (!(color == current) || x == size.width) {
                pixels.fillSpan(y, start, x, current);
                start = x;
                current = color;
            }
        }
    }
    return state;
}

struct Scene {
    std::string name;
    Construction construction;
    std::string material;
    std::string weave;
};

Settings settingsFor(const Scene& scene)
{
    Settings settings;
    settings.construction = scene.construction;
    settings.material = builtInMaterial(scene.material);
    settings.weave = scene.weave;
    return settings;
}

std::vector<Rgba8> draw(const SurfaceSimulation& simulation, const Rect& area, double scale, Rendering rendering)
{
    std::vector<Rgba8> pixels(static_cast<std::size_t>(area.size().area()));
    simulation.render(area, scale, rendering, pixels.data(), area.width);
    return pixels;
}

void save(const QString& path, const std::vector<Rgba8>& pixels, Size size)
{
    const QImage image(reinterpret_cast<const uchar*>(pixels.data()), size.width, size.height, size.width * 4, QImage::Format_RGBA8888);
    if (!image.save(path))
        std::fprintf(stderr, "Could not write %s\n", qPrintable(path));
}

/// `size` pixels around the middle of the design.
Rect middle(const SurfaceSimulation& simulation, double scale, Size size)
{
    const Rect all = simulation.pictureArea(scale);
    return Rect{all.x + (all.width - size.width) / 2, all.y + (all.height - size.height) / 2, size.width, size.height};
}

const std::vector<Scene>& scenes()
{
    static const std::vector<Scene> all{
        {"cut-wool", Construction::CutPile, "wool", "plain"},
        {"cut-viscose", Construction::CutPile, "viscose", "plain"},
        {"cut-silk", Construction::CutPile, "silk", "plain"},
        {"loop-wool", Construction::LoopPile, "wool", "plain"},
        {"loop-polypropylene", Construction::LoopPile, "polypropylene", "plain"},
        {"flat-cotton-plain", Construction::FlatWeave, "cotton", "plain"},
        {"flat-jute-plain", Construction::FlatWeave, "jute", "plain"},
        {"flat-wool-twill", Construction::FlatWeave, "wool", "twill22"},
        {"flat-silk-satin", Construction::FlatWeave, "silk", "satin8"},
    };
    return all;
}

void writeSamples(const QString& folder)
{
    QDir().mkpath(folder);
    const auto design = std::make_shared<const DesignSource>(rug({300, 420}, 2.0, 2.0), false);
    const Size size{900, 640};
    save(folder + QStringLiteral("/flat-design.png"), draw(SurfaceSimulation(design, {}), {0, 0, 300, 420}, 0.5, Rendering::Flat), {300, 420});
    for (const Scene& scene : scenes()) {
        const SurfaceSimulation simulation(design, settingsFor(scene));
        const QString name = folder + QLatin1Char('/') + QString::fromStdString(scene.name);
        for (const auto& [tuft, label] : {std::pair{2.0, "far"}, {8.0, "near"}, {30.0, "close"}, {110.0, "macro"}}) {
            const double scale = tuft / simulation.pitch().x;
            const Rect area = middle(simulation, scale, size).translated(static_cast<int>(tuft * 6), 0);
            save(name + QLatin1Char('-') + QLatin1String(label) + QStringLiteral(".png"), draw(simulation, area, scale, Rendering::Detailed), size);
        }
        const double whole = 640.0 / (420 * 2.0);
        const Rect area = simulation.pictureArea(whole);
        save(name + QStringLiteral("-whole.png"), draw(simulation, area, whole, Rendering::Detailed), area.size());
    }
}

template <typename Run>
void report(const std::string& name, double pixels, const Run& run)
{
    std::vector<double> times;
    for (int i = 0; i < 7; ++i) {
        const auto start = std::chrono::steady_clock::now();
        run();
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::sort(times.begin(), times.end());
    const double median = times[times.size() / 2];
    std::printf("| %-62s | %9.1f | %9.1f | ", name.c_str(), median, times.back());
    if (pixels > 0.0)
        std::printf("%9.1f |\n", pixels / 1000.0 / median);
    else
        std::printf("%9s |\n", "");
}

} // namespace

int main(int argc, char** argv)
{
    if (argc > 1) {
        writeSamples(QString::fromLocal8Bit(argv[1]));
        return EXIT_SUCCESS;
    }
    const Size screen{1920, 1080};
    const double pixels = static_cast<double>(screen.area());
    const auto small = std::make_shared<const DesignSource>(rug({1600, 2400}, 1.25, 1.25), false);
    std::printf("Threads: %u. Picture: %d x %d pixels.\n\n", parallelThreadCount(), screen.width, screen.height);
    std::printf("| %-62s | %9s | %9s | %9s |\n|%s|%s:|%s:|%s:|\n", "Rendering", "median ms", "worst ms", "Mpixel/s",
                std::string(64, '-').c_str(), std::string(10, '-').c_str(), std::string(10, '-').c_str(), std::string(10, '-').c_str());
    for (const std::size_t index : {0U, 3U, 5U}) {
        const Scene& scene = scenes()[index];
        const SurfaceSimulation simulation(small, settingsFor(scene));
        report(scene.name + ", set up for a new material", 0.0, [&] {
            const SurfaceSimulation fresh(small, settingsFor(scene));
            fresh.prepare(1.0, Rendering::Detailed);
            fresh.prepare(0.2, Rendering::Averaged);
        });
        for (const double tuft : {0.5, 1.25, 2.0, 4.0, 10.0, 40.0, 160.0}) {
            const double scale = tuft / simulation.pitch().x;
            const Rect area = middle(simulation, scale, screen);
            std::vector<Rgba8> out(static_cast<std::size_t>(screen.area()));
            char label[96];
            std::snprintf(label, sizeof label, "%s, %.2f pixels for each tuft", scene.name.c_str(), tuft);
            report(label, pixels, [&] { simulation.render(area, scale, Rendering::Detailed, out.data(), screen.width); });
        }
    }
    const DocumentState large = rug({16384, 16384}, 1.0, 1.0);
    const Settings settings = settingsFor(scenes().front());
    const double fit = 1080.0 / 16384.0;
    report("16384 x 16384 tufts, whole, first picture", pixels, [&] {
        const SurfaceSimulation simulation(std::make_shared<const DesignSource>(large, false), settings);
        (void)draw(simulation, simulation.pictureArea(fit), fit, Rendering::Detailed);
    });
    const SurfaceSimulation simulation(std::make_shared<const DesignSource>(large, false), settings);
    report("16384 x 16384 tufts, whole, next pictures", pixels,
           [&] { (void)draw(simulation, simulation.pictureArea(fit), fit, Rendering::Detailed); });
    return EXIT_SUCCESS;
}
