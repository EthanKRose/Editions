#include "core/derived/list_labels.h"
#include "support/rtf.h"

#include <string>
#include <vector>

using namespace de;
using namespace de::test;

// What other programs write, see tests/fixtures/rtf/README.md.

namespace {

std::u16string labelsOf(const Document& document) {
    std::u16string result;
    for (const ListLabel& each : computeListLabels(document))
        result += each.text + u" ";
    return result;
}

} // namespace

TEST_CASE("rtf files: TextEdit") {
    const ImportResult read = readRtf(rtfFixture("textedit.rtf"));
    CHECK(shown(read.document) == "Title here\nPlain bold italic under red caf\u00E9 \u4E2D\u6587 \U0001F600 "
                                  "link\none\ntwo\ninner\nfirst\nsecond\ncentre\na|b|/wide|/end\n");
    CHECK(read.report.items.empty());
    CHECK(labelsOf(read.document) == u"\u2022 \u2022 \u25E6 1 2 ");
    const RunProps title = lookAt(read.document, 0, 0);
    CHECK((title.fontAscii == u"Times" && title.bold == true && title.size == fromPoints(24)));
    CHECK(lookAt(read.document, 1, 6).bold == true);
    CHECK(lookAt(read.document, 1, 25).fontAscii == u"Georgia");
    CHECK(paragraphAt(read.document, 1)->runs.back().link->url == u"https://example.org/a?b=1&c=2");
    CHECK(lookOf(read.document, 4).indentStart == fromPoints(72));
    CHECK(lookOf(read.document, 7).alignment == Alignment::Center);
    CHECK(tableAt(read.document, 8)->rows[1]->cells[0]->props->gridSpan == 2U);
}

TEST_CASE("rtf files: LibreOffice") {
    const ImportResult read = readRtf(rtfFixture("libreoffice.rtf"));
    CHECK(shown(read.document) == shown(readRtf(rtfFixture("textedit.rtf")).document));
    CHECK(read.report.items.empty());
    CHECK(labelsOf(read.document) == u"\u2022 \u2022 \u2022 1. 2. ");
    CHECK(paragraphAt(read.document, 0)->props->style == "Heading1");
    // From the style that the one of the heading is based on, which the text does not repeat.
    CHECK(lookAt(read.document, 0, 0).fontAscii == u"Liberation Sans");
    CHECK(lookOf(read.document, 0).keepWithNext == true);

    const ImportResult garden = readRtf(rtfFixture("garden.rtf"));
    CHECK(shown(garden.document).starts_with("Garden notes\nThe first bed."));
    CHECK(told(garden.report) == std::vector<std::string>{"headers and footers", "drawings", "notes",
                                                          "bookmarks", "columns", "page setup of sections"});
    const Document& document = garden.document;
    const auto last = document.stories->body()->blocks.size() - 1;
    CHECK(paragraphAt(document, last)->objects.size() == 1);
    CHECK(std::get<Ref<Image>>(paragraphAt(document, last)->objects[0])->pixelWidth > 0);
}
