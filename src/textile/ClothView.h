#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "core/Result.h"
#include "operations/Operation.h"
#include "textile/LiftPlan.h"
#include "textile/PlanCheck.h"
#include "textile/PlanRenderer.h"
#include "textile/TextileData.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace loom {

/// Where the threads of several systems lie side by side and where above one
/// another, in one direction. A round of the order is divided into as many cells
/// as the system with the most threads has in it; each system covers all of them.
class ThreadCells {
public:
    ThreadCells() = default;
    ThreadCells(const SystemOrder& order, int systems);

    [[nodiscard]] int round() const { return m_round; }  ///< threads
    [[nodiscard]] int cells() const { return m_cells; }  ///< in one round
    [[nodiscard]] int systems() const { return m_systems; }
    [[nodiscard]] int cellsOf(int threads) const { return threads / m_round * m_cells; }
    /// The thread of a system that lies in a cell, counted over the whole cloth.
    [[nodiscard]] int threadAt(int cell, int system) const
    {
        return cell / m_cells * m_round
            + m_offsets[static_cast<std::size_t>(cell % m_cells) * static_cast<std::size_t>(m_systems)
                        + static_cast<std::size_t>(system)];
    }
    /// The system with a thread of its own in every cell.
    [[nodiscard]] int finest() const { return m_finest; }
    /// First cell that a thread covers.
    [[nodiscard]] int cellOf(int thread) const { return thread / m_round * m_cells + m_first[static_cast<std::size_t>(thread % m_round)]; }

private:
    int m_round = 1;
    int m_cells = 1;
    int m_systems = 1;
    int m_finest = 0;
    std::vector<int> m_offsets{0}; ///< per cell and system: the thread within the round
    std::vector<int> m_first{0};   ///< per thread of the round: its first cell
};

enum class ClothSide { Face, Back };

/// The threads one sees in a cell; several lie side by side there.
struct VisibleThreads {
    struct Thread {
        bool warp = false;
        int number = 0;
    };
    std::array<Thread, TextileData::kMaxSystems> list{};
    int count = 0;
};

/// Reduced pictures of both sides; ClothView needs them for small scales.
struct ClothOverviews {
    struct Picture {
        Size size;
        std::vector<Rgba8> pixels;
    };
    std::array<Picture, 2> sides; ///< by ClothSide
};

/// Draws the face or the back of a cloth with several thread systems.
///
/// In a cell one end of every warp system and one pick of every weft system cross.
/// An end shows on the face where it lies above all those picks, a pick where it
/// lies above all those ends. If no thread lies above all others, the one above the
/// most of them is shown. The back is drawn as one sees it after turning the cloth
/// over from left to right.
class ClothView {
public:
    /// Keeps references to both. The size of the plan must be a whole number of rounds.
    ClothView(const LiftPlan& plan, const TextileData& data, std::shared_ptr<const ClothOverviews> overviews = {});

    [[nodiscard]] Size cells() const { return {m_warpCells.cellsOf(m_plan.ends()), m_weftCells.cellsOf(m_plan.picks())}; }
    [[nodiscard]] VisibleThreads visible(ClothSide side, Point cell) const;
    [[nodiscard]] Rgba8 colorOf(VisibleThreads::Thread thread) const
    {
        return (thread.warp ? m_warp : m_weft)[static_cast<std::size_t>(thread.number)];
    }
    /// Ends and picks that cross in a cell.
    [[nodiscard]] Rect threadsAt(ClothSide side, Point cell) const;

    /// Where some threads are to be seen, in cells of one side.
    [[nodiscard]] Rect cellsOf(ClothSide side, const Rect& threads) const;

    /// Calculates the pictures for scales of 16 cells per pixel and more.
    [[nodiscard]] Result<std::shared_ptr<const ClothOverviews>> overviews(const OperationContext& context = {}) const;

    /// As PlanRenderer::render(), with a cell in place of a thread. Without
    /// overviews small scales take much longer.
    void render(ClothSide side, PlanScale scale, const Rect& area, Rgba8* dst, std::ptrdiff_t stride) const;

private:
    [[nodiscard]] Rgba8 average(ClothSide side, const Rect& cells) const;

    const LiftPlan& m_plan;
    ThreadCells m_warpCells;
    ThreadCells m_weftCells;
    std::vector<Rgba8> m_warp; ///< per end
    std::vector<Rgba8> m_weft; ///< per pick
    std::shared_ptr<const ClothOverviews> m_overviews;
};

/// Every float of the ends, or of the picks, that is longer than its limit, and every
/// thread that is never bound. For cloths with any number of systems.
[[nodiscard]] Result<std::vector<Float>> allLongFloats(const LiftPlan& plan, const TextileData& data, const FloatLimits& limits, bool warp,
                                                       const OperationContext& context = {},
                                                       const std::function<bool(const Float&)>& wanted = {}); ///< leaves out the others

/// Floats of a cloth with several systems. A thread floats on the face while it
/// lies above everything it crosses, and on the back while it lies below. What is
/// hidden between two layers is no float. Lengths count cells, that is picks or
/// ends of the system with the most threads. A thread is never bound if it stays on
/// the same side of all threads of each system.
[[nodiscard]] Result<PlanFloats> analyseLayeredFloats(const LiftPlan& plan, const TextileData& data, const FloatLimits& limits,
                                                      const OperationContext& context = {});

} // namespace loom
