// The debug library of MSVC shows what it finds in a window and waits for a click. In a test it has to be a
// message and the end of the program.
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#include <initializer_list>

namespace {

const bool areInTheOutput = [] {
    for (const int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
    return true;
}();

} // namespace
#endif
