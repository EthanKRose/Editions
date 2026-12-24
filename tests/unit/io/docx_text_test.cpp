#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <variant>

using namespace de;
using namespace de::test;

namespace {

std::string run(std::string_view inside) { return "<w:r>" + std::string(inside) + "</w:r>"; }
std::string paragraph(std::string_view inside) { return "<w:p>" + std::string(inside) + "</w:p>"; }

std::u16string textOf(std::string_view runs) { return paragraphAt(read(docx(paragraph(runs))), 0).text; }

} // namespace

TEST_CASE("docx: paragraphs and runs come in order, equal neighbours as one run") {
    const ImportResult result =
        read(docx(paragraph(run("<w:t>one </w:t>") + run("<w:t>and</w:t>") +
                            run("<w:rPr><w:b/></w:rPr><w:t>bold</w:t>") +
                            run("<w:rPr><w:b w:val=\"true\"/></w:rPr><w:t>er</w:t>")) +
                  paragraph(run("<w:t>\xC3\xA9 \xF0\x9F\x91\xA9 &amp; &lt;</w:t>")) + "<w:p/>"));
    REQUIRE(body(result.document).size() == 3);
    CHECK(paragraphAt(result, 0).text == u"oneandbolder");
    REQUIRE(paragraphAt(result, 0).runs.size() == 2);
    CHECK(*paragraphAt(result, 0).runs[0].props == RunProps{});
    CHECK(*paragraphAt(result, 0).runs[1].props == bold());
    CHECK(paragraphAt(result, 1).text == u"\u00E9 \U0001F469 & <");
    CHECK(paragraphAt(result, 2).text.empty());
    CHECK(result.report.items.empty());
    CHECK_FALSE(result.isPartial);
    CHECK_FALSE(result.isTemplate);
    CHECK(result.document.original != nullptr);
}

TEST_CASE("docx: spaces at the ends of a text count only if the file says so") {
    CHECK(textOf(run("<w:t xml:space=\"preserve\"> a </w:t>") + run("<w:t> b\n </w:t>")) == u" a b");
    CHECK(textOf(run("<w:t xml:space=\"preserve\">a\r\nb&#13;c&#9;d</w:t>")) == u"a b c\td");
}

TEST_CASE("docx: characters that stand as elements in a run") {
    const ImportResult result = read(
        docx(paragraph(run("<w:t>a</w:t><w:tab/><w:br/><w:cr/><w:noBreakHyphen/><w:softHyphen/>"
                           "<w:br w:type=\"textWrapping\"/><w:br w:type=\"page\"/><w:br w:type=\"column\"/>"
                           "<w:lastRenderedPageBreak/>"))));
    const Paragraph& read = paragraphAt(result, 0);
    CHECK(read.text == u"a\t\n\n\u2011\u00AD\n\uFFFC\uFFFC");
    REQUIRE(read.objects.size() == 2);
    CHECK(std::get<Ref<Break>>(read.objects[0])->kind == BreakKind::Page);
    CHECK(std::get<Ref<Break>>(read.objects[1])->kind == BreakKind::Column);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: characters that no document may hold are replaced one for one") {
    CHECK(textOf(run("<w:t>a\xEF\xBF\xBC"
                     "b</w:t>")) == u"a\uFFFDb");
}

TEST_CASE("docx: a paragraph keeps the formatting of its mark") {
    const ImportResult result = read(docx("<w:p><w:pPr><w:rPr><w:b/></w:rPr></w:pPr></w:p>"));
    CHECK(*paragraphAt(result, 0).mark.props == bold());
    CHECK(*paragraphAt(result, 0).props == ParagraphProps{});
}

TEST_CASE("docx: runs and paragraphs that look the same share their properties") {
    const std::string bold = run("<w:rPr><w:b/></w:rPr><w:t>b</w:t>");
    const std::string centred = "<w:pPr><w:jc w:val=\"center\"/></w:pPr>";
    const ImportResult result = read(docx(paragraph(centred + bold) + paragraph(centred + bold)));
    CHECK(paragraphAt(result, 0).props == paragraphAt(result, 1).props);
    CHECK(paragraphAt(result, 0).runs[0].props == paragraphAt(result, 1).runs[0].props);
    CHECK(paragraphAt(result, 0).props->alignment == Alignment::Center);
}

TEST_CASE("docx: what belongs to one editing session is left out without a word") {
    const ImportResult result =
        read(docx("<w:p w:rsidR=\"00A1\" w:rsidRDefault=\"00A1\" w14:paraId=\"12AB34CD\" "
                  "w14:textId=\"77777777\"><w:proofErr w:type=\"spellStart\"/>"
                  "<w:r w:rsidRPr=\"00A2\"><w:t>x</w:t></w:r></w:p>"));
    CHECK(paragraphAt(result, 0).text == u"x");
    CHECK(paragraphAt(result, 0).objects.empty());
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: a body without a paragraph at its end gets one") {
    const ImportResult result = read(docx(""));
    REQUIRE(body(result.document).size() == 1);
    CHECK(linesOf(result.report) == Lines{"Approximated Repaired w:body"});
}

TEST_CASE("docx: a main part that is no document is refused") {
    CHECK_FALSE(errorOf(zipOf(entriesOf("<x/>", {}))).empty());
    CHECK_FALSE(errorOf(zipOf(entriesOf(rootOf("document", ""), {}))).empty());
    CHECK_FALSE(errorOf(zipOf(entriesOf(rootOf("hdr", "<w:body/>"), {}))).empty());
    CHECK_FALSE(errorOf(zipOf(entriesOf("<w:document", {}))).empty());
    CHECK_FALSE(errorOf("no zip").empty());
}

TEST_CASE("docx: a template says that it is one") {
    const std::string type = std::string(wordTypes) + "template.main+xml";
    CHECK(read(zipOf(entriesOf(rootOf("document", "<w:body><w:p/></w:body>"), {}, {}, type))).isTemplate);
}
