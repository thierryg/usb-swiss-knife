/// @file Result.h
/// Error handling vocabulary shared by every module.
#pragma once

#include "core/common/Message.h"

#include <expected>
#include <utility>

namespace usk {

/// Broad failure families, so callers can react without parsing messages.
enum class ErrorCode {
    InvalidArgument, ///< The caller or the user supplied an unacceptable value.
    NotFound,        ///< A device, a file or a program does not exist.
    Io,              ///< Reading or writing failed.
    Conflict,        ///< The current state is incompatible with the operation.
    Denied,          ///< The user is not authorized, or refused to authenticate.
    Unsafe,          ///< A safety rule forbids the operation on this device.
    Process,         ///< A child process failed to start or returned an error.
    Timeout,         ///< An operation did not finish in time.
    Format,          ///< Input data is malformed or unsupported.
    Integrity,       ///< A checksum or a read-back verification failed.
    Cancelled,       ///< The user stopped the operation.
};

/// Failure description. `message` is suitable for end users; `details` holds technical context
/// such as the standard error of a child process and is never translated.
struct Error
{
    ErrorCode code{ErrorCode::InvalidArgument};
    Message message{};
    QString details{};

    [[nodiscard]] QString localized() const
    {
        return details.isEmpty() ? message.localized() : message.localized() + "\n\n" + details;
    }
    [[nodiscard]] QString english() const
    {
        return details.isEmpty() ? message.english() : message.english() + "\n" + details;
    }
};

/// Value of type T, or an Error. The project does not throw for expected failures.
template <typename T> using Result = std::expected<T, Error>;

/// Outcome of an operation that yields no value.
using Status = Result<void>;

/// Builds the error alternative of a Result.
[[nodiscard]] inline std::unexpected<Error> fail(ErrorCode code, Message message, QString details = {})
{
    return std::unexpected(Error{code, std::move(message), std::move(details)});
}

/// Builds an Io error from the current value of errno.
[[nodiscard]] std::unexpected<Error> failErrno(Message message);

} // namespace usk

/// Returns the error of a Status to the caller.
#define USK_TRY(expression)                                                                                            \
    if (auto uskStatus = (expression); !uskStatus) {                                                                   \
        return std::unexpected(std::move(uskStatus).error());                                                          \
    }
