#include "simulation/SurfaceSimulation.h"

#include "core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace loom::simulation {
namespace {

/// Below this many pixels for each tuft, averages replace single tufts.
constexpr double kTuftPixels = 1.25;
/// Samples for each tuft that a drawing of tufts needs at least.
constexpr double kTuftSamples = 6.0;
/// Up to this size neighbouring pixels share samples, or the grid of tufts and
/// the grid of pixels would show moire together.
constexpr double kSoftPixels = 4.0;
constexpr double kLargestTuft = 250.0;
constexpr int kBlockSamples = 256;

/// How samples become pixels.
struct Sampling {
    int perPixel = 2; ///< in each direction
    bool wide = false; ///< the filter reaches half a pixel into the neighbours

    [[nodiscard]] int overlap() const { return wide ? (perPixel + 1) / 2 : 0; }
    [[nodiscard]] Rect samplesOf(const Rect& picture) const
    {
        return Rect::fromEdges(picture.left() * perPixel - overlap(), picture.top() * perPixel - overlap(),
                               picture.right() * perPixel + overlap(), picture.bottom() * perPixel + overlap());
    }
    [[nodiscard]] std::vector<float> weights() const
    {
        std::vector<float> result(static_cast<std::size_t>(perPixel + 2 * overlap()), 1.0F);
        if (wide) {
            for (int i = 0; i < static_cast<int>(result.size()); ++i) {
                const float distance = std::abs((static_cast<float>(i - overlap()) + 0.5F) / static_cast<float>(perPixel) - 0.5F);
                result[static_cast<std::size_t>(i)] = std::max(0.0F, 1.0F - distance);
            }
        }
        float sum = 0.0F;
        for (const float w : result)
            sum += w;
        for (float& w : result)
            w /= sum;
        return result;
    }
};

Sampling samplingFor(double pixelsPerTuft)
{
    return {std::max(2, static_cast<int>(std::ceil(kTuftSamples / pixelsPerTuft - 1.0e-9))), pixelsPerTuft < kSoftPixels};
}

/// Colour multiplied by coverage.
struct Sample {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float coverage = 0.0F;

    void add(const Sample& other, float weight)
    {
        r += other.r * weight;
        g += other.g * weight;
        b += other.b * weight;
        coverage += other.coverage * weight;
    }
};

/// Filters `samples`, which cover sampling.samplesOf(picture), to pixels.
void resolve(const std::vector<Sample>& samples, const Sampling& sampling, Size picture, Rgba8* dst, std::ptrdiff_t stride)
{
    const std::vector<float> weights = sampling.weights();
    const int taps = static_cast<int>(weights.size());
    const int rowLength = picture.width * sampling.perPixel + 2 * sampling.overlap();
    std::vector<Sample> narrow(static_cast<std::size_t>(rowLength));
    for (int y = 0; y < picture.height; ++y) {
        std::fill(narrow.begin(), narrow.end(), Sample{});
        for (int k = 0; k < taps; ++k) {
            const Sample* from = samples.data() + static_cast<std::ptrdiff_t>(y * sampling.perPixel + k) * rowLength;
            for (int x = 0; x < rowLength; ++x)
                narrow[static_cast<std::size_t>(x)].add(from[x], weights[static_cast<std::size_t>(k)]);
        }
        Rgba8* out = dst + static_cast<std::ptrdiff_t>(y) * stride;
        for (int x = 0; x < picture.width; ++x) {
            Sample sum;
            const Sample* from = narrow.data() + static_cast<std::ptrdiff_t>(x) * sampling.perPixel;
            for (int k = 0; k < taps; ++k)
                sum.add(from[k], weights[static_cast<std::size_t>(k)]);
            if (sum.coverage < 1.0F / 512.0F) {
                out[x] = kTransparent;
                continue;
            }
            const float inverse = 1.0F / sum.coverage;
            out[x] = toEncoded({sum.r * inverse, sum.g * inverse, sum.b * inverse}, sum.coverage);
        }
    }
}

Cells uniformCells(const Rect& area)
{
    Cells cells;
    cells.area = area;
    cells.cells.assign(static_cast<std::size_t>(area.size().area()), {{1.0F, 1.0F, 1.0F}, true});
    return cells;
}

/// A piece of white carpet as `light` shows it, about `units` times the smaller
/// tuft distance wide and high. The diffuse light includes the tint of the fibres.
std::vector<Lit> swatch(const Geometry& wanted, const Light& light, double scale, int units)
{
    Geometry geometry = wanted;
    geometry.cloth = nullptr; // white threads in a regular weave
    const auto length = [&](double pitch) {
        const double tufts = std::max(1.0, std::round(units * static_cast<double>(geometry.unit) / pitch));
        return std::max(1, static_cast<int>(tufts * pitch * scale));
    };
    const Rect area{0, 0, length(geometry.pitchX), length(geometry.pitchY)};
    const Shader shader(geometry, light, scale);
    const int margin = shader.margin();
    Relief relief({-margin, -margin, area.width + 2 * margin, area.height + 2 * margin}, scale);
    buildRelief(geometry, uniformCells(cellsFor(geometry, relief.area, scale)), relief);
    std::vector<Lit> lit;
    shader.light(relief, area, lit);
    std::size_t i = 0;
    for (int y = 0; y < area.height; ++y) {
        for (int x = 0; x < area.width; ++x, ++i)
            lit[i].diffuse *= relief.albedo[relief.index(x, y)].g;
    }
    return lit;
}

std::size_t exposureLevel(double samplesPerTuft)
{
    switch (strandCount(samplesPerTuft)) {
    case 14: return 0;
    case 34: return 1;
    case 100: return 2;
    default: return 3;
    }
}

} // namespace

SurfaceSimulation::SurfaceSimulation(std::shared_ptr<const DesignSource> design, const Settings& settings, Structure structure)
    : m_design(std::move(design))
    , m_structure(std::move(structure))
    , m_geometry(makeGeometry(settings, m_design->pitchX(), m_design->pitchY()))
    , m_ground(toLinear(m_geometry.settings.ground))
{
    m_geometry.cloth = m_structure.cloth.get();
}

Rect SurfaceSimulation::pictureArea(double scale) const
{
    const Rect world = m_design->extent();
    // A last pixel that is hardly covered is left out.
    const auto first = [scale](int pixel, double pitch) { return static_cast<int>(std::floor(pixel * pitch * scale + 0.01)); };
    const auto last = [scale](int pixel, double pitch) { return static_cast<int>(std::ceil(pixel * pitch * scale - 0.01)); };
    return Rect::fromEdges(first(world.left(), m_design->pitchX()), first(world.top(), m_design->pitchY()),
                           last(world.right(), m_design->pitchX()), last(world.bottom(), m_design->pitchY()));
}

double SurfaceSimulation::maximumScale() const
{
    const Rect world = m_design->extent();
    const double longest = std::max({std::abs(world.left()), std::abs(world.right())}) * m_design->pitchX()
        + std::max({std::abs(world.top()), std::abs(world.bottom())}) * m_design->pitchY();
    // The numbers of samples must stay far within int.
    return std::min(kLargestTuft / static_cast<double>(m_geometry.unit), 4.0e8 / std::max(1.0, longest));
}

bool SurfaceSimulation::showsTufts(double scale) const { return scale * static_cast<double>(m_geometry.unit) >= kTuftPixels; }

double SurfaceSimulation::influence(double scale) const
{
    // Tufts that reach over, their shadows, and the filter of a picture pixel.
    const Rect cells = cellsFor(m_geometry, {0, 0, 1, 1}, scale);
    return std::max(cells.right() * m_geometry.pitchX, cells.bottom() * m_geometry.pitchY) + 2.0 * static_cast<double>(m_geometry.unit)
        + 2.0 / scale;
}

Exposure SurfaceSimulation::exposureFor(double samplesPerTuft) const
{
    const std::size_t level = exposureLevel(samplesPerTuft);
    std::call_once(m_exposureOnce[level], [this, level] {
        constexpr std::array<double, kExposureLevels> kSamples{7.5, 14.0, 36.0, 72.0};
        constexpr std::array<int, kExposureLevels> kUnits{24, 16, 10, 8};
        // The neutral light, averaged over four pile directions: turning the pile
        // or the light then really makes the carpet lighter or darker.
        std::array<double, 4> means{};
        std::array<double, 4> gloss{};
        parallelFor(means.size(), [&](std::size_t turn) {
            Geometry geometry = m_geometry;
            geometry.uniformPatch = true;
            for (std::size_t i = 0; i < turn; ++i)
                geometry.lean = {-geometry.lean[1], geometry.lean[0]};
            const std::vector<Lit> lit = swatch(geometry, Light{}, kSamples[level] / static_cast<double>(geometry.unit),
                                                kUnits[level]);
            for (const Lit& l : lit) {
                means[turn] += static_cast<double>(l.diffuse) / static_cast<double>(lit.size());
                gloss[turn] += static_cast<double>(l.sheen) / static_cast<double>(lit.size());
            }
        });
        const double mean = (means[0] + means[1] + means[2] + means[3]) / 4.0;
        const double meanGloss = (gloss[0] + gloss[1] + gloss[2] + gloss[3]) / 4.0;
        // The sheen adds the same light altogether, in few sharp or many soft
        // highlights. Where hardly any fibre can shine, it must not be forced.
        constexpr double kSheenLight = 0.05;
        const double strength = m_geometry.settings.material.sheen;
        m_exposures[level] = {static_cast<float>(1.0 / std::max(0.02, mean)),
                              static_cast<float>(std::min(2.0, kSheenLight * strength / std::max(1.0e-6, meanGloss)))};
    });
    return m_exposures[level];
}

const std::array<SurfaceSimulation::ToneCurve, 9>& SurfaceSimulation::toneCurves() const
{
    std::call_once(m_curvesOnce, [this] {
        constexpr double kSamples = 7.5;
        const Exposure exposure = exposureFor(kSamples);
        const bool patches = m_geometry.settings.construction != Construction::FlatWeave && m_geometry.settings.material.unevenness > 0.0;
        parallelFor(m_curves.size(), [&](std::size_t index) {
            if (!patches && index != 4)
                return;
            Geometry geometry = m_geometry;
            geometry.uniformPatch = true;
            geometry.patch = {static_cast<float>(index % 3) - 1.0F, static_cast<float>(index / 3) - 1.0F};
            const std::vector<Lit> lit = swatch(geometry, geometry.settings.light, kSamples / static_cast<double>(geometry.unit),
                                                24);
            for (std::size_t tone = 0; tone < m_curves[index].size(); ++tone) {
                const float value = static_cast<float>(tone) / static_cast<float>(kTones - 1);
                double sum = 0.0;
                for (const Lit& l : lit)
                    sum += static_cast<double>(shown(value, l, exposure));
                m_curves[index][tone] = static_cast<float>(sum / static_cast<double>(lit.size()));
            }
        });
        if (!patches) {
            for (ToneCurve& curve : m_curves)
                curve = m_curves[4];
        }
    });
    return m_curves;
}

Cells SurfaceSimulation::cellsOf(const Rect& area) const
{
    Cells cells;
    cells.area = area;
    cells.cells.resize(static_cast<std::size_t>(area.size().area()));
    const double density = m_geometry.settings.density;
    const Rect extent = m_design->extent();
    const auto pixelOf = [density](int cell) { return static_cast<int>(std::floor((cell + 0.5) / density)); };
    // At a low density most pixels are skipped, so each row is read on its own.
    const int left = std::max(extent.left(), pixelOf(area.left()));
    const int right = std::min(extent.right(), pixelOf(area.right() - 1) + 1);
    if (left >= right)
        return cells;
    std::vector<Rgba8> line(static_cast<std::size_t>(right - left));
    int shown = extent.top() - 1;
    for (int y = area.top(); y < area.bottom(); ++y) {
        const int row = pixelOf(y);
        if (row < extent.top() || row >= extent.bottom())
            continue;
        if (row != shown)
            m_design->read({left, row, right - left, 1}, line.data());
        shown = row;
        Cells::Cell* out = cells.cells.data() + static_cast<std::ptrdiff_t>(y - area.y) * area.width;
        for (int x = area.left(); x < area.right(); ++x, ++out) {
            const int column = pixelOf(x);
            if (column >= left && column < right) {
                const Rgba8 pixel = line[static_cast<std::size_t>(column - left)];
                *out = {over(pixel, m_ground), true, false, m_structure.carpet && pixel.a == 0, 0.0F};
            }
        }
        if (m_structure.carpet)
            plantTufts(y, cells);
    }
    return cells;
}

void SurfaceSimulation::plantTufts(int row, Cells& cells) const
{
    const TuftedCarpet& carpet = *m_structure.carpet;
    thread_local std::vector<TuftedCarpet::Tuft> tufts;
    tufts.resize(static_cast<std::size_t>(cells.area.width));
    carpet.tufts(cells.area.left(), row, cells.area.width, tufts.data());
    const auto usual = static_cast<float>(m_geometry.settings.material.pileHeight);
    const float highest = std::max(usual, carpet.highest());
    const bool mixed = m_geometry.settings.construction == Construction::CutPile;
    Cells::Cell* cell = cells.cells.data() + static_cast<std::ptrdiff_t>(row - cells.area.y) * cells.area.width;
    for (const TuftedCarpet::Tuft& tuft : tufts) {
        cell->loop = mixed && tuft.loop;
        // The ground lies as deep as the highest pile stands.
        cell->drop = cell->bare ? highest : highest - (tuft.height > 0.0F ? tuft.height : usual);
        cells.hasLoops = cells.hasLoops || (cell->loop && cell->present && !cell->bare);
        ++cell;
    }
}

bool SurfaceSimulation::prepare(double scale, Rendering rendering, const CancelCheck& cancelled) const
{
    if (rendering == Rendering::Detailed && showsTufts(scale)) {
        const double pixels = scale * static_cast<double>(m_geometry.unit);
        (void)exposureFor(pixels * samplingFor(pixels).perPixel);
        return !cancelled || !cancelled();
    }
    if (rendering != Rendering::Flat)
        (void)toneCurves();
    return m_design->prepareAverages({0.5 / (scale * m_design->pitchX()), 0.5 / (scale * m_design->pitchY())}, cancelled);
}

bool SurfaceSimulation::render(const Rect& picture, double scale, Rendering rendering, Rgba8* dst, std::ptrdiff_t stride,
                               const CancelCheck& cancelled) const
{
    if (picture.isEmpty())
        return true;
    if (!prepare(scale, rendering, cancelled))
        return false;
    int side = 128;
    if (rendering == Rendering::Detailed && showsTufts(scale)) {
        const double pixels = scale * static_cast<double>(m_geometry.unit);
        const int perPixel = samplingFor(pixels).perPixel;
        // Large tufts throw long shadows: larger blocks waste less on the margin.
        side = std::max(16, std::max(kBlockSamples, static_cast<int>(2.0 * pixels * perPixel)) / perPixel);
    }
    const int columns = (picture.width + side - 1) / side;
    const int rows = (picture.height + side - 1) / side;
    std::atomic<bool> stopped{false};
    parallelFor(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows), [&](std::size_t index) {
        if (stopped || (cancelled && cancelled())) {
            stopped = true;
            return;
        }
        const int column = static_cast<int>(index % static_cast<std::size_t>(columns));
        const int row = static_cast<int>(index / static_cast<std::size_t>(columns));
        const Rect block = Rect{picture.x + column * side, picture.y + row * side, side, side}.intersected(picture);
        renderBlock(block, scale, rendering,
                    dst + static_cast<std::ptrdiff_t>(block.y - picture.y) * stride + (block.x - picture.x), stride);
    });
    return !stopped;
}

void SurfaceSimulation::renderBlock(const Rect& block, double scale, Rendering rendering, Rgba8* dst, std::ptrdiff_t stride) const
{
    if (rendering == Rendering::Detailed && showsTufts(scale))
        renderTufts(block, scale, dst, stride);
    else
        renderAverages(block, scale, rendering == Rendering::Flat, dst, stride);
}

void SurfaceSimulation::renderTufts(const Rect& block, double scale, Rgba8* dst, std::ptrdiff_t stride) const
{
    const double pixels = scale * static_cast<double>(m_geometry.unit);
    const Sampling sampling = samplingFor(pixels);
    const double sampleScale = scale * sampling.perPixel;
    const Rect area = sampling.samplesOf(block);
    const Shader shader(m_geometry, m_geometry.settings.light, sampleScale);
    const int margin = shader.margin();
    const Rect wide{area.x - margin, area.y - margin, area.width + 2 * margin, area.height + 2 * margin};
    const Cells cells = cellsOf(cellsFor(m_geometry, wide, sampleScale));
    std::vector<Sample> samples(static_cast<std::size_t>(area.size().area()));
    if (std::any_of(cells.cells.begin(), cells.cells.end(), [](const Cells::Cell& c) { return c.present; })) {
        Relief relief(wide, sampleScale);
        buildRelief(m_geometry, cells, relief);
        std::vector<Lit> lit;
        shader.light(relief, area, lit);
        const Exposure exposure = exposureFor(pixels * sampling.perPixel);
        std::size_t i = 0;
        for (int y = area.top(); y < area.bottom(); ++y) {
            for (int x = area.left(); x < area.right(); ++x, ++i) {
                const std::size_t from = relief.index(x, y);
                if (relief.height[from] <= kNothing)
                    continue;
                const LinearColor& yarn = relief.albedo[from];
                samples[i] = {shown(yarn.r, lit[i], exposure), shown(yarn.g, lit[i], exposure), shown(yarn.b, lit[i], exposure), 1.0F};
            }
        }
    }
    resolve(samples, sampling, block.size(), dst, stride);
}

void SurfaceSimulation::renderAverages(const Rect& block, double scale, bool flat, Rgba8* dst, std::ptrdiff_t stride) const
{
    // A flat picture that is not reduced shows sharp design pixels, also if
    // rounding makes its scale a little smaller than 1:1.
    const bool reduced = scale * std::min(m_design->pitchX(), m_design->pitchY()) < 0.9999;
    const Sampling sampling{2, reduced};
    const Rect area = sampling.samplesOf(block);
    const double sampleScale = scale * sampling.perPixel;
    const PointF step{1.0 / (sampleScale * m_design->pitchX()), 1.0 / (sampleScale * m_design->pitchY())};
    std::vector<DesignSource::Average> averages(static_cast<std::size_t>(area.size().area()));
    m_design->averages(area, step, m_ground, averages.data());

    std::vector<Sample> samples(averages.size());
    if (flat) {
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = {averages[i].color.r, averages[i].color.g, averages[i].color.b, averages[i].coverage};
        resolve(samples, sampling, block.size(), dst, stride);
        return;
    }

    const auto& curves = toneCurves();
    const bool weave = m_geometry.settings.construction == Construction::FlatWeave;
    LinearColor warp;
    float warpShare = 0.0F;
    if (weave && !m_geometry.settings.warpFollowsDesign) {
        warp = toLinear(m_geometry.settings.warpColor);
        warpShare = static_cast<float>(m_geometry.weave.analyseFloats().warpShare);
    }
    std::size_t i = 0;
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x, ++i) {
            const float coverage = averages[i].coverage;
            if (coverage <= 0.0F)
                continue;
            const float inverse = 1.0F / coverage;
            LinearColor color{averages[i].color.r * inverse, averages[i].color.g * inverse, averages[i].color.b * inverse};
            if (warpShare > 0.0F) {
                color.r += (warp.r - color.r) * warpShare;
                color.g += (warp.g - color.g) * warpShare;
                color.b += (warp.b - color.b) * warpShare;
            }
            std::array<float, 9> weights{};
            weights[4] = 1.0F;
            if (!weave) {
                const std::array<float, 2> patch = m_geometry.patchAt((x + 0.5) / sampleScale, (y + 0.5) / sampleScale);
                const auto split = [](float value) -> std::array<float, 3> {
                    return {std::max(0.0F, -value), 1.0F - std::abs(value), std::max(0.0F, value)};
                };
                const std::array<float, 3> wx = split(patch[0]);
                const std::array<float, 3> wy = split(patch[1]);
                for (std::size_t k = 0; k < weights.size(); ++k)
                    weights[k] = wx[k % 3] * wy[k / 3];
            }
            const auto tone = [&](float value) {
                const float place = std::clamp(value, 0.0F, 1.0F) * static_cast<float>(kTones - 1);
                const auto low = static_cast<std::size_t>(std::min(place, static_cast<float>(kTones - 2)));
                const float part = place - static_cast<float>(low);
                float result = 0.0F;
                for (std::size_t k = 0; k < weights.size(); ++k) {
                    if (weights[k] > 0.0F)
                        result += weights[k] * (curves[k][low] + (curves[k][low + 1] - curves[k][low]) * part);
                }
                return result * coverage;
            };
            samples[i] = {tone(color.r), tone(color.g), tone(color.b), coverage};
        }
    }
    resolve(samples, sampling, block.size(), dst, stride);
}

Relief SurfaceSimulation::relief(const Rect& picture, double scale) const
{
    // One more sample on each side, so that normals at the edge are right.
    const Rect wide{picture.x - 1, picture.y - 1, picture.width + 2, picture.height + 2};
    Relief all(wide, scale);
    buildRelief(m_geometry, cellsOf(cellsFor(m_geometry, wide, scale)), all);
    Relief result(picture, scale);
    for (int y = picture.top(); y < picture.bottom(); ++y) {
        const std::size_t from = all.index(picture.left(), y);
        const std::size_t to = result.index(picture.left(), y);
        const auto width = static_cast<std::size_t>(picture.width);
        const auto copy = [&](const auto& source, auto& target) {
            std::copy_n(source.begin() + static_cast<std::ptrdiff_t>(from), width, target.begin() + static_cast<std::ptrdiff_t>(to));
        };
        copy(all.height, result.height);
        copy(all.normalX, result.normalX);
        copy(all.normalY, result.normalY);
        copy(all.tangentX, result.tangentX);
        copy(all.tangentY, result.tangentY);
        copy(all.albedo, result.albedo);
    }
    return result;
}

} // namespace loom::simulation
