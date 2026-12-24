#pragma once

#include "colors/Color.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "pattern_fill/Weave.h"

#include <string>
#include <vector>

namespace loom {

/// Key of the module's entry in DocumentState::extensions.
inline constexpr const char* kTextileExtension = "textile";

/// Neighbouring threads of one colour.
struct ThreadGroup {
    Rgba8 color = kBlack;
    int count = 1;
    friend bool operator==(const ThreadGroup&, const ThreadGroup&) = default;
};

/// Limits of a loom as its owner states them. The program knows no machine by
/// itself. A zero means "not checked", an empty name "no profile".
struct MachineProfile {
    std::string name;
    int hooks = 0;
    int repeatsAcross = 0; ///< repeats the harness makes across the width
    int maxWarpFloat = 0;  ///< in picks
    int maxWeftFloat = 0;  ///< in ends
    int maxWarpColors = 0;
    int maxWeftColors = 0; ///< weft selectors
    double minEndsPerCm = 0.0;
    double maxEndsPerCm = 0.0;
    double minPicksPerCm = 0.0;
    double maxPicksPerCm = 0.0;
    double workingWidthCm = 0.0;
    friend bool operator==(const MachineProfile&, const MachineProfile&) = default;
};

/// A weave of the user, stored with the design. Ids do not collide with presets.
struct DesignWeave {
    std::string id;
    std::string name;
    Weave weave = Weave::plain();
    friend bool operator==(const DesignWeave&, const DesignWeave&) = default;
};

struct WeaveAssignment {
    Rgba8 color;
    std::string weave; ///< id of a preset or of a DesignWeave
    friend bool operator==(const WeaveAssignment&, const WeaveAssignment&) = default;
};

/// Where the weave begins.
enum class WeaveOrigin {
    Cloth, ///< at the first end and pick; the same weave continues between areas
    Area,  ///< at the top-left corner around every connected area of one colour
};

/// What turns a design into cloth. Stored as JSON in the project.
struct TextileData {
    static constexpr int kMaxFactor = 16;
    static constexpr int kMaxRepeatsAcross = 1000;
    static constexpr int kMaxHooks = 65536;
    static constexpr double kMaxDensity = 1000.0; ///< threads per cm
    static constexpr std::size_t kMaxWeaves = 500;
    static constexpr int kMaxWeaveThreads = 256; ///< of a user weave, each way
    static constexpr std::size_t kMaxAssignments = 4096;
    static constexpr std::size_t kMaxThreadGroups = 1024;
    static constexpr std::size_t kMaxNameLength = 100; ///< in bytes

    double endsPerCm = 40.0;
    double picksPerCm = 40.0;
    int endsPerPixel = 1;
    int picksPerPixel = 1;
    int hooks = 0; ///< hooks the harness uses for one repeat; 0: one per end
    int repeatsAcross = 1;
    std::vector<ThreadGroup> warp{{kBlack, 1}}; ///< repeated from the first end on
    std::vector<ThreadGroup> weft{{kWhite, 1}};
    WeaveOrigin origin = WeaveOrigin::Cloth;
    std::string groundWeave = "plain"; ///< for transparent pixels and colours without a weave
    std::vector<WeaveAssignment> assignments;
    std::vector<DesignWeave> weaves;
    MachineProfile machine;

    /// A preset or a weave of the design; null for an unknown id.
    [[nodiscard]] const Weave* findWeave(const std::string& id) const;
    [[nodiscard]] std::string weaveName(const std::string& id) const; ///< the id itself if unknown
    [[nodiscard]] const WeaveAssignment* findAssignment(Rgba8 color) const;
    /// An empty weave id removes the assignment.
    void assign(Rgba8 color, const std::string& weave);
    friend bool operator==(const TextileData&, const TextileData&) = default;
};

/// Data for a design that has none yet: densities follow from its properties.
[[nodiscard]] TextileData defaultTextileData(const DocumentState& state);

/// Whether all values are within their limits.
[[nodiscard]] Status checkTextileData(const TextileData& data);
[[nodiscard]] Status checkMachineProfile(const MachineProfile& profile);

/// The colour of every thread for a whole number of threads.
[[nodiscard]] std::vector<Rgba8> threadColors(const std::vector<ThreadGroup>& sequence, int threads);
[[nodiscard]] int sequenceLength(const std::vector<ThreadGroup>& sequence);
[[nodiscard]] int distinctColors(const std::vector<ThreadGroup>& sequence);

} // namespace loom
