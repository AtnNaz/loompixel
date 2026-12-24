#pragma once

#include <cstddef>
#include <functional>

namespace loom {

/// Runs body(i) for every i in [0, count) on a shared worker pool. The calling
/// thread takes part, and the call returns only once every index has finished.
/// Indices run in no particular order. A nested call runs serially. The first
/// exception thrown by body is rethrown here; the remaining indices are skipped.
void parallelFor(std::size_t count, const std::function<void(std::size_t)>& body);

[[nodiscard]] unsigned parallelThreadCount();

} // namespace loom
