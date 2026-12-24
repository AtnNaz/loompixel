// Example plug-in with a complete operation (darkens every n-th row) and a file
// format for lift plans. docs/PLUGINS.md explains how to build and install it.

#include "plugins/Plugin.h"

#include <QObject>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>

/// The lift plan as bare bits: per pick (ends + 7) / 8 bytes, first end in the
/// highest bit, 1 = warp up. An adapter for a real loom looks the same, but follows
/// the documentation of its manufacturer.
class RawBitsExporter final : public loom::JacquardExporter {
public:
    std::string id() const override { return "scanlines.raw"; }
    std::string name() const override { return "Raw Lift Bits"; }
    std::string description() const override
    {
        return "Example of a plug-in format: one bit per end, picks one after another, no header.";
    }
    std::string suffix() const override { return "bits"; }
    loom::Status write(const loom::JacquardJob& job, const loom::ParamSet& settings, const loom::ByteSink& sink,
                       const loom::OperationContext& context) const override
    {
        const loom::LiftRows rows(job.plan, settings);
        std::string bytes(static_cast<std::size_t>((rows.ends() + 7) / 8), '\0');
        for (int row = 0; row < rows.picks(); ++row) {
            if (context.isCancelled())
                return loom::cancelledError();
            rows.packRow(row, reinterpret_cast<std::uint8_t*>(bytes.data()));
            if (!sink(bytes))
                return loom::exportWriteError();
        }
        return loom::okStatus();
    }
};

class Scanlines final : public QObject, public loom::Plugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LoomPlugin_iid FILE "scanlines.json")
    Q_INTERFACES(loom::Plugin)

public:
    void initialize(loom::PluginHost& host) override
    {
        loom::Operation operation;
        operation.id = "scanlines.darken";
        operation.label = "Darken Rows";
        operation.parameters = {loom::ParamSpec::integer("every", "Every", 2, 2, 100, " rows"),
                                loom::ParamSpec::real("amount", "Amount", 0.3, 0.0, 1.0)};
        operation.run = [](loom::DocumentState state, const loom::ParamSet& parameters,
                           const loom::OperationContext&) -> loom::Result<loom::DocumentState> {
            const int every = parameters.integer("every");
            const double factor = 1.0 - parameters.real("amount");
            // Rows are counted from the top of the design, not of the selection.
            const int first = loom::selectionBounds(state).y;
            return loom::filterActiveLayer(std::move(state), 0, [&](loom::PixelImage& image) {
                const auto dark = [factor](std::uint8_t v) { return static_cast<std::uint8_t>(std::lround(v * factor)); };
                for (int y = 0; y < image.size.height; ++y) {
                    if ((first + y) % every != every - 1)
                        continue;
                    for (int x = 0; x < image.size.width; ++x) {
                        loom::Rgba8& c = image.row(y)[x];
                        c = {dark(c.r), dark(c.g), dark(c.b), c.a};
                    }
                }
                return loom::okStatus();
            });
        };
        host.addOperation(std::move(operation));
        host.addJacquardExporter(std::make_unique<RawBitsExporter>());
    }
};

#include "Scanlines.moc"
