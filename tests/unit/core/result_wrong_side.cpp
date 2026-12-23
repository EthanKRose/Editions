// Must die with an assertion: it reads the wrong side of a Result. Built once for each way of reading,
// chosen by WRONG_SIDE.
#include "core/base/result.h"

#include <csignal>
#include <cstdlib>
#include <utility>

// NOLINTNEXTLINE(bugprone-exception-escape): dying is the point
int main() {
    std::signal(SIGABRT, [](int) { std::_Exit(3); }); // keeps Windows from opening a crash dialog
    de::Result<int> failed = de::Error{de::ErrorCode::InvalidArgument, "expected", ""};
#if WRONG_SIDE == 1
    return failed.value(); // value() &
#elif WRONG_SIDE == 2
    return std::as_const(failed).value();
#elif WRONG_SIDE == 3
    return std::move(failed).value();
#elif WRONG_SIDE == 4
    return de::Result<int>(7).error().message.empty() ? 1 : 2;
#else
    return de::Result<void>().error().message.empty() ? 1 : 2;
#endif
}
