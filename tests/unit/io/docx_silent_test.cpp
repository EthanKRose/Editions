#include "support/docx.h"
#include "support/kept.h"
#include "support/rich_docx.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Where the tag of each element of a part ends: at the > or, of an empty one, at the />.
std::vector<std::size_t> endsOfTags(std::string_view xml) {
    std::vector<std::size_t> ends;
    for (std::size_t at = xml.find('<'); at != std::string_view::npos; at = xml.find('<', at + 1)) {
        if (xml[at + 1] == '/')
            continue;
        const std::size_t end = xml.find('>', at);
        ends.push_back(xml[end - 1] == '/' ? end - 1 : end);
    }
    return ends;
}

std::string nameAt(std::string_view xml, std::size_t end) {
    const std::size_t start = xml.rfind('<', end);
    return std::string(xml.substr(start, end - start));
}

// Whether the tag is in the w:rPr of a run that has only code of a field, or the mark of a note or comment.
// Such a run shows nothing, so its look is the one thing that is left out without a word (SPEC 8.2).
bool isLookOfNothing(std::string_view xml, std::size_t end) {
    const std::size_t start = xml.rfind("<w:r>", end);
    const std::size_t lookEnd = start == std::string_view::npos ? start : xml.find("</w:rPr>", start);
    if (lookEnd == std::string_view::npos || lookEnd < end || !xml.substr(start).starts_with("<w:r><w:rPr"))
        return false;
    const std::string_view inside = xml.substr(lookEnd + std::string_view("</w:rPr>").size());
    return std::ranges::any_of(std::array<std::string_view, 5>{"<w:fldChar", "<w:instrText",
                                                               "<w:commentReference", "<w:annotationRef",
                                                               "<w:footnoteRef/"},
                               [&](std::string_view name) { return inside.starts_with(name); });
}

// Whether the result has the word "probe" in something that is kept, or in the report.
bool isFound(const ImportResult& result) {
    std::string all = KeptText::of(result.document);
    for (const std::string& line : linesOf(result.report))
        all += line + '\n';
    return all.find("probe") != std::string::npos;
}

} // namespace

TEST_CASE("docx: a file with all that the importer knows opens without a loss") {
    const ImportResult result = read(zipOf(richDocx()));
    CHECK_FALSE(result.report.hasLoss());
    CHECK_FALSE(isFound(result));
}

// Not in settings: that part is kept as it is.
TEST_CASE("docx: an unknown element or attribute is kept or reported, wherever it is") {
    const std::vector<RawEntry> entries = richDocx();
    std::size_t places = 0;
    for (const std::string_view name :
         {"word/document.xml", "word/styles.xml", "word/numbering.xml", "word/h1.xml", "word/f1.xml",
          "word/notes.xml", "word/comments.xml", "word/commentsExtended.xml", "word/commentsIds.xml",
          "word/commentsExtensible.xml"}) {
        std::vector<RawEntry> changed = entries;
        std::string& part = entryNamed(changed, name).packed;
        const std::string xml = part;
        for (const std::size_t end : endsOfTags(xml)) {
            if (isLookOfNothing(xml, end))
                continue;
            CAPTURE(name, nameAt(xml, end));
            part = xml.substr(0, end) + " x:probe=\"1\"" + xml.substr(end);
            CHECK(isFound(read(zipOf(changed))));
            const bool isEmpty = xml[end] == '/';
            const std::size_t space = nameAt(xml, end).find(' ');
            const std::string tag =
                nameAt(xml, end).substr(1, space == std::string::npos ? space : space - 1);
            part = isEmpty ? xml.substr(0, end) + "><x:probe/></" + tag + xml.substr(end + 1)
                           : xml.substr(0, end + 1) + "<x:probe/>" + xml.substr(end + 1);
            CHECK(isFound(read(zipOf(changed))));
            ++places;
        }
    }
    CHECK(places > 200);
}
