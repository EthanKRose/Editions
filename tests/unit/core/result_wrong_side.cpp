// Must die with an assertion: it reads the value of a failed Result.
#include "core/base/result.h"

#include <csignal>
#include <cstdlib>

// NOLINTNEXTLINE(bugprone-exception-escape): dying is the point
int main() {
    std::signal(SIGABRT, [](int) { std::_Exit(3); }); // keeps Windows from opening a crash dialog
    const de::Result<int> failed = de::Error{de::ErrorCode::InvalidArgument, "expected", ""};
    return failed.value();
}
