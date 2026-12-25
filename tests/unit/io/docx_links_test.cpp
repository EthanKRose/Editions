#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace de;
using namespace de::test;

namespace {

std::vector<std::string> site() {
    return {relationshipTo("rId5", "hyperlink", "https://example.org/a?b") + " TargetMode=\"External\""};
}

} // namespace

TEST_CASE("docx: a link has its target, and each one is its own") {
    const std::string link = "<w:hyperlink r:id=\"rId5\" w:anchor=\"part\" w:tooltip=\"tip\" "
                             "w:history=\"1\"><w:r><w:t>a</w:t></w:r>"
                             "<w:proofErr/><w:r><w:rPr><w:b/></w:rPr><w:t>b</w:t></w:r></w:hyperlink>";
    const ImportResult result =
        read(docx("<w:p>" + link + link + "<w:r><w:t>c</w:t></w:r></w:p>", {}, site()));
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

TEST_CASE("docx: a HYPERLINK field with a switch that changes nothing is a link") {
    const auto linkOf = [](std::string_view code) {
        const ImportResult result = read(docx("<w:p><w:fldSimple w:instr=\"HYPERLINK " + std::string(code) +
                                              "\"><w:r><w:t>a</w:t></w:r></w:fldSimple></w:p>"));
        CHECK(result.report.items.empty());
        const Ref<Link> link = paragraphAt(result, 0).runs.at(0).link;
        return link ? toUtf8(link->url + u" " + link->anchor) : "none";
    };
    CHECK(linkOf("&quot;http://e.org&quot; \\h") == "http://e.org ");
    CHECK(linkOf("&quot;http://e.org&quot; \\* MERGEFORMAT") == "http://e.org ");
    CHECK(linkOf("\\l &quot;place&quot; \\h \\* MERGEFORMAT") == " place");
    CHECK(linkOf("&quot;#place&quot;") == " place");
}

TEST_CASE("docx: an external link that is only a place leads into the document") {
    const ImportResult result =
        read(docx("<w:p><w:hyperlink r:id=\"l\"><w:r><w:t>a</w:t></w:r></w:hyperlink></w:p>", {},
                  {relationshipTo("l", "hyperlink", "#bm") + " TargetMode=\"External\""}));
    const Link& link = *paragraphAt(result, 0).runs.at(0).link;
    CHECK(link.url.empty());
    CHECK(link.anchor == u"bm");
}
