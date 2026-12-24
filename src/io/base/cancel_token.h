#pragma once

#include "core/base/result.h"

#include <stop_token>

namespace de {

// Tells a long read or write to end early. A default one never does. Whoever holds the std::stop_source
// knows whether it stopped the work, so the error that comes back needs no code of its own.
using CancelToken = std::stop_token;

// What a stopped read or write returns.
inline Error cancelledError() { return Error{ErrorCode::InvalidArgument, "the work was cancelled", {}}; }

} // namespace de
