#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "core/Result.h"
#include "operations/Operation.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace loom {

/// How the fineness of a yarn is stated.
enum class YarnCountUnit { Tex, Dtex, Denier, Nm, Ne };
/// Z: the fibres one sees run as the middle stroke of that letter; S likewise.
enum class YarnTwist { Unknown, S, Z };

/// The surface of a yarn seen from the side: along the yarn to the right, across it
/// from the upper edge to the lower one. Its ends fit together.
struct YarnTexture {
    static constexpr int kMaxWidth = 512;
    static constexpr int kMaxHeight = 48;

    int width = 0;
    int height = 0;
    double length = 0.0; ///< mm that the width stands for
    std::vector<Rgba8> pixels; ///< opaque
    friend bool operator==(const YarnTexture&, const YarnTexture&) = default;
};

/// A yarn as it is bought. What is not known is left out.
struct YarnSample {
    static constexpr std::size_t kMaxText = 100; ///< bytes of the name and of the material
    static constexpr double kMaxCount = 1.0e6;
    static constexpr double kMaxTurns = 10000.0;
    static constexpr double kMaxDiameter = 100.0;

    std::string id;
    std::string name;
    std::string material;
    std::optional<double> count;
    YarnCountUnit unit = YarnCountUnit::Tex;
    std::optional<double> turns;    ///< of the twist per metre
    YarnTwist twist = YarnTwist::Unknown;
    std::optional<double> diameter; ///< mm
    Rgba8 color{200, 200, 200, 255}; ///< mean of the scan, or chosen
    std::optional<YarnTexture> texture;
    friend bool operator==(const YarnSample&, const YarnSample&) = default;
};
[[nodiscard]] Status checkYarn(const YarnSample& yarn);

/// Threads of one colour are made of a yarn.
struct YarnLink {
    Rgba8 thread;
    std::string yarn; ///< YarnSample::id
    bool dyed = false; ///< the thread keeps its colour; only the structure is the yarn's
    friend bool operator==(const YarnLink&, const YarnLink&) = default;
};

/// The yarns that a design uses. They are kept in the design, so that it looks the
/// same on another computer.
struct YarnSet {
    static constexpr std::size_t kMaxYarns = 64;
    static constexpr std::size_t kMaxLinks = 512;

    std::vector<YarnSample> yarns;
    std::vector<YarnLink> links;

    [[nodiscard]] const YarnSample* find(const std::string& id) const;
    [[nodiscard]] const YarnLink* linkOf(Rgba8 thread) const;
    /// Links the threads of a colour, or frees them if there is no yarn. Yarns that
    /// nothing uses any more are dropped.
    void link(Rgba8 thread, const YarnSample* yarn, bool dyed);
    friend bool operator==(const YarnSet&, const YarnSet&) = default;
};
[[nodiscard]] Status checkYarnSet(const YarnSet& set);

// ------------------------------------------------------------------------ scan

/// A picture of a yarn on an even background.
struct YarnScan {
    int width = 0;
    int height = 0;
    std::vector<Rgba8> pixels;
};

struct YarnScanOptions {
    Rect area;                 ///< the yarn must run through it from one side to the other
    double pixelsPerMm = 0.0;  ///< 0: not known; sizes are then left out
    /// Distance in colour between yarn and background, 0 to 441; 0: found by itself.
    double tolerance = 0.0;
};

struct ScannedYarn {
    YarnScan straight;    ///< the yarn alone, straightened, before its ends were joined
    YarnTexture texture;  ///< length is 0 if the resolution is not known
    Rgba8 color;          ///< mean of the light that the yarn reflects
    std::optional<double> diameter; ///< mm; the median of the visible width
    double tolerance = 0.0; ///< the one that was used
};

/// Cuts a yarn out of a picture, straightens it and makes a texture without a seam.
/// Fails with a reason the user can act on.
[[nodiscard]] Result<ScannedYarn> scanYarn(const YarnScan& scan, const YarnScanOptions& options, const OperationContext& context = {});

} // namespace loom
