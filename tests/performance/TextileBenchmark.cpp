// Prints time and peak memory of the weaving functions for a large design with several
// thread systems and for a pile carpet. A measuring tool, not a pass/fail test.

#include "color_operations/ColorOperations.h"
#include "production/PileStorage.h"
#include "production/ProductionAnalysis.h"
#include "simulation/PlannedCloth.h"
#include "textile/CompoundWeave.h"
#include "textile/FloatRepair.h"
#include "textile/JacquardJob.h"
#include "textile/PileCarpet.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#endif

using namespace loom;

namespace {

double peakMegabytes()
{
#ifdef _WIN32
    return 0.0;
#else
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
    return static_cast<double>(usage.ru_maxrss) / (1024.0 * 1024.0);
#else
    return static_cast<double>(usage.ru_maxrss) / 1024.0;
#endif
#endif
}

template <typename Work>
auto measure(const char* name, const Work& work)
{
    const auto start = std::chrono::steady_clock::now();
    auto result = work();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!result) {
        std::printf("%s failed: %s\n", name, result.error().message.c_str());
        std::exit(1);
    }
    std::printf("| %-52s | %8.2f s | %8.0f MB |\n", name, seconds, peakMegabytes());
    std::fflush(stdout);
    return std::move(result).value();
}

/// Overlapping diamonds in eight colours.
DocumentState ornament(int side)
{
    DocumentState state = DocumentState::create({side, side}, kWhite);
    std::vector<Rgba8> row(static_cast<std::size_t>(side));
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const int d = std::abs(x % 240 - 120) + std::abs(y % 200 - 100);
            const int color = (d / 30 + x / 240 * 3) % 8;
            row[static_cast<std::size_t>(x)] = {static_cast<std::uint8_t>(30 * color), static_cast<std::uint8_t>(200 - 20 * color), 60, 255};
        }
        state.layers[0].pixels.writeRect(Rect{0, y, side, 1}, row.data(), side);
    }
    return state;
}

} // namespace

int main(int count, char** arguments)
{
    const int side = count > 1 ? std::atoi(arguments[1]) : 4096;
    const DocumentState design = ornament(side);
    std::printf("Design of %d x %d pixels, eight colours. The memory is the peak so far.\n\n", side, side);

    // A scan has noise, and with it a million colours.
    OperationRegistry registry;
    registerColorOperations(registry);
    DocumentState scan = design;
    std::vector<Rgba8> noisy(static_cast<std::size_t>(side));
    std::uint32_t random = 1;
    for (int y = 0; y < side; ++y) {
        scan.layers[0].pixels.readRect(Rect{0, y, side, 1}, noisy.data(), side);
        for (Rgba8& pixel : noisy) {
            random = random * 1664525U + 1013904223U;
            pixel = {static_cast<std::uint8_t>(std::min(255U, pixel.r + (random >> 28))), static_cast<std::uint8_t>(std::min(255U, pixel.g + (random >> 24 & 15U))),
                     static_cast<std::uint8_t>(std::min(255U, pixel.b + (random >> 20 & 15U))), 255};
        }
        scan.layers[0].pixels.writeRect(Rect{0, y, side, 1}, noisy.data(), side);
    }
    for (const char* method : {"kMeans", "distinct"})
        (void)measure(method, [&] { return registry.run("colors.reduce", scan, {{"count", std::int64_t{8}}, {"method", std::string(method)}, {"layers", std::string("all")}}); });

    TextileData data;
    data.warp = {{kBlack, 1}};
    addWarpSystem(data, {"Back", {{kWhite, 1}}});
    addWeftSystem(data, {"Back", {{kBlack, 1}}});
    DoubleCloth structure;
    structure.faceWeave = "satin8";
    CompoundWeave compound = doubleCloth(structure, 2, 2);
    compound.id = compound.name = "c";
    data.compounds.push_back(compound);
    data.groundWeave = "c";
    data.machine.maxWarpFloat = 5;
    data.machine.maxWeftFloat = 5;
    const JacquardJob job = measure("Double cloth: plan, floats, checks and pictures", [&] { return prepareJacquard(design, data); });
    std::printf("  %d ends x %d picks, %llu long warp floats\n", job.plan.ends(), job.plan.picks(), static_cast<unsigned long long>(job.floats.warpCount));
    RepairOptions options;
    options.limits = floatLimits(data.machine);
    options.only = job.floats.warp;
    (void)measure("Repairing the hundred longest floats", [&] { return repairFloats(design, data, job.plan, options); });
    if (simulation::canWeave(simulation::wovenSize(design.size, data)))
        (void)measure("Double cloth for the simulation", [&] { return simulation::weaveDesign(design, data, {}, ClothSide::Face); });

    PileCarpet carpet;
    carpet.deadCrimp = 5.0;
    carpet.frames = measure("Six frames for eight pile yarns", [&] { return framesForDesign(design, carpet, 6); });
    (void)measure("Pile carpet: frame of every tuft and dead yarn", [&] { return PilePlan::build(design, carpet); });
    DocumentState carpetDesign = design;
    production::setPileCarpet(carpetDesign, carpet);
    (void)measure("Consumption with frames", [&] { return production::measureDesign(carpetDesign); });
    if (simulation::canWeave(design.size))
        (void)measure("Pile carpet for the simulation", [&] { return simulation::weaveCarpet(design, carpet, false); });
    return 0;
}
