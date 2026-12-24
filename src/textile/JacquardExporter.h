#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "operations/Parameters.h"
#include "textile/JacquardJob.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace loom {

/// Receives the bytes of a file in order. Returns false when they could not be
/// stored; the exporter then stops.
using ByteSink = std::function<bool(std::string_view bytes)>;

/// Writes prepared designs in one file format. See docs/JACQUARD.md.
///
/// Exporters keep no state and are called from worker threads. They never open
/// files themselves, so that a failed export cannot damage an existing one.
class JacquardExporter {
public:
    virtual ~JacquardExporter() = default;

    [[nodiscard]] virtual std::string id() const = 0; ///< stable, such as "lift.png"
    [[nodiscard]] virtual std::string name() const = 0;
    /// What the format is, who defined it and how the marks are written.
    [[nodiscard]] virtual std::string description() const = 0;
    [[nodiscard]] virtual std::string suffix() const = 0; ///< of the file name, without a dot
    [[nodiscard]] virtual std::vector<ParamSpec> parameters() const { return {}; }

    /// Says what this format cannot hold. An Error prevents the export.
    [[nodiscard]] virtual std::vector<Finding> validate(const JacquardJob& job, const ParamSet& settings) const;
    /// `settings` are complete and valid.
    [[nodiscard]] virtual Status write(const JacquardJob& job, const ParamSet& settings, const ByteSink& sink,
                                       const OperationContext& context) const = 0;
};

class JacquardExporterRegistry {
public:
    /// Returns false, and drops the exporter, if its id is empty or in use.
    bool add(std::unique_ptr<JacquardExporter> exporter);
    [[nodiscard]] const JacquardExporter* find(const std::string& id) const;
    [[nodiscard]] const std::vector<std::unique_ptr<JacquardExporter>>& all() const { return m_exporters; }

private:
    std::vector<std::unique_ptr<JacquardExporter>> m_exporters;
};

/// The formats of this program, and those that plugins add at the start. Belongs
/// to the UI thread; the exporters in it live as long as the program.
[[nodiscard]] JacquardExporterRegistry& jacquardExporters();

/// What speaks against an export: the limits of the format, and a harness that is
/// asked for but missing. The settings must be complete.
[[nodiscard]] std::vector<Finding> checkExport(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings);

/// Checks the settings and the format's limits, then writes.
[[nodiscard]] Status exportJacquard(const JacquardExporter& exporter, const JacquardJob& job, const ParamSet& settings,
                                    const ByteSink& sink, const OperationContext& context = {});

[[nodiscard]] Error exportWriteError();

// ------------------------------------------------------ helpers for exporters

/// Which edge of the design is woven first, which side is up in the loom, and whether
/// the columns are ends of the design, hooks of the harness or ends of the cloth.
[[nodiscard]] std::vector<ParamSpec> liftParameters();

/// The picks of a plan in the order and with the meaning that liftParameters()
/// ask for.
class LiftRows {
public:
    LiftRows(const LiftPlan& plan, const ParamSet& settings);

    [[nodiscard]] int ends() const { return m_plan.ends(); }
    [[nodiscard]] int picks() const { return m_plan.picks(); }
    [[nodiscard]] bool isReversed() const { return m_reversed; }
    [[nodiscard]] bool isInverted() const { return m_inverted; }
    /// Pick of the plan that comes at a place in the file.
    [[nodiscard]] int planPick(int row) const { return m_reversed ? m_plan.picks() - 1 - row : row; }
    /// 64 lifting marks, beginning with end 64 * column. Bits beyond the last end are 0.
    [[nodiscard]] std::uint64_t word(int column, int row) const;
    [[nodiscard]] bool isLifted(int end, int row) const
    {
        return m_plan.isWarpUp(end, planPick(row)) != m_inverted;
    }
    /// One pick as bits with the first end in the highest bit of the first byte,
    /// as image formats want it. Writes (ends + 7) / 8 bytes.
    void packRow(int row, std::uint8_t* bytes) const;

private:
    const LiftPlan& m_plan;
    bool m_reversed = false;
    bool m_inverted = false;
    std::uint64_t m_lastMask = 0;
};

/// The parameter "black" for images, and whether it says that lifted ends are black.
[[nodiscard]] ParamSpec blackParameter();
[[nodiscard]] bool liftedIsBlack(const ParamSet& settings);

} // namespace loom
