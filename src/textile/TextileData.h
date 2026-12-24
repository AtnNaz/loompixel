#pragma once

#include "colors/Color.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "pattern_fill/Weave.h"
#include "textile/CompoundWeave.h"
#include "textile/Harness.h"

#include <optional>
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

/// Threads that are wound and let off together, or that come from one set of weft
/// selectors, such as the warp of the back or a pattern weft.
struct ThreadSystem {
    std::string name;
    std::vector<ThreadGroup> colors{{kBlack, 1}}; ///< repeated from its first thread on
    friend bool operator==(const ThreadSystem&, const ThreadSystem&) = default;
};

/// A mark of the lift plan that was changed by hand or to shorten a float.
struct BindingPoint {
    int end = 0;
    int pick = 0;
    bool warpUp = false;
    friend bool operator==(const BindingPoint&, const BindingPoint&) = default;
};

/// Which yarn makes a colour of the design visible. With these rules the colours of
/// the threads can be taken from the design.
struct YarnRule {
    Rgba8 design;
    bool warp = false;
    int system = 0;
    Rgba8 yarn;
    friend bool operator==(const YarnRule&, const YarnRule&) = default;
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
    int maxWarpFloatBack = 0; ///< on the back of the cloth; 0: as on the face
    int maxWeftFloatBack = 0;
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
    static constexpr std::size_t kMaxThreadGroups = 32768; ///< one per thread at worst
    static constexpr std::size_t kMaxNameLength = 100; ///< in bytes
    static constexpr int kMaxSystems = 8;          ///< of warp and of weft
    static constexpr std::size_t kMaxOrder = 64;
    static constexpr std::size_t kMaxCompounds = 500;
    static constexpr int kMaxShift = 4096;
    static constexpr std::size_t kMaxYarnRules = 8192;
    static constexpr std::size_t kMaxBindings = 1000000;
    static constexpr std::int64_t kMaxCompoundCrossings = 64'000'000; ///< of all compound weaves together

    double endsPerCm = 40.0; ///< all systems together
    double picksPerCm = 40.0;
    /// Rounds of the thread order that one design pixel becomes. With a single
    /// system that is the number of ends or picks.
    int endsPerPixel = 1;
    int picksPerPixel = 1;
    int hooks = 0; ///< hooks the harness uses for one repeat; 0: one per end
    int repeatsAcross = 1;
    std::vector<ThreadGroup> warp{{kBlack, 1}}; ///< of the first system, repeated from the first end on
    std::vector<ThreadGroup> weft{{kWhite, 1}};
    std::string warpName; ///< of the first system; empty: no name given
    std::string weftName;
    std::vector<ThreadSystem> extraWarps; ///< the second system and further ones
    std::vector<ThreadSystem> extraWefts;
    SystemOrder warpOrder{0};
    SystemOrder weftOrder{0};
    WeaveOrigin origin = WeaveOrigin::Cloth;
    std::string groundWeave = "plain"; ///< for transparent pixels and colours without a weave
    std::vector<WeaveAssignment> assignments;
    std::vector<DesignWeave> weaves;
    std::vector<CompoundWeave> compounds; ///< every one for all systems of the design
    std::vector<YarnRule> yarnRules;
    std::vector<BindingPoint> bindings;
    Size bindingsSize; ///< ends and picks of the plan they belong to; they are not used for another one
    std::optional<HarnessPlan> harness; ///< takes the place of `hooks` and `repeatsAcross`
    MachineProfile machine;

    [[nodiscard]] int warpSystems() const { return static_cast<int>(extraWarps.size()) + 1; }
    [[nodiscard]] int weftSystems() const { return static_cast<int>(extraWefts.size()) + 1; }
    [[nodiscard]] bool isLayered() const { return !extraWarps.empty() || !extraWefts.empty(); }
    [[nodiscard]] ThreadSystem warpSystem(int index) const;
    [[nodiscard]] ThreadSystem weftSystem(int index) const;
    [[nodiscard]] int threadsPerPixelX() const { return endsPerPixel * static_cast<int>(warpOrder.size()); }
    [[nodiscard]] int threadsPerPixelY() const { return picksPerPixel * static_cast<int>(weftOrder.size()); }

    [[nodiscard]] const CompoundWeave* findCompound(const std::string& id) const;
    /// Whether an id names a preset, a weave or a compound weave of the design.
    [[nodiscard]] bool hasWeave(const std::string& id) const { return findCompound(id) || findWeave(id); }
    /// The draft for all threads: compound weaves are put together. Nothing if the
    /// id is unknown or the compound weave cannot be built.
    [[nodiscard]] std::optional<Weave> draftOf(const std::string& id) const;
    /// A preset or a weave of the design; null for an unknown id and for compound weaves.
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
/// The colour of every end or pick of the cloth, with all systems.
[[nodiscard]] std::vector<Rgba8> warpThreadColors(const TextileData& data, int ends);
[[nodiscard]] std::vector<Rgba8> weftThreadColors(const TextileData& data, int picks);

/// Adds a system with one thread after each round of the order, or removes one.
/// The compound weaves follow: a new warp lies on the back, below all picks, and a
/// new weft on the back, below all ends. The density of the other systems stays.
/// The first system cannot be removed while it is the only one.
void addWarpSystem(TextileData& data, ThreadSystem system);
void addWeftSystem(TextileData& data, ThreadSystem system);
void removeWarpSystem(TextileData& data, int index);
void removeWeftSystem(TextileData& data, int index);
/// Changes the order and keeps the density of the first system that stays.
void setWarpOrder(TextileData& data, const SystemOrder& order);
void setWeftOrder(TextileData& data, const SystemOrder& order);

[[nodiscard]] int sequenceLength(const std::vector<ThreadGroup>& sequence);
[[nodiscard]] int distinctColors(const std::vector<ThreadGroup>& sequence);

} // namespace loom
