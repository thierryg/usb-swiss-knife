#include "core/common/Result.h"

#include <cerrno>
#include <cstring>

namespace usk {

std::unexpected<Error> failErrno(Message message)
{
    const int code = errno;
    return fail(ErrorCode::Io, std::move(message), QString::fromLocal8Bit(std::strerror(code)));
}

} // namespace usk
