#include "textile/LiftPlan.h"

#include "core/Parallel.h"

#include <algorithm>
#include <unordered_map>

namespace loom {
namespace {

std::uint64_t hashOf(const LiftPlan::Block& block)
{
    std::uint64_t hash = 0x9E3779B97F4A7C15ULL;
    for (const std::uint64_t word : block) {
        hash = (hash ^ word) * 0xFF51AFD7ED558CCDULL;
        hash ^= hash >> 32;
    }
    return hash;
}

} // namespace

Result<LiftPlan> LiftPlan::build(int ends, int picks, const FillBlocks& fill, const OperationContext& context)
{
    if (ends < 1 || picks < 1)
        return Error{ErrorCode::InvalidArgument, "A lift plan needs at least one end and one pick."};
    if (ends > kMaxThreads || picks > kMaxThreads)
        return Error{ErrorCode::LimitExceeded, "A lift plan may have at most 32768 ends and 32768 picks."};
    LiftPlan plan;
    plan.m_ends = ends;
    plan.m_picks = picks;
    plan.m_columns = (ends + kBlockSide - 1) / kBlockSide;
    plan.m_rows = (picks + kBlockSide - 1) / kBlockSide;
    const std::size_t columns = static_cast<std::size_t>(plan.m_columns);
    plan.m_index.reserve(columns * static_cast<std::size_t>(plan.m_rows));

    const int tail = ends % kBlockSide;
    const std::uint64_t lastColumnMask = tail == 0 ? ~std::uint64_t{0} : (std::uint64_t{1} << tail) - 1;
    struct Row {
        std::vector<Block> blocks;
        std::vector<std::uint64_t> hashes;
    };
    // Blocks are computed in batches, but numbered in one thread: the same
    // design gives the same plan in memory, and the batches bound its size.
    constexpr int kBatch = 32;
    std::vector<Row> batch(static_cast<std::size_t>(std::min(kBatch, plan.m_rows)));
    std::unordered_multimap<std::uint64_t, std::uint32_t> known;
    for (int first = 0; first < plan.m_rows; first += kBatch) {
        const int count = std::min(kBatch, plan.m_rows - first);
        parallelFor(static_cast<std::size_t>(count), [&](std::size_t job) {
            if (context.isCancelled())
                return;
            Row& row = batch[job];
            row.blocks.assign(columns, Block{});
            row.hashes.resize(columns);
            const int blockRow = first + static_cast<int>(job);
            fill(blockRow, row.blocks);
            for (std::uint64_t& word : row.blocks.back())
                word &= lastColumnMask;
            const int usedPicks = std::min(kBlockSide, picks - blockRow * kBlockSide);
            for (std::size_t column = 0; column < columns; ++column) {
                Block& block = row.blocks[column];
                std::fill(block.begin() + usedPicks, block.end(), 0);
                row.hashes[column] = hashOf(block);
            }
        });
        if (context.isCancelled())
            return cancelledError();
        for (int job = 0; job < count; ++job) {
            const Row& row = batch[static_cast<std::size_t>(job)];
            for (std::size_t column = 0; column < columns; ++column) {
                const auto [from, to] = known.equal_range(row.hashes[column]);
                const auto same = std::find_if(from, to, [&](const auto& entry) {
                    return plan.m_blocks[entry.second] == row.blocks[column];
                });
                if (same != to) {
                    plan.m_index.push_back(same->second);
                    continue;
                }
                const auto number = static_cast<std::uint32_t>(plan.m_blocks.size());
                known.emplace(row.hashes[column], number);
                plan.m_blocks.push_back(row.blocks[column]);
                plan.m_index.push_back(number);
            }
        }
        context.report(static_cast<double>(first + count) / plan.m_rows);
    }
    plan.m_blocks.shrink_to_fit();
    return plan;
}

std::size_t LiftPlan::memoryBytes() const
{
    return m_index.capacity() * sizeof(std::uint32_t) + m_blocks.capacity() * sizeof(Block);
}

bool operator==(const LiftPlan& a, const LiftPlan& b)
{
    if (a.m_ends != b.m_ends || a.m_picks != b.m_picks)
        return false;
    for (int row = 0; row < a.m_rows; ++row) {
        for (int column = 0; column < a.m_columns; ++column) {
            if (a.block(column, row) != b.block(column, row))
                return false;
        }
    }
    return true;
}

LiftPlan::Block transposed(const LiftPlan::Block& block)
{
    // Exchanges ever smaller quarters (Warren, Hacker's Delight, 7-3).
    LiftPlan::Block result = block;
    std::uint64_t mask = 0x00000000FFFFFFFFULL;
    for (std::size_t half = 32; half != 0; half >>= 1, mask ^= mask << half) {
        for (std::size_t k = 0; k < result.size(); k = ((k | half) + 1) & ~half) {
            const std::uint64_t swap = ((result[k] >> half) ^ result[k | half]) & mask;
            result[k] ^= swap << half;
            result[k | half] ^= swap;
        }
    }
    return result;
}

} // namespace loom
