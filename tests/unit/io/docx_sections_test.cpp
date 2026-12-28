#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

SectionProps lastSection(std::string_view inside) {
    return *read(docx("<w:p/><w:sectPr>" + std::string(inside) + "</w:sectPr>")).document.finalSection;
}

std::string reference(std::string_view kind, std::string_view type, std::string_view id) {
    return "<w:" + std::string(kind) + "Reference w:type=\"" + std::string(type) + "\" r:id=\"" +
           std::string(id) + "\"/>";
}

std::u16string textIn(const Document& document, std::optional<StoryId> story) {
    REQUIRE(story.has_value());
    return get<Paragraph>(document.stories->find(story.value_or(StoryId{}))->blocks, 0).text;
}

constexpr std::string_view one = "<w:p><w:r><w:t>one</w:t></w:r></w:p>";
constexpr std::string_view two = "<w:p><w:r><w:t>two</w:t></w:r></w:p>";

} // namespace

TEST_CASE("docx: every section property of the model is read") {
    const SectionProps read = lastSection(
        "<w:footnotePr><w:numFmt w:val=\"lowerRoman\"/><w:numStart w:val=\"4\"/><w:numRestart "
        "w:val=\"eachSect\"/></w:footnotePr><w:type w:val=\"oddPage\"/>"
        "<w:pgSz w:w=\"16838\" w:h=\"11906\" w:orient=\"landscape\" w:code=\"9\"/>"
        "<w:pgMar w:top=\"1440\" w:right=\"100\" w:bottom=\"-1440\" w:left=\"200\" w:header=\"708\" "
        "w:footer=\"709\" w:gutter=\"1\"/><w:pgNumType w:fmt=\"upperLetter\" w:start=\"0\"/>"
        "<w:cols w:num=\"2\" w:space=\"720\" w:sep=\"1\"/><w:titlePg/><w:docGrid w:linePitch=\"360\"/>");
    SectionProps wanted;
    wanted.footnotes = {NumberFormat::LowerRoman, 4U, NoteRestart::EachSection};
    wanted.start = SectionStart::OddPage;
    wanted.pageWidth = fromTwips(16838);
    wanted.pageHeight = fromTwips(11906);
    wanted.landscape = true;
    wanted.marginTop = fromTwips(1440);
    wanted.marginRight = fromTwips(100);
    wanted.marginBottom = fromTwips(-1440);
    wanted.marginLeft = fromTwips(200);
    wanted.marginHeader = fromTwips(708);
    wanted.marginFooter = fromTwips(709);
    wanted.gutter = fromTwips(1);
    wanted.pageNumberFormat = NumberFormat::UpperLetter;
    wanted.pageNumberStart = 0U;
    wanted.columnCount = 2U;
    wanted.columnSpacing = fromTwips(720);
    wanted.columnSeparator = true;
    wanted.differentFirstPage = true;
    wanted.unknown = read.unknown;
    CHECK(read == wanted);
    CHECK(keptIn(read.unknown) == Lines{"<w:docGrid w:linePitch=\"360\"/>", "w:pgSz w:code=9"});

    const SectionProps uneven = lastSection("<w:cols w:num=\"2\" w:equalWidth=\"0\"><w:col w:w=\"100\" "
                                            "w:space=\"20\"/><w:col w:w=\"300\"/></w:cols>");
    CHECK(uneven.unequalColumns == std::vector<Column>{{fromTwips(100), fromTwips(20)}, {fromTwips(300), 0}});
}

TEST_CASE("docx: pages have a size that can be laid out") {
    const ImportResult result = read(docx("<w:p/><w:sectPr><w:pgSz w:w=\"1\" w:h=\"999999\"/></w:sectPr>"));
    CHECK(result.document.finalSection->pageWidth == Emu{91440});
    CHECK(result.document.finalSection->pageHeight == 22 * Emu{914400});
    CHECK(linesOf(result.report) ==
          Lines{"Approximated OutOfRange w:pgSz w", "Approximated OutOfRange w:pgSz h"});
}

TEST_CASE("docx: sections end at paragraphs of the body, also in content controls") {
    const std::string end = "<w:p><w:pPr><w:sectPr><w:titlePg/></w:sectPr></w:pPr></w:p>";
    const ImportResult result =
        read(docx(end + "<w:sdt><w:sdtContent>" + end + "</w:sdtContent></w:sdt><w:tbl><w:tr><w:tc>" + end +
                  "</w:tc></w:tr></w:tbl><w:sectPr/>" + end));
    CHECK(paragraphAt(result, 0).mark.sectionBreak->differentFirstPage == true);
    const Wrapper& wrapper = get<Wrapper>(body(result.document), 1);
    CHECK(get<Paragraph>(wrapper.children, 0).mark.sectionBreak != nullptr);
    const Table& table = get<Table>(body(result.document), 2);
    const Paragraph& inCell = get<Paragraph>(table.rows.at(0)->cells.at(0)->children, 0);
    CHECK(inCell.mark.sectionBreak == nullptr);
    CHECK(keptIn(inCell.props->unknown) == Lines{"<w:sectPr><w:titlePg/></w:sectPr>"});
    CHECK(get<OpaqueBlock>(body(result.document), 3).xml->xml == "<w:sectPr/>"); // not at the end
}

TEST_CASE("docx: headers and footers are stories, one for each part") {
    const std::string first = "<w:p><w:pPr><w:sectPr>" + reference("header", "default", "h1") +
                              reference("header", "first", "h2") + reference("header", "even", "h1") +
                              reference("footer", "default", "f1") + "</w:sectPr></w:pPr></w:p>";
    const ImportResult result =
        read(docx(first + "<w:p/><w:sectPr>" + reference("header", "default", "h1") + "</w:sectPr>",
                  {headerPart("h1", one), headerPart("h2", two), footerPart("f1", two)}));
    const SectionProps& section = *paragraphAt(result, 0).mark.sectionBreak;
    CHECK(textIn(result.document, section.headerDefault) == u"one");
    CHECK(textIn(result.document, section.headerFirst) == u"two");
    CHECK(textIn(result.document, section.footerDefault) == u"two");
    CHECK(section.headerEven == section.headerDefault);
    CHECK_FALSE(section.footerFirst.has_value());
    CHECK(result.document.finalSection->headerDefault == section.headerDefault);
    CHECK(result.document.stories->size() == 4);
    CHECK(result.document.stories->find(section.headerDefault.value_or(StoryId{}))->docxId == "word/h1.xml");
    CHECK(result.document.stories->find(section.headerDefault.value_or(StoryId{}))->kind ==
          StoryKind::Header);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: relationships in a header are its own") {
    std::vector<RawEntry> entries =
        entriesOf(rootOf("document", "<w:body><w:p/><w:sectPr>" + reference("header", "default", "h1") +
                                         "</w:sectPr></w:body>"),
                  {headerPart("h1", "<w:p><w:r><x:a r:id=\"rId9\"/></w:r></w:p>")},
                  {relationshipTo("rId9", "chart", "wrong.xml")});
    entries.push_back(
        {"word/_rels/h1.xml.rels", relationshipsPart({relationshipTo("rId9", "chart", "right.xml")})});
    const ImportResult result = read(zipOf(entries));
    const Ref<Story> header =
        result.document.stories->find(result.document.finalSection->headerDefault.value_or(StoryId{}));
    const auto& object = std::get<Ref<OpaqueInline>>(get<Paragraph>(header->blocks, 0).objects.at(0));
    CHECK(object->xml->relationships.at(0).target == "/word/right.xml");
}

TEST_CASE("docx: a part that is used as a header and as a footer gives two stories") {
    const ImportResult result = read(docx("<w:p/><w:sectPr>" + reference("header", "default", "h1") +
                                              reference("footer", "default", "h1") + "</w:sectPr>",
                                          {headerPart("h1", one)}));
    const SectionProps& section = *result.document.finalSection;
    CHECK(textIn(result.document, section.headerDefault) == u"one");
    CHECK(textIn(result.document, section.footerDefault) == u"one");
    CHECK(section.headerDefault != section.footerDefault);
    CHECK(result.document.stories->find(section.footerDefault.value_or(StoryId{}))
              ->docxId.empty()); // a new part when saved
}

TEST_CASE("docx: a reference to a header that is not there is kept as it was") {
    const std::string gone = reference("header", "default", "gone");
    const std::string odd = reference("header", "odd", "h1");
    const ImportResult result =
        read(docx("<w:p/><w:sectPr>" + gone + odd + reference("header", "first", "h1") +
                      reference("header", "first", "h1") + "</w:sectPr>",
                  {headerPart("h1", one)}));
    CHECK_FALSE(result.document.finalSection->headerDefault.has_value());
    CHECK(keptIn(result.document.finalSection->unknown) == Lines{gone, odd});
    CHECK(linesOf(result.report) == Lines{"Lost MissingTarget w:headerReference gone",
                                          "Approximated Repeated w:headerReference first"});
}

TEST_CASE("docx: a header without a paragraph gets one, and has no sections") {
    const ImportResult result = read(docx(
        "<w:p/><w:sectPr>" + reference("header", "default", "h1") + "</w:sectPr>", {headerPart("h1", "")}));
    CHECK(textIn(result.document, result.document.finalSection->headerDefault).empty());
    CHECK(linesOf(result.report) == Lines{"Approximated Repaired w:hdr"});
}

TEST_CASE("docx: the settings that we own are read, and those of the document element are kept") {
    const ImportResult result = read(zipOf(entriesOf(
        rootOf("document", "<w:background w:color=\"FF0000\"/><w:body><w:p/></w:body>"),
        {settings(
            "<w:zoom w:percent=\"90\"/><w:trackRevisions/><w:defaultTabStop w:val=\"708\"/>"
            "<w:evenAndOddHeaders w:val=\"1\"/><w:footnotePr><w:numFmt w:val=\"upperRoman\"/><w:footnote "
            "w:id=\"-1\"/></w:footnotePr>")})));
    const DocSettings& read = *result.document.settings;
    CHECK(read.defaultTabStop == fromTwips(708));
    CHECK(read.evenAndOddHeaders);
    CHECK(read.trackChanges);
    CHECK(read.footnotes.format == NumberFormat::UpperRoman);
    CHECK(keptIn(read.unknown) == Lines{"<w:background w:color=\"FF0000\"/>"});
    CHECK(linesOf(result.report) == Lines{"Preserved NotShown w:trackRevisions"}); // the part itself stays
    CHECK(*test::read(docx("<w:p/>")).document.settings == DocSettings{});
}
