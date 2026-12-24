#include "io/base/limits.h"

namespace de {

Error tooMany(const std::string& what, std::uint64_t most) {
    return {ErrorCode::LimitExceeded, what + ": at most " + std::to_string(most), {}};
}

Error tooLarge(const std::string& what, std::uint64_t mostBytes) {
    const bool isWhole = mostBytes >= Limits::megabyte && mostBytes % Limits::megabyte == 0;
    return {ErrorCode::LimitExceeded,
            what + ": at most " +
                (isWhole ? std::to_string(mostBytes / Limits::megabyte) + " MB"
                         : std::to_string(mostBytes) + " bytes"),
            {}};
}

} // namespace de
