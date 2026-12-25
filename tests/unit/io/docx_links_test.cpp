#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace de;
using namespace de::test;

namespace {

const std::vector<std::string> site{relationshipTo("rId5", "hyperlink", "https://example.org/a?b") +
                                    " TargetMode=\"External\""};

} // namespace

TEST_CASE("docx: a link has its target, and each one is its own") {
    const std::string link = "<w:hyperlink r:id=\"rId5\" w:anchor=\"part\" w:tooltip=\"tip\" "
                             "w:history=\"1\"><w:r><w:t>a</w:t></w:r>"
                             "<w:proofErr/><w:r><w:rPr><w:b/></w:rPr><w:t>b</w:t></w:r></w:hyperlink>";
    const ImportResult result = read(docx("<w:p>" + link + link + "<w:r><w:t>c</w:t></w:r></w:p>", {}, site));
    const Paragraph& paragraph = paragraphAt(result, 0);
    REQUIRE(paragraph.runs.size() == 5);
    const Ref<Link> first = paragraph.runs[0].link;
    REQUIRE(first);
    CHECK(first->url == u"https://example.org/a?b");
    CHECK(first->anchor == u"part");
    CHECK(first->tooltip == u"tip");
    CHECK(keptIn(first->unknown) == Lines{" w:history=1"});
    CHECK(paragraph.runs[1].link == first);
    CHECK(paragraph.runs[2].link != first);
    CHECK(paragraph.runs[4].link == nullptr);
    CHECK(result.document.anchors->size() == 0);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: links without a target or without content are reported") {
    const ImportResult result =
        read(docx("<w:p><w:hyperlink r:id=\"gone\"><w:r><w:t>a</w:t></w:r></w:hyperlink>"
                  "<w:hyperlink w:anchor=\"b\"/></w:p>"));
    CHECK(paragraphAt(result, 0).runs.at(0).link->url.empty());
    CHECK(linesOf(result.report) ==
          Lines{"Lost MissingTarget w:hyperlink gone", "Lost UnknownElement w:hyperlink"});
}
