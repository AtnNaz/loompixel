#pragma once

// Private to this module's source files: the only header that includes OpenCV.

#include "core/Result.h"
#include "document/DocumentState.h"
#include "raster/PixelImage.h"

#include <opencv2/core.hpp>

#include <cstdint>
#include <functional>

namespace loom::image {

/// Memory that an operation may take when it needs its whole area at once.
inline constexpr std::int64_t kNonLocalMemoryLimit = std::int64_t{1} << 30;

/// Fails when `area` needs more than kNonLocalMemoryLimit.
[[nodiscard]] Status checkNonLocalMemory(Size area, std::int64_t bytesPerPixel);

/// Runs `work` with OpenCV prepared and turns exceptions into errors.
///
/// OpenCV's own threads are switched off for the whole process. This module
/// divides the work with parallelFor and calls OpenCV from many workers at once;
/// a second pool below that would only make the threads compete.
[[nodiscard]] Result<DocumentState> guarded(const std::function<Result<DocumentState>()>& work);

/// The pixels as a CV_8UC4 matrix, without copying. Channel order R, G, B, A.
[[nodiscard]] inline cv::Mat matOf(PixelImage& image)
{
    return {image.size.height, image.size.width, CV_8UC4, image.pixels.data()};
}

/// cv::GaussianBlur with repeated borders and the same result on every processor.
void gaussianBlur(const cv::Mat& source, cv::Mat& target, cv::Size window, double sigma);

} // namespace loom::image
