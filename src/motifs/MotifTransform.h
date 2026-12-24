#pragma once

#include "operations/Parameters.h"
#include "raster/PixelImage.h"

#include <optional>
#include <vector>

namespace loom {

/// Largest side of a motif in the library, in pixels.
inline constexpr int kMaxMotifSide = 8192;

/// Mirrored first, then scaled, then rotated about the centre.
struct MotifTransform {
    double scale = 1.0;
    double rotation = 0.0; ///< degrees, clockwise
    bool flipX = false;    ///< left to right
    bool flipY = false;    ///< top to bottom
    friend bool operator==(const MotifTransform&, const MotifTransform&) = default;
};

/// A motif as it looks after a transform, computed pixel by pixel on demand, so
/// a large result costs no memory. Always takes the nearest source pixel and so
/// never makes a new colour. Rotations by multiples of 90 degrees are exact.
class TransformedMotif {
public:
    /// The scale is reduced if a side would become longer than a canvas can be.
    TransformedMotif(PixelImagePtr source, const MotifTransform& transform);

    /// Bounding box of the result.
    [[nodiscard]] Size size() const { return m_size; }

    /// The pixel at (x, y), which must lie within size(). Nothing where a slanted
    /// motif does not reach into the corners of its bounding box.
    [[nodiscard]] std::optional<Rgba8> sample(int x, int y) const;

    /// The motif's corners, relative to the bounding box.
    [[nodiscard]] std::vector<PointF> corners() const;

private:
    PixelImagePtr m_source;
    Size m_scaled;
    Size m_size;
    int m_quarterTurns = -1; ///< 0..3, or -1 for any other angle
    double m_cos = 1.0;
    double m_sin = 0.0;
    std::vector<int> m_columns; ///< source column of each scaled column
    std::vector<int> m_rows;
};

/// The whole result as an image. Fails if it would be larger than a motif may be.
[[nodiscard]] Result<PixelImage> transformMotif(PixelImagePtr source, const MotifTransform& transform);

/// Parameters "scale" (per cent), "rotation", "flipX" and "flipY".
[[nodiscard]] std::vector<ParamSpec> motifTransformParameters();
[[nodiscard]] MotifTransform motifTransformFrom(const ParamSet& values);

} // namespace loom
