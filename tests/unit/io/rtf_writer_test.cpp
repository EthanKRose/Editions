#include "io/rtf/rtf_exporter.h"
#include "support/fields.h"
#include "support/rtf.h"
#include "support/text_files.h"

#include <algorithm>

using namespace de;
using namespace de::test;

namespace {

bool has(const std::string& file, std::string_view text) { return file.find(text) != std::string::npos; }

Slice sliceOf(Document document, bool isOpen) {
    Slice result;
    result.content = std::move(document);
    result.openEnd = isOpen;
    return result;
}

Slice readBack(const std::string& file) {
    MemorySource source(bytesOf(file));
    auto result = readRtfSlice(source, defaultDocument(PageSize::A4), {});
    REQUIRE(result.ok());
    return std::move(result).value();
}

bool verifies(const Document& document, const std::string& file) {
    MemorySource source(bytesOf(file));
    return verifyRtf(document, source, {}).ok();
}

} // namespace

TEST_CASE("rtf writer: ASCII only, with a sign for programs that know no Unicode") {
    const WrittenText written = writtenBy(RtfExporter(), doc(p(u"a{b}\\c\u00E9\u4E2D\U0001F600")));
    CHECK(has(written.file, R"( a\{b\}\\c\u233?\u20013?\u-10179?\u-8704?})"));
    CHECK(std::ranges::all_of(written.file, [](char c) { return c == '\n' || (c >= ' ' && c <= '~'); }));
    CHECK(written.lost.empty());
}

TEST_CASE("rtf writer: each kind of loss is told once") {
    const Document document =
        doc(opaque(), p(u"a"), opaque(), table(row(cell(table(row(cell(p(u"b")))), p()))),
            table(row(cell(table(row(cell(p(u"c")))), p()))), p(u"d"));
    const WrittenText written = writtenBy(RtfExporter(), document);
    CHECK(std::ranges::count(written.lost, "content that Editions keeps but does not know") == 1);
    CHECK(std::ranges::count(written.lost, "tables in tables, which become lines") == 1);
    CHECK(std::ranges::count(written.lost, "tables without a line between them") == 1);
    CHECK(written.lost.size() == 3);
    const std::string text = shown(readRtf(written.file).document);
    CHECK((has(text, "b") && has(text, "c") && has(text, "d")));
}

TEST_CASE("rtf writer: a piece for the clipboard shows nothing that was not copied") {
    const Document document = doc(p({r(u"seen"), r(u"hidden", only(&RunProps::hidden, true)),
                                     deleted(r(u"deleted")), r(u"end", bold())}));
    const std::string file = rtfOf(sliceOf(document, true));
    CHECK((has(file, "seen") && has(file, "end") && has(file, "\\b")));
    for (const char* each :
         {"hidden", "deleted", "heading", "\\info", "\\paperw", "\\defchp", "\\listtable"}) {
        INFO(each);
        CHECK_FALSE(has(file, each));
    }
}

TEST_CASE("rtf writer: a piece for the clipboard keeps whether its last paragraph was complete") {
    for (const bool isOpen : {true, false}) {
        const Slice read = readBack(rtfOf(sliceOf(doc(p(u"one"), p(u"two")), isOpen)));
        CHECK(shown(read.content) == "one\ntwo\n");
        CHECK(read.openEnd == isOpen);
    }
}

TEST_CASE("rtf writer: a file with another text is found before it replaces the old one") {
    const Document document = doc(p(u"one"), p(u"two"));
    const std::string file = writtenBy(RtfExporter(), document).file;
    CHECK(verifies(document, file));
    CHECK_FALSE(verifies(doc(p(u"one"), p(u"twx")), file));
    CHECK_FALSE(verifies(doc(p(u"one")), file));
    CHECK_FALSE(verifies(document, file.substr(0, file.find("two"))));
    CHECK_FALSE(verifies(document, ""));
}
