// Prints timings of expensive engine operations as a Markdown table. It is a
// measuring tool, not a pass/fail test: compare runs from the same machine.

#include "TestImages.h"
#include "core/Parallel.h"
#include "document/Document.h"
#include "fileio/ImageFile.h"
#include "fileio/ProjectFile.h"
#include "rendering/SoftwareRenderer.h"
#include "rendering/VisibleTiles.h"
#include "tools/Tool.h"

#include <QBuffer>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <vector>

using namespace loom;

namespace {

constexpr auto kNoDeadline = TilePyramid::Clock::time_point::max();

void report(const char* name, const std::function<void()>& prepare, const std::function<void()>& run)
{
    std::vector<double> times;
    for (int i = 0; i < 9; ++i) {
        prepare();
        const auto start = std::chrono::steady_clock::now();
        run();
        times.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
    std::sort(times.begin(), times.end());
    std::printf("| %-58s | %9.3f | %9.3f |\n", name, times[times.size() / 2], times.back());
}

ViewTransform viewOf(Size canvas, double zoom)
{
    ViewTransform view;
    view.setViewport({3840, 2160});
    view.setCanvas(canvas);
    view.setZoom(zoom, {0, 0});
    view.center();
    return view;
}

} // namespace

int main()
{
    const auto nothing = [] {};
    const Size large{16384, 16384};
    Document document(test::noisyDesign(large));
    std::printf("Threads: %u. Design: %d x %d, %zu layers, %zu MB of tiles.\n\n", parallelThreadCount(), large.width,
                large.height, document.state().layers.size(),
                (document.state().layers[0].pixels.uniqueBytes() + document.state().layers[1].pixels.uniqueBytes())
                    / (1024 * 1024));
    std::printf("| %-58s | %9s | %9s |\n|%s|%s|%s|\n", "Operation (viewport 3840 x 2160)", "median ms", "worst ms",
                std::string(60, '-').c_str(), std::string(11, '-').c_str(), std::string(11, '-').c_str());

    DocumentState copy;
    report("Snapshot of the document for saving", nothing, [&] { copy = document.snapshot(); });
    copy = {};

    const RapportLayout layout = RapportLayout::single(large);
    ToolRegistry tools;
    registerBasicTools(tools);
    TilePyramid pyramid(4096);
    std::vector<Rgba8> frame(3840 * 2160);
    const ViewStyle style;
    for (const auto& [zoom, label] : {std::pair{1.0, "100 %"}, {0.5, "50 %"}, {1.0 / 8, "12.5 % (whole design)"}}) {
        const ViewTransform view = viewOf(large, zoom);
        report((std::string("Prepare all visible tiles, empty cache, ") + label).c_str(),
               [&] { pyramid.setSource(&document.state()); },
               [&] { pyramid.prepare(distinctTiles(visibleInstances(view, layout)), kNoDeadline); });
        report((std::string("CPU frame, tiles cached, ") + label).c_str(), nothing, [&] {
            renderViewport(pyramid, view, layout, style, {0, 0, 3840, 2160}, frame.data(), 3840);
        });
    }

    for (const auto& [zoom, label] : {std::pair{1.0, "100 %"}, {1.0 / 8, "12.5 %"}}) {
        const ViewTransform view = viewOf(large, zoom);
        pyramid.setSource(&document.state());
        pyramid.prepare(distinctTiles(visibleInstances(view, layout)), kNoDeadline);
        std::unique_ptr<ToolInteraction> stroke;
        int step = 0;
        report((std::string("One pencil move of 40 px, 9 px round, incl. redraw, ") + label).c_str(),
               [&] {
                   if (!stroke)
                       stroke = tools.find("pencil")->begin({.document = document, .tip = {9, BrushShape::Round}},
                                                              {.position = {8000, 8000}});
               },
               [&] {
                   const Rect dirty{8000 + step * 40 - 5, 8000 - 5, 51, 11};
                   stroke->dragged({.position = {8000.0 + ++step * 40, 8000}});
                   pyramid.invalidate(dirty);
                   pyramid.prepare(distinctTiles(visibleInstances(view, layout)), kNoDeadline);
                   renderViewport(pyramid, view, layout, style, view.deviceRegion(dirty), frame.data(), 3840);
               });
        stroke->cancel();
    }

    const DocumentState medium = test::noisyDesign({4096, 4096});
    QByteArray bytes;
    report("Write a 4096 x 4096 project to memory", [&] { bytes.clear(); }, [&] {
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        (void)project::write(medium, buffer);
    });
    report("Read it back", nothing, [&] {
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        (void)project::read(buffer);
    });
    report("Flatten 4096 x 4096 for export", nothing, [&] { (void)flattenToImage(medium); });
    std::printf("\nProject size: %.1f MB for %.1f MB of tiles.\n", static_cast<double>(bytes.size()) / 1048576.0,
                static_cast<double>(medium.layers[0].pixels.uniqueBytes() + medium.layers[1].pixels.uniqueBytes())
                    / 1048576.0);
    return 0;
}
