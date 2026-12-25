#include "image_processing/OpenCv.h"

#include <opencv2/core/utility.hpp>
#include <opencv2/core/utils/logger.hpp>
#include <opencv2/imgproc.hpp>

#include <mutex>
#include <new>
#include <string>

namespace loom::image {
namespace {

void prepareOpenCv()
{
    static std::once_flag once;
    std::call_once(once, [] {
        cv::utils::logging::setLogLevel(cv::utils::logging::LOG_LEVEL_ERROR);
        cv::setNumThreads(1);
        // The message reaches the user as an Error; do not print it as well.
        cv::redirectError([](int, const char*, const char*, const char*, int, void*) { return 0; });
    });
}

Error outOfMemory() { return {ErrorCode::OutOfMemory, "There is not enough memory for this operation."}; }

} // namespace

Status checkNonLocalMemory(Size area, std::int64_t bytesPerPixel)
{
    const std::int64_t limit = kNonLocalMemoryLimit / bytesPerPixel;
    if (area.area() <= limit)
        return okStatus();
    return Error{ErrorCode::LimitExceeded,
                 "This command needs the whole area in memory at once, and " + std::to_string(area.width) + " x "
                     + std::to_string(area.height) + " pixels are too many. Select an area of at most "
                     + std::to_string(limit / 1'000'000) + " million pixels."};
}

Result<DocumentState> guarded(const std::function<Result<DocumentState>()>& work)
{
    prepareOpenCv();
    try {
        return work();
    } catch (const cv::Exception& e) {
        if (e.code == cv::Error::StsNoMem)
            return outOfMemory();
        return Error{ErrorCode::Internal, "The image library reported a problem: " + e.err};
    } catch (const std::bad_alloc&) {
        return outOfMemory();
    }
}

void gaussianBlur(const cv::Mat& source, cv::Mat& target, cv::Size window, double sigma)
{
#if CV_VERSION_MAJOR > 4 || (CV_VERSION_MAJOR == 4 && CV_VERSION_MINOR >= 11)
    cv::GaussianBlur(source, target, window, sigma, sigma, cv::BORDER_REPLICATE, cv::ALGO_HINT_ACCURATE);
#else // where nothing else exists
    cv::GaussianBlur(source, target, window, sigma, sigma, cv::BORDER_REPLICATE);
#endif
}

} // namespace loom::image
