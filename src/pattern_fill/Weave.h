#pragma once

#include "core/Result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace loom {

/// Direction of a twill line as seen on the cloth: Z rises to the right like
/// the middle stroke of the letter, S falls to the right.
enum class TwillLine { S, Z };

/// A stretch of thread that lies on one side of the cloth without being bound.
/// Repeats are taken into account, so it may run past the end of the draft.
struct Float {
    bool warp = false; ///< an end; otherwise a pick
    bool face = false; ///< on the face of the cloth; otherwise on the back
    int end = 0;       ///< where it starts
    int pick = 0;
    int length = 0; ///< threads it passes over
    friend bool operator==(const Float&, const Float&) = default;
};

/// Longest floats and the balance of a weave. A thread that is never bound has
/// no float length; it is counted as loose instead.
struct FloatAnalysis {
    int warpFace = 0;
    int warpBack = 0;
    int weftFace = 0;
    int weftBack = 0;
    int looseEnds = 0;
    int loosePicks = 0;
    double warpShare = 0.0; ///< part of the face that shows warp, 0..1
};

/// One repeat of a weave as a binary matrix, ends (warp threads) by picks (weft
/// threads). Where it is set, the end lies above the pick and the warp shows.
///
/// End 0 is on the left and pick 0 at the top, the way designs are stored; so
/// pick p of the weave falls on row p of a design with one pixel per thread.
/// Always has at least one end and one pick.
class Weave {
public:
    static constexpr int kMaxThreads = 4096; ///< in each direction

    /// `marks` holds the picks one after another; anything but 0 means warp up.
    [[nodiscard]] static Result<Weave> create(int ends, int picks, std::vector<std::uint8_t> marks);
    /// Reads picks of 0 and 1 from top to bottom, separated by "/" or line
    /// breaks: "10/01" is plain weave. Spaces are ignored.
    [[nodiscard]] static Result<Weave> fromText(std::string_view text);

    [[nodiscard]] static Weave plain();
    /// `up` picks over, `down` picks under: twill(2, 1, ...) is the 2/1 twill.
    /// Both must be at least 1.
    [[nodiscard]] static Weave twill(int up, int down, TwillLine line);
    /// Binding points move by `step` ends from pick to pick. Fails unless the
    /// step is between 2 and threads - 2 and shares no divisor with `threads`.
    [[nodiscard]] static Result<Weave> satin(int threads, int step, bool warpFaced);
    /// Hopsack: plain weave with `threads` ends and picks working together.
    [[nodiscard]] static Weave basket(int threads);

    [[nodiscard]] int ends() const { return m_ends; }
    [[nodiscard]] int picks() const { return m_picks; }
    /// Any position; the weave repeats without end.
    [[nodiscard]] bool isWarpUp(int end, int pick) const;

    /// The back of the cloth seen through from the face: warp and weft swapped.
    [[nodiscard]] Weave inverted() const;
    /// The smallest weave with the same endless repeat.
    [[nodiscard]] Weave reduced() const;
    [[nodiscard]] std::string toText() const;

    [[nodiscard]] FloatAnalysis analyseFloats() const;
    /// Every float longer than `limit`; loose threads are listed with the length
    /// of the whole repeat. Ends come first, each from top to bottom.
    [[nodiscard]] std::vector<Float> floatsLongerThan(int limit) const;

    friend bool operator==(const Weave&, const Weave&) = default;

private:
    Weave(int ends, int picks);
    [[nodiscard]] std::size_t index(int end, int pick) const
    {
        return static_cast<std::size_t>(pick) * static_cast<std::size_t>(m_ends) + static_cast<std::size_t>(end);
    }
    void set(int end, int pick, bool up) { m_marks[index(end, pick)] = up ? 1 : 0; }
    template <typename Visit>
    void visitFloats(const Visit& visit) const;

    int m_ends = 1;
    int m_picks = 1;
    std::vector<std::uint8_t> m_marks; ///< 0 or 1, picks one after another
};

} // namespace loom
