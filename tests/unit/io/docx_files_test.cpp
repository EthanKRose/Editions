#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <string>

using namespace de;
using namespace de::test;

namespace {

ImportResult readFile(const std::string& name) {
    std::ifstream file(std::string(DE_FIXTURE_DIR "/docx/") + name, std::ios::binary);
    REQUIRE(file.is_open());
    return read(std::string(std::istreambuf_iterator<char>(file), {}));
}

} // namespace

TEST_CASE("docx: a file that LibreOffice wrote") {
    const ImportResult result = readFile("garden.docx");
    CHECK_FALSE(result.isPartial);
    CHECK(paragraphAt(result, 0).text == u"Garden notes");
    CHECK(paragraphAt(result, 0).props->style == "Heading1");
    CHECK(paragraphAt(result, 2).props->numbering.has_value());

    const Table& table = get<Table>(body(result.document), 5);
    CHECK(table.grid.size() == 3);
    CHECK(table.rows.at(0)->cells.at(0)->props->gridSpan == 2U);
    CHECK(table.rows.at(1)->cells.at(2)->props->verticalMerge == VerticalMerge::Continue);

    std::size_t pictures = 0;
    std::size_t sections = 0;
    for (const Block& block : body(result.document)) {
        const auto* const paragraph = std::get_if<Ref<Paragraph>>(&block);
        if (paragraph == nullptr)
            continue;
        if (const Ref<SectionProps>& section = (*paragraph)->mark.sectionBreak) {
            // The sections after the first have the header and footer of that one.
            CHECK(section->headerDefault.has_value() == (sections == 0));
            CHECK(section->footerDefault.has_value() == (sections == 0));
            ++sections;
        }
        for (const InlineObject& object : (*paragraph)->objects)
            if (const auto* const image = std::get_if<Ref<Image>>(&object)) {
                ++pictures;
                CHECK((*image)->altText == u"A dot");
                CHECK((*image)->blob.bytes().size() == 70);
            }
    }
    CHECK(pictures == 1);
    CHECK(sections == 2);
    std::size_t notes = 0;
    for (const Ref<Story>& story : *result.document.stories) {
        notes += story->kind == StoryKind::Footnote ? 1 : 0;
        if (story->kind == StoryKind::Footer) { // which has the number of the page
            const auto& objects = get<Paragraph>(story->blocks, 0).objects;
            REQUIRE(objects.size() == 1);
            CHECK(std::get<Ref<Field>>(objects[0])->spec.kind == FieldKind::Page);
        }
    }
    CHECK(notes == 1);
    // Nothing is approximated: what we do not show is kept.
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement mc:AlternateContent",
                                          "Preserved NotShown w:footnote", "Preserved NotShown w:cols",
                                          "Preserved NotShown w:type (2)"});
}

TEST_CASE("docx: a file that textutil of macOS wrote") {
    const ImportResult result = readFile("textedit.docx");
    CHECK(paragraphAt(result, 0).text == u"Garden notes");
    CHECK(paragraphAt(result, 1).text == u"The first bed holds beans, peas and a link.");
    CHECK(paragraphAt(result, 13).props->alignment == Alignment::End);
    CHECK(paragraphAt(result, 14).text == u"\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD");
    CHECK(result.report.items.empty());
}
