#include "motifs/MotifTransform.h"

#include "document/DocumentState.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>

namespace loom {
namespace {

/// Which source pixel lies under the centre of each scaled pixel. In whole
/// numbers, so that no rounding error can shift a pixel.
std::vector<int> nearestIndices(int source, int scaled, bool flip)
{
    std::vector<int> indices(static_cast<std::size_t>(scaled));
    for (int i = 0; i < scaled; ++i) {
        const auto nearest = static_cast<int>((std::int64_t{2} * i + 1) * source / (std::int64_t{2} * scaled));
        indices[static_cast<std::size_t>(i)] = flip ? source - 1 - nearest : nearest;
    }
    return indices;
}

} // namespace

TransformedMotif::TransformedMotif(PixelImagePtr source, const MotifTransform& transform) : m_source(std::move(source))
{
    if (!m_source || m_source->isEmpty())
        return;
    const Size original = m_source->size;
    const double scale
        = std::min(transform.scale, double{kMaxCanvasDimension} / std::max(original.width, original.height));
    m_scaled = {std::max(1, static_cast<int>(std::lround(original.width * scale))),
                std::max(1, static_cast<int>(std::lround(original.height * scale)))};
    m_columns = nearestIndices(original.width, m_scaled.width, transform.flipX);
    m_rows = nearestIndices(original.height, m_scaled.height, transform.flipY);

    double degrees = std::fmod(transform.rotation, 360.0);
    if (degrees < 0.0)
        degrees += 360.0;
    if (std::fmod(degrees, 90.0) == 0.0) {
        m_quarterTurns = static_cast<int>(degrees / 90.0) % 4;
        m_size = m_quarterTurns % 2 == 0 ? m_scaled : Size{m_scaled.height, m_scaled.width};
        constexpr double kCos[] = {1.0, 0.0, -1.0, 0.0};
        constexpr double kSin[] = {0.0, 1.0, 0.0, -1.0};
        m_cos = kCos[m_quarterTurns];
        m_sin = kSin[m_quarterTurns];
        return;
    }
    const double angle = degrees * std::numbers::pi / 180.0;
    m_cos = std::cos(angle);
    m_sin = std::sin(angle);
    const auto extent = [&](double alongCos, double alongSin) {
        return std::max(1, static_cast<int>(std::ceil(std::abs(m_cos) * alongCos + std::abs(m_sin) * alongSin - 1e-9)));
    };
    m_size = {extent(m_scaled.width, m_scaled.height), extent(m_scaled.height, m_scaled.width)};
}

std::optional<Rgba8> TransformedMotif::sample(int x, int y) const
{
    int column = 0;
    int row = 0;
    switch (m_quarterTurns) {
    case 0:
        column = x;
        row = y;
        break;
    case 1:
        column = y;
        row = m_scaled.height - 1 - x;
        break;
    case 2:
        column = m_scaled.width - 1 - x;
        row = m_scaled.height - 1 - y;
        break;
    case 3:
        column = m_scaled.width - 1 - y;
        row = x;
        break;
    default: {
        const double dx = x + 0.5 - m_size.width / 2.0;
        const double dy = y + 0.5 - m_size.height / 2.0;
        const double u = m_cos * dx + m_sin * dy + m_scaled.width / 2.0;
        const double v = m_cos * dy - m_sin * dx + m_scaled.height / 2.0;
        if (u < 0.0 || v < 0.0 || u >= m_scaled.width || v >= m_scaled.height)
            return std::nullopt;
        column = static_cast<int>(u);
        row = static_cast<int>(v);
        break;
    }
    }
    return m_source->row(m_rows[static_cast<std::size_t>(row)])[m_columns[static_cast<std::size_t>(column)]];
}

std::vector<PointF> TransformedMotif::corners() const
{
    const double halfWidth = m_scaled.width / 2.0;
    const double halfHeight = m_scaled.height / 2.0;
    std::vector<PointF> result;
    for (const PointF corner : {PointF{-halfWidth, -halfHeight}, PointF{halfWidth, -halfHeight},
                                PointF{halfWidth, halfHeight}, PointF{-halfWidth, halfHeight}}) {
        result.push_back({m_cos * corner.x - m_sin * corner.y + m_size.width / 2.0,
                          m_sin * corner.x + m_cos * corner.y + m_size.height / 2.0});
    }
    return result;
}

Result<PixelImage> transformMotif(PixelImagePtr source, const MotifTransform& transform)
{
    if (!source || source->isEmpty())
        return Error{ErrorCode::InvalidArgument, "The motif is empty."};
    const TransformedMotif transformed(std::move(source), transform);
    const Size size = transformed.size();
    if (size.width > kMaxMotifSide || size.height > kMaxMotifSide)
        return Error{ErrorCode::LimitExceeded,
                     "The motif would be larger than " + std::to_string(kMaxMotifSide) + " pixels per side."};
    PixelImage image(size);
    for (int y = 0; y < size.height; ++y) {
        Rgba8* row = image.row(y);
        for (int x = 0; x < size.width; ++x)
            row[x] = transformed.sample(x, y).value_or(kTransparent);
    }
    return image;
}

std::vector<ParamSpec> motifTransformParameters()
{
    return {
        ParamSpec::real("scale", "Scale", 100.0, 1.0, 1000.0, 1, " %")
            .withHelp("Repeats or leaves out whole pixels, so no new colours appear. At most 32768 pixels per side."),
        ParamSpec::real("rotation", "Rotation", 0.0, -360.0, 360.0, 1, "°")
            .withHelp("Clockwise. Multiples of 90° keep every pixel; other angles leave out or repeat some."),
        ParamSpec::boolean("flipX", "Flip horizontally", false),
        ParamSpec::boolean("flipY", "Flip vertically", false),
    };
}

MotifTransform motifTransformFrom(const ParamSet& values)
{
    return {values.real("scale") / 100.0, values.real("rotation"), values.boolean("flipX"), values.boolean("flipY")};
}

} // namespace loom
