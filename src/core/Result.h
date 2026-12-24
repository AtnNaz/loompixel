#pragma once

#include <string>
#include <utility>
#include <variant>

namespace loom {

enum class ErrorCode {
    InvalidArgument,
    FileNotFound,
    ReadFailed,
    WriteFailed,
    UnsupportedFormat,
    UnsupportedVersion,
    CorruptData,
    LimitExceeded,
    OutOfMemory,
    Cancelled,
    Internal,
};

struct Error {
    ErrorCode code = ErrorCode::Internal;
    std::string message;
};

/// Value or Error. Expected failures (bad files, full disks) travel through
/// Result; exceptions are reserved for programming errors and exhausted memory.
template <typename T>
class [[nodiscard]] Result {
public:
    Result(T value) : m_data(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : m_data(std::in_place_index<1>, std::move(error)) {}

    [[nodiscard]] bool ok() const { return m_data.index() == 0; }
    explicit operator bool() const { return ok(); }

    [[nodiscard]] T& value() & { return std::get<0>(m_data); }
    [[nodiscard]] const T& value() const& { return std::get<0>(m_data); }
    [[nodiscard]] T&& value() && { return std::get<0>(std::move(m_data)); }
    [[nodiscard]] const Error& error() const { return std::get<1>(m_data); }

private:
    std::variant<T, Error> m_data;
};

using Status = Result<std::monostate>;
[[nodiscard]] inline Status okStatus() { return Status{std::monostate{}}; }

} // namespace loom
