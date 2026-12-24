#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

constexpr std::string_view text =
    "<w:p><w:pPr><w:pStyle w:val=\"A\"/></w:pPr><w:r><w:t>text</w:t></w:r></w:p>";

std::vector<RawEntry> withParts(const std::vector<DocxPart>& parts, std::string_view inside = text) {
    return entriesOf(rootOf("document", "<w:body>" + std::string(inside) + "</w:body>"), parts);
}

// The archive says that the bytes of this part are others than they are.
std::string withWrongSum(std::vector<RawEntry> entries, std::string_view name) {
    entryNamed(entries, name).crc = 1;
    return zipOf(entries);
}

} // namespace

TEST_CASE("docx: a damaged part that is not the main one leaves the rest") {
    const std::vector<DocxPart> parts{styles("<w:style w:styleId=\"A\"/>"), numbering(""), settings("")};
    for (const std::string& name :
         {std::string("styles"), std::string("numbering"), std::string("settings")}) {
        const std::string path = "word/" + name + ".xml";
        std::vector<std::string> files{withWrongSum(withParts(parts), path)};
        for (const std::string& content :
             {std::string("<w:" + name + "/>"), std::string("<x/>"), std::string("")}) {
            std::vector<RawEntry> entries = withParts(parts); // no XML, and another root than it should have
            entryNamed(entries, path).packed = content;
            files.push_back(zipOf(entries));
        }
        for (const std::string& file : files) {
            const ImportResult result = read(file);
            CAPTURE(name);
            CHECK(result.isPartial);
            CHECK(paragraphAt(result, 0).text == u"text");
            CHECK(linesOf(result.report).front() == "Lost DamagedPart " + path);
            CHECK(result.document.original->find(path) != nullptr);
        }
    }
}

TEST_CASE("docx: a damaged header stays named in its section") {
    const std::string reference = "<w:headerReference w:type=\"default\" r:id=\"h1\"/>";
    const std::string end = "<w:p><w:pPr><w:sectPr>" + reference + "</w:sectPr></w:pPr></w:p>";
    const ImportResult result =
        read(withWrongSum(withParts({headerPart("h1", "<w:p/>")}, end + end + "<w:p/>"), "word/h1.xml"));
    CHECK(result.isPartial);
    CHECK(linesOf(result.report) == Lines{"Lost DamagedPart word/h1.xml"});
    for (std::size_t i = 0; i < 2; ++i)
        CHECK(keptIn(paragraphAt(result, i).mark.sectionBreak->unknown) == Lines{reference});
}

TEST_CASE("docx: a damaged picture leaves its place, a damaged list of relationships the part") {
    const std::string drawing =
        "<w:p><w:r><w:drawing><wp:inline><a:graphic><a:graphicData><pic:pic><pic:blipFill><a:blip "
        "r:embed=\"i\"/>"
        "</pic:blipFill></pic:pic></a:graphicData></a:graphic></wp:inline></w:drawing></w:r></w:p>";
    const ImportResult picture =
        read(withWrongSum(withParts({media("i", "x")}, drawing), "word/media/i.png"));
    CHECK(picture.isPartial);
    CHECK(std::get<Ref<Image>>(paragraphAt(picture, 0).objects.at(0))->blob.bytes().empty());
    CHECK(linesOf(picture.report) == Lines{"Lost DamagedPart word/media/i.png"});

    std::vector<RawEntry> entries = withParts({styles("")});
    entries.push_back({"word/_rels/styles.xml.rels", "<x"});
    const ImportResult list = read(zipOf(entries));
    CHECK(list.isPartial);
    CHECK(linesOf(list.report).front() == "Lost DamagedPart word/_rels/styles.xml.rels");
}

TEST_CASE("docx: a damaged part that nobody reads is kept and reported, but nothing is missing") {
    std::vector<RawEntry> entries = withParts({});
    entries.push_back({"custom/item.bin", "x"});
    entryNamed(entries, "word/document.xml").packed = rootOf("document", "<w:body><w:p/></w:body>");
    const ImportResult result = read(withWrongSum(entries, "custom/item.bin"));
    CHECK_FALSE(result.isPartial);
    CHECK(linesOf(result.report) == Lines{"Preserved DamagedPart custom/item.bin"});
}

TEST_CASE("docx: a relationship that leads to no part") {
    const ImportResult result = read(
        docx("<w:p/>", {},
             {relationshipTo("rId1", "styles", "gone.xml"),
              relationshipTo("rId2", "numbering", "../../../outside.xml"),
              relationshipTo("rId3", "settings", "http://example.org/s.xml") + " TargetMode=\"External\"",
              relationshipTo("rId4", "theme", "document.xml")}));
    CHECK(result.isPartial);
    Lines lines = linesOf(result.report);
    std::ranges::sort(lines);
    CHECK(lines == Lines{"Lost DamagedPart ../../../outside.xml", "Lost DamagedPart gone.xml",
                         "Lost DamagedPart http://example.org/s.xml", "Lost DamagedPart word/document.xml"});
}

TEST_CASE("docx: a damaged main part refuses the file") {
    CHECK_FALSE(errorOf(withWrongSum(withParts({}), "word/document.xml")).empty());
    std::vector<RawEntry> entries = withParts({});
    entryNamed(entries, "word/document.xml").packed.pop_back();
    CHECK_FALSE(errorOf(zipOf(entries)).empty());
}

TEST_CASE("docx: reading can be cancelled") {
    std::stop_source stop;
    stop.request_stop();
    const auto result = tryRead(docx(text), {}, stop.get_token());
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().message == cancelledError().message);
}
