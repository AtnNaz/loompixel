#pragma once

#include "core/Result.h"
#include "operations/Operation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace loom {

/// Which end is lifted at which pick, for a whole repeat of the cloth. A set bit
/// means "warp up": the end lies above the pick and shows on the face.
///
/// End 0 is the left column of the design and pick 0 its top row, as in Weave.
/// The bits are kept in blocks of 64 x 64 threads, and equal blocks only once.
/// Woven areas repeat, so most plans need a small part of the 128 MB that the
/// largest one takes at worst.
class LiftPlan {
public:
    static constexpr int kMaxThreads = 32768; ///< in each direction
    static constexpr int kBlockSide = 64;
    /// One word per pick; bit n belongs to the n-th end of the block.
    using Block = std::array<std::uint64_t, kBlockSide>;
    /// Fills the blocks of 64 picks, from left to right. Called from several
    /// threads. The blocks come cleared; bits beyond the plan are ignored.
    using FillBlocks = std::function<void(int blockRow, std::vector<Block>& blocks)>;

    LiftPlan() = default; ///< no threads at all
    [[nodiscard]] static Result<LiftPlan> build(int ends, int picks, const FillBlocks& fill,
                                                const OperationContext& context = {});

    [[nodiscard]] int ends() const { return m_ends; }
    [[nodiscard]] int picks() const { return m_picks; }
    [[nodiscard]] bool isEmpty() const { return m_index.empty(); }
    [[nodiscard]] int blockColumns() const { return m_columns; }
    [[nodiscard]] int blockRows() const { return m_rows; }
    /// Bits beyond the last end or pick are 0.
    [[nodiscard]] const Block& block(int column, int row) const
    {
        return m_blocks[m_index[static_cast<std::size_t>(row) * static_cast<std::size_t>(m_columns)
                                + static_cast<std::size_t>(column)]];
    }
    /// 64 ends of one pick, beginning with end 64 * column.
    [[nodiscard]] std::uint64_t word(int column, int pick) const
    {
        return block(column, pick / kBlockSide)[static_cast<std::size_t>(pick % kBlockSide)];
    }
    /// The position must lie within the plan.
    [[nodiscard]] bool isWarpUp(int end, int pick) const
    {
        return (word(end / kBlockSide, pick) >> (end % kBlockSide) & 1U) != 0;
    }
    [[nodiscard]] std::size_t memoryBytes() const;

    /// Compares the marks, not how they are stored.
    friend bool operator==(const LiftPlan& a, const LiftPlan& b);

private:
    int m_ends = 0;
    int m_picks = 0;
    int m_columns = 0;
    int m_rows = 0;
    std::vector<std::uint32_t> m_index; ///< block number per place, row by row
    std::vector<Block> m_blocks;
};

/// Exchanges ends and picks: bit c of word r moves to bit r of word c.
[[nodiscard]] LiftPlan::Block transposed(const LiftPlan::Block& block);

} // namespace loom
