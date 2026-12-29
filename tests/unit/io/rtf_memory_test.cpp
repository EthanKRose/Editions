// How much memory reading and writing takes, in a program of its own, as it counts all that is allocated.
#include "io/markdown/markdown_exporter.h"
#include "support/rtf.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <new>

#if defined(_MSC_VER) || defined(__linux__)
#include <malloc.h>
#else
#include <malloc/malloc.h>
#endif

using namespace de;
using namespace de::test;

namespace {

std::atomic<std::size_t> used{0}, most{0};

std::size_t sizeOfBlock(void* memory) {
#if defined(_MSC_VER)
    return _msize(memory);
#elif defined(__linux__)
    return malloc_usable_size(memory);
#else
    return malloc_size(memory);
#endif
}

void release(void* memory) noexcept {
    if (memory == nullptr)
        return;
    used -= sizeOfBlock(memory);
    std::free(memory); // NOLINT(cppcoreguidelines-no-malloc)
}

} // namespace

void* operator new(std::size_t size) {
    void* const memory = std::malloc(size > 0 ? size : 1); // NOLINT(cppcoreguidelines-no-malloc)
    if (memory == nullptr)
        throw std::bad_alloc();
    const std::size_t now = used += sizeOfBlock(memory);
    if (now > most)
        most = now;
    return memory;
}
// See background_job_test.cpp.
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    try {
        return operator new(size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}
void operator delete(void* memory) noexcept { release(memory); }
void operator delete(void* memory, std::size_t /*size*/) noexcept { release(memory); }

namespace {

constexpr std::size_t kilobyte = 1024;

std::string repeated(const std::string& text, int count) {
    std::string result;
    for (int i = 0; i < count; ++i)
        result += text;
    return result;
}
// Each time with another number for each `#`.
std::string numbered(const std::string& text, int count) {
    std::string result;
    for (int i = 1; i <= count; ++i)
        for (const char each : text)
            result += each == '#' ? std::to_string(i) : std::string(1, each);
    return result;
}

// Whether the file is read or refused, it takes no more than what may be kept and some for each byte.
void checkMemory(const char* what, const std::string& file) {
    INFO(what << ", a file of " << file.size() / kilobyte << " KB");
    REQUIRE(file.size() < 400 * kilobyte);
    Limits limits;
    limits.keptBytes = 4096 * kilobyte;
    const std::size_t before = used;
    most = before;
    static_cast<void>(tryRtf(file, limits));
    const std::size_t taken = most - before;
    CHECK(taken / kilobyte < (limits.keptBytes + 60 * file.size()) / kilobyte);
}

} // namespace

TEST_CASE("rtf memory: a small file that names something large many times") {
    const std::string name(20'000, 'a');
    std::string tabs;
    for (int i = 1; i <= 100; ++i)
        tabs += "\\tx" + std::to_string(i * 100);
    std::string edges;
    for (int i = 1; i <= 1024; ++i)
        edges += "\\cellx" + std::to_string(i * 20);
    const std::string font = "{\\fonttbl{\\f0 Arial;}{\\f1 " + name + ";}}";
    const std::string oldList = "{\\*\\pn\\pnlvlbody\\pndec{\\pntxtb " + name + "}}";

    checkMemory("fonts of looks", rtf(numbered("\\f1\\expndtw# x", 4000), font));
    checkMemory("fonts in the table",
                rtf("x", "{\\fonttbl" + numbered("{\\f#\\fcharset0 a;}", 15'000) + "}"));
    checkMemory("fonts of the runs of many styles",
                rtf("x", font + "{\\stylesheet" + numbered("{\\s#\\f1 a#;}", 8000) + "}"));
    checkMemory("fonts of lists",
                rtf("x", font + "{\\*\\listtable" +
                             repeated("{\\list{\\listlevel\\f1}{\\listlevel\\f1}}", 5000) + "}"));
    checkMemory("fonts of overrides",
                rtf("x", font + "{\\*\\listtable{\\list{\\listlevel}\\listid1}}{\\*\\listoverridetable" +
                             numbered("{\\listoverride\\listid1{\\lfolevel{\\listlevel\\f1}}\\ls#}", 4000) +
                             "}"));
    checkMemory("colors", rtf("x", "{\\colortbl" + repeated(";", 300'000) + "}"));
    checkMemory("names of styles in paragraphs",
                rtf(numbered("\\s1\\li# x\\par", 5000), "{\\stylesheet{\\s1 " + name + ";}}"));
    checkMemory("names of styles of characters",
                rtf(numbered("\\cs1\\expndtw# x", 5000), "{\\stylesheet{\\*\\cs1 " + name + ";}}"));
    checkMemory("names of styles in styles", rtf("x", "{\\stylesheet{\\s1 " + name + ";}" +
                                                          numbered("{\\s1#\\sbasedon1 a#;}", 6000) + "}"));
    checkMemory("tab stops of styles", rtf("x", "{\\stylesheet{\\s1" + tabs + " a;}" +
                                                    numbered("{\\s1#\\sbasedon1 a#;}", 12'000) + "}"));
    checkMemory("tab stops of paragraphs", rtf(tabs + numbered("\\li# x\\par", 20'000)));
    checkMemory("tab stops that change", rtf(tabs + numbered("{\\tx# x\\par}", 15'000)));
    checkMemory(
        "tab stops of lists",
        rtf("x", "{\\*\\listtable" + tabs + repeated("{\\list{\\listlevel}{\\listlevel}}", 8000) + "}"));
    checkMemory("text of old lists",
                rtf(oldList + repeated("a\\par{{\\*\\pn\\pnlvlbody\\pndec}b\\par}", 5000)));
    checkMemory("edges of cells", rtf("\\trowd" + edges + repeated("\\intbl\\cell\\row", 12'000)));
    checkMemory("edges of cells in many tables",
                rtf("\\trowd" + edges + repeated("\\intbl\\cell\\row\\pard\\par", 8000)));
    checkMemory("cells",
                rtf("\\trowd" + edges + repeated("\\intbl" + repeated("\\cell", 1024) + "\\row", 60)));
    checkMemory("pictures",
                rtf(repeated("{\\pict\\pngblip 89504e470d0a1a0a0000000d494844520000000100000001}", 4000)));
    checkMemory("links", rtf("{\\field{\\*\\fldinst HYPERLINK \"" + name + "\"}{\\fldrslt" +
                             repeated("{\\b x}y", 20'000) + "}}"));
}

TEST_CASE("markdown memory: rows are filled up in the file, not in the memory") {
    Row first;
    first.cells.assign(1000, ref(cell(p())));
    Table wide = table(first);
    wide.rows.resize(3000, ref(row(cell(p(u"a")))));
    const Document document = doc(wide);
    MemorySink sink;
    const std::size_t before = used;
    most = before;
    REQUIRE(MarkdownExporter().write(document, {}, sink, {}).ok());
    const std::size_t taken = most - before, size = sink.bytes().size();
    REQUIRE(size > 9'000'000);
    CHECK(taken / kilobyte < 9 * size / kilobyte); // the text in two encodings, as it grows
}
