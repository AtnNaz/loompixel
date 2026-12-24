#include "pattern_fill/Weave.h"

#include <algorithm>
#include <cassert>
#include <numeric>
#include <utility>

namespace loom {
namespace {

int wrapped(int value, int count)
{
    const int rest = value % count;
    return rest < 0 ? rest + count : rest;
}

Error tooLarge()
{
    return {ErrorCode::LimitExceeded, "A weave may have at most 4096 ends and 4096 picks."};
}

} // namespace

Weave::Weave(int ends, int picks)
    : m_ends(ends), m_picks(picks), m_marks(static_cast<std::size_t>(ends) * static_cast<std::size_t>(picks))
{
}

Result<Weave> Weave::create(int ends, int picks, std::vector<std::uint8_t> marks)
{
    if (ends < 1 || picks < 1)
        return Error{ErrorCode::InvalidArgument, "A weave needs at least one end and one pick."};
    if (ends > kMaxThreads || picks > kMaxThreads)
        return tooLarge();
    Weave weave(ends, picks);
    if (marks.size() != weave.m_marks.size())
        return Error{ErrorCode::InvalidArgument, "The weave draft does not have the stated size."};
    std::transform(marks.begin(), marks.end(), weave.m_marks.begin(),
                   [](std::uint8_t mark) { return static_cast<std::uint8_t>(mark != 0 ? 1 : 0); });
    return weave;
}

Result<Weave> Weave::fromText(std::string_view text)
{
    std::vector<std::uint8_t> marks;
    std::size_t ends = 0;
    std::size_t picks = 0;
    std::size_t rowStart = 0;
    const auto endRow = [&] {
        const std::size_t length = marks.size() - rowStart;
        rowStart = marks.size();
        if (length == 0)
            return true; // "\r\n", or a separator at either end
        if (picks++ == 0)
            ends = length;
        return length == ends;
    };
    const Error uneven{ErrorCode::InvalidArgument, "Every pick of the draft must have the same number of ends."};
    for (const char c : text) {
        if (c == '0' || c == '1') {
            marks.push_back(static_cast<std::uint8_t>(c - '0'));
            if (marks.size() - rowStart > static_cast<std::size_t>(kMaxThreads))
                return tooLarge();
        } else if (c == '/' || c == '\n' || c == '\r') {
            if (!endRow())
                return uneven;
            if (picks > static_cast<std::size_t>(kMaxThreads))
                return tooLarge();
        } else if (c != ' ' && c != '\t') {
            return Error{ErrorCode::InvalidArgument, "Write the draft with 0 and 1, and a / between picks."};
        }
    }
    if (!endRow())
        return uneven;
    if (picks == 0)
        return Error{ErrorCode::InvalidArgument, "The weave draft is empty."};
    return create(static_cast<int>(ends), static_cast<int>(picks), std::move(marks));
}

Weave Weave::plain() { return basket(1); }

Weave Weave::twill(int up, int down, TwillLine line)
{
    assert(up >= 1 && down >= 1 && up + down <= kMaxThreads);
    const int threads = up + down;
    Weave weave(threads, threads);
    for (int pick = 0; pick < threads; ++pick) {
        for (int end = 0; end < threads; ++end) {
            const int phase = line == TwillLine::Z ? end + pick : end - pick;
            weave.set(end, pick, wrapped(phase, threads) < up);
        }
    }
    return weave;
}

Result<Weave> Weave::satin(int threads, int step, bool warpFaced)
{
    if (threads > kMaxThreads)
        return tooLarge();
    if (threads < 5 || step < 2 || step > threads - 2 || std::gcd(threads, step) != 1)
        return Error{ErrorCode::InvalidArgument, "This step does not give a satin weave."};
    Weave weave(threads, threads);
    for (int pick = 0; pick < threads; ++pick) {
        for (int end = 0; end < threads; ++end)
            weave.set(end, pick, (end == pick * step % threads) != warpFaced);
    }
    return weave;
}

Weave Weave::basket(int threads)
{
    assert(threads >= 1 && 2 * threads <= kMaxThreads);
    Weave weave(2 * threads, 2 * threads);
    for (int pick = 0; pick < 2 * threads; ++pick) {
        for (int end = 0; end < 2 * threads; ++end)
            weave.set(end, pick, (end < threads) == (pick < threads));
    }
    return weave;
}

bool Weave::isWarpUp(int end, int pick) const
{
    return m_marks[index(wrapped(end, m_ends), wrapped(pick, m_picks))] != 0;
}

Weave Weave::inverted() const
{
    Weave result = *this;
    for (std::uint8_t& mark : result.m_marks)
        mark = mark != 0 ? 0 : 1;
    return result;
}

Weave Weave::reduced() const
{
    const auto repeatsEvery = [this](int stepEnd, int stepPick) {
        for (int pick = 0; pick < m_picks; ++pick) {
            for (int end = 0; end < m_ends; ++end) {
                if (m_marks[index(end, pick)]
                    != m_marks[index((end + stepEnd) % m_ends, (pick + stepPick) % m_picks)])
                    return false;
            }
        }
        return true;
    };
    int newEnds = 1;
    while (m_ends % newEnds != 0 || !repeatsEvery(newEnds, 0))
        ++newEnds; // ends at m_ends at the latest
    int newPicks = 1;
    while (m_picks % newPicks != 0 || !repeatsEvery(0, newPicks))
        ++newPicks;
    Weave result(newEnds, newPicks);
    for (int pick = 0; pick < newPicks; ++pick) {
        for (int end = 0; end < newEnds; ++end)
            result.set(end, pick, isWarpUp(end, pick));
    }
    return result;
}

std::string Weave::toText() const
{
    std::string text;
    text.reserve(m_marks.size() + static_cast<std::size_t>(m_picks));
    for (int pick = 0; pick < m_picks; ++pick) {
        if (pick > 0)
            text += '/';
        for (int end = 0; end < m_ends; ++end)
            text += m_marks[index(end, pick)] != 0 ? '1' : '0';
    }
    return text;
}

/// Calls visit(float, loose) for every float: along the ends, then the picks.
template <typename Visit>
void Weave::visitFloats(const Visit& visit) const
{
    for (const bool warp : {true, false}) {
        const int threads = warp ? m_ends : m_picks;
        const int length = warp ? m_picks : m_ends;
        for (int thread = 0; thread < threads; ++thread) {
            const auto warpUp = [&](int at) {
                return m_marks[warp ? index(thread, at % length) : index(at % length, thread)] != 0;
            };
            const auto report = [&](int start, int size, bool loose) {
                visit(Float{warp, warpUp(start) == warp, warp ? thread : start, warp ? start : thread, size}, loose);
            };
            // Begin where a float begins, so that none is cut by the repeat.
            int first = 0;
            while (first < length && warpUp(first) == warpUp(first + length - 1))
                ++first;
            if (first == length) {
                report(0, length, true);
                continue;
            }
            for (int at = first; at < first + length;) {
                int size = 1;
                while (warpUp(at + size) == warpUp(at))
                    ++size;
                report(at % length, size, false);
                at += size;
            }
        }
    }
}

FloatAnalysis Weave::analyseFloats() const
{
    FloatAnalysis result;
    visitFloats([&](const Float& item, bool loose) {
        if (loose) {
            ++(item.warp ? result.looseEnds : result.loosePicks);
            return;
        }
        int& longest = item.warp ? (item.face ? result.warpFace : result.warpBack)
                                 : (item.face ? result.weftFace : result.weftBack);
        longest = std::max(longest, item.length);
    });
    const auto up = std::count(m_marks.begin(), m_marks.end(), std::uint8_t{1});
    result.warpShare = static_cast<double>(up) / static_cast<double>(m_marks.size());
    return result;
}

std::vector<Float> Weave::floatsLongerThan(int limit) const
{
    std::vector<Float> result;
    visitFloats([&](const Float& item, bool loose) {
        if (loose || item.length > limit)
            result.push_back(item);
    });
    return result;
}

} // namespace loom
