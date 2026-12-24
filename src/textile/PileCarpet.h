#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/PlanCheck.h"
#include "textile/TextileData.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// Carpets whose pile yarns come from frames. A frame has one pile thread for every
// tuft across the carpet. In each tuft one frame makes the pile; the threads of the
// others lie unseen in the ground ("dead" yarn).

namespace loom {

enum class PileKind { Cut, Loop };

struct PileFrame {
    std::string name;
    std::vector<ThreadGroup> colors{{kBlack, 1}}; ///< of its threads from the left edge on, repeated
    friend bool operator==(const PileFrame&, const PileFrame&) = default;
};

/// What a colour of the design means. Without a rule a colour is made by the pile
/// yarn of the same colour, in the way that is set for the whole carpet.
struct PileRule {
    Rgba8 design;
    std::optional<Rgba8> yarn; ///< nothing: no pile, the ground shows
    int frame = -1;            ///< counted from 0; negative: the first one with the yarn
    PileKind kind = PileKind::Cut;
    std::optional<double> height; ///< mm above the ground, if not that of the whole carpet
    friend bool operator==(const PileRule&, const PileRule&) = default;
};

struct PileCarpet {
    static constexpr std::size_t kMaxFrames = 32;
    static constexpr std::size_t kMaxRules = 256; ///< also the most colours a design may have here
    static constexpr int kMaxTuftsPerPixel = 16;
    static constexpr std::size_t kMaxGroups = 100000; ///< of threads in all frames together
    static constexpr double kMaxHeight = 1000.0;
    static constexpr double kMaxDeadCrimp = 100.0;

    std::vector<PileFrame> frames;
    std::vector<PileRule> rules;
    PileKind kind = PileKind::Cut;
    /// Two carpets at once whose pile is cut apart. They face each other, so the
    /// lower one shows the design mirrored.
    bool faceToFace = false;
    /// Where no frame has the yarn, the most similar one at that place is taken.
    bool substitute = false;
    int tuftsPerPixelX = 1;
    int tuftsPerPixelY = 1;
    int machineFrames = 0; ///< frames the machine can take; 0: not entered
    std::optional<double> deadCrimp; ///< percent of extra length of the dead yarn

    [[nodiscard]] const PileRule* findRule(Rgba8 design) const;
    /// The rule for a colour, or what holds without one.
    [[nodiscard]] PileRule ruleFor(Rgba8 design) const;
    void setRule(const PileRule& rule); ///< one that says nothing new is removed

    friend bool operator==(const PileCarpet&, const PileCarpet&) = default;
};
/// Data that does not pass this must not be stored or calculated with.
[[nodiscard]] Status checkPileCarpet(const PileCarpet& carpet);

/// Which frame makes each tuft. Rows of tufts within one pixel are alike.
class PilePlan {
public:
    static constexpr std::uint8_t kNoPile = 0;
    static constexpr std::uint8_t kMissing = 255; ///< no frame has the yarn here

    struct DesignColor {
        PileRule rule;
        std::uint64_t pixels = 0;
        std::uint64_t tufts = 0;       ///< that this colour asks for
        std::uint64_t missing = 0;     ///< of them without a frame
        std::uint64_t substituted = 0; ///< of them in the most similar yarn instead
        std::optional<Point> firstMissing; ///< a design pixel; also the first substituted one
    };
    /// Threads of one colour in one frame. Tufts are places along a thread.
    struct ThreadUse {
        int frame = 0;
        Rgba8 color;
        int threads = 0;
        std::uint64_t pile = 0; ///< tufts it makes
        std::uint64_t dead = 0; ///< tufts that it passes in the ground
    };

    [[nodiscard]] Size design() const { return m_design; }
    [[nodiscard]] Size tufts() const { return m_tufts; }
    [[nodiscard]] const std::vector<DesignColor>& colors() const { return m_colors; } ///< most used first
    [[nodiscard]] const std::vector<ThreadUse>& threads() const { return m_threads; } ///< by frame
    [[nodiscard]] std::uint64_t pileTufts() const { return m_pileTufts; }
    [[nodiscard]] std::uint64_t deadTufts() const { return m_deadTufts; }
    [[nodiscard]] std::uint64_t transparentPixels() const { return m_transparent; }
    /// The most pile yarns that one column of tufts asks for, and where.
    [[nodiscard]] int mostYarnsInColumn() const { return m_mostYarns; }
    [[nodiscard]] int columnWithMostYarns() const { return m_mostYarnsColumn; }

    /// Frame (from 1), kNoPile or kMissing of a flattened design pixel in a column of tufts.
    [[nodiscard]] std::uint8_t frameAt(Rgba8 pixel, int column) const;
    /// The colour of a thread. `frame` counts from 1.
    [[nodiscard]] Rgba8 threadColor(int frame, int column) const
    {
        return m_threadColors[static_cast<std::size_t>(frame - 1) * static_cast<std::size_t>(m_tufts.width) + static_cast<std::size_t>(column)];
    }
    /// The yarn that a pixel asks for; nothing without pile.
    [[nodiscard]] std::optional<Rgba8> wantedYarn(Rgba8 pixel) const;

    /// Fails for designs with more colours than PileCarpet::kMaxRules.
    [[nodiscard]] static Result<PilePlan> build(const DocumentState& state, const PileCarpet& carpet, const OperationContext& context = {});

private:
    [[nodiscard]] int indexOf(Rgba8 pixel) const;

    Size m_design;
    Size m_tufts;
    std::vector<DesignColor> m_colors;
    std::unordered_map<std::uint32_t, int> m_index; ///< by colour without its opacity
    std::vector<std::uint8_t> m_frames;  ///< colours x columns of tufts
    std::vector<Rgba8> m_threadColors;   ///< frames x columns of tufts
    std::vector<ThreadUse> m_threads;
    std::uint64_t m_pileTufts = 0;
    std::uint64_t m_deadTufts = 0;
    std::uint64_t m_transparent = 0;
    int m_mostYarns = 0;
    int m_mostYarnsColumn = 0;
};

/// What does not fit together. Places are in design pixels.
[[nodiscard]] std::vector<Finding> checkPile(const PileCarpet& carpet, const PilePlan& plan);

/// Below this distance (CIEDE2000) two yarns count as hardly different: one tells them
/// apart side by side, but hardly in a carpet.
inline constexpr double kAlikeYarns = 6.0;
/// The rules with one yarn for colours whose yarns are hardly different: that of the
/// colour with the most pixels.
[[nodiscard]] PileCarpet withJoinedYarns(PileCarpet carpet, const PilePlan& plan);

/// Frames for the yarns that the design asks for, at most `maximum`. The yarns with
/// the most tufts get a frame of their own; the others share the last frames, each
/// thread with the yarn that its column needs. What finds no thread is reported by
/// checkPile() afterwards. Neighbouring threads get the same yarn in stripes of at
/// least `narrowest` threads, which costs a few tufts and saves work at the creel.
[[nodiscard]] Result<std::vector<PileFrame>> framesForDesign(const DocumentState& state, const PileCarpet& carpet, int maximum, int narrowest = 1,
                                                             const OperationContext& context = {});

enum class PileLook {
    Upper,  ///< the only carpet, or the upper one of two, from its pile side
    Lower,  ///< the lower one from its pile side
    Frames, ///< every frame in a colour of its own
};
/// The colour that stands for a frame in PileLook::Frames, for 1 and more.
[[nodiscard]] Rgba8 frameColor(int frame);

/// Draws an area given in tufts, one pixel for each. A frame of its own is drawn
/// alone, if `onlyFrame` is above 0: black where it makes the pile, white elsewhere.
/// Ground is shown grey and tufts without a frame magenta.
void renderPile(const DocumentState& state, const PileCarpet& carpet, const PilePlan& plan, PileLook look, int onlyFrame, const Rect& tufts,
                Rgba8* dst, std::ptrdiff_t stride);

/// One line per group of threads of every frame, for setting up the creel. UTF-8
/// with a byte order mark.
[[nodiscard]] std::string creelCsv(const PileCarpet& carpet, const PilePlan& plan);

} // namespace loom
