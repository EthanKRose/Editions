#include "core/style/default_document.h"
#include "io/docx/word_names.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;
using docx_law::canonical;

namespace {

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

const std::string reference =
    "<w:p><w:r><w:t>x</w:t></w:r><w:r><w:footnoteReference w:id=\"1\"/></w:r></w:p>";
std::string noteOf(const std::string& runs) {
    return "<w:footnote w:id=\"1\"><w:p>" + runs + "</w:p></w:footnote>";
}

} // namespace

TEST_CASE("docx writer: the number in a note keeps its look, and a new one has that of the style") {
    const std::string number =
        "<w:r><w:rPr><w:rStyle w:val=\"Mine\"/><w:color w:val=\"FF0000\"/></w:rPr><w:footnoteRef/></w:r>";
    const Document opened =
        read(docx(reference, {notes(noteOf(number + "<w:r><w:t>a</w:t></w:r>"))})).document;
    const Written written = write(opened);
    CHECK(has(partOf(written.file, "word/notes.xml"), number + "<w:r><w:t>a</w:t></w:r>"));
    CHECK(differenceOf(canonical(read(written.file).document), canonical(opened)) == "");

    // The style is known by its name: the ID is another one in each language of Word.
    Paragraph line = p({obj(NoteRef{{90}, false})});
    line.id = {1};
    Paragraph text = p(u"new");
    text.id = {2};
    Document document = withBody(defaultDocument(PageSize::Letter), blocks(line));
    document = withStory(document, {{90}, StoryKind::Footnote, blocks(text)});
    const auto numberIn = [](const Document& from) {
        const std::string xml = partOf(write(from).file, "word/footnotes.xml");
        const std::size_t end = xml.find("<w:footnoteRef/>");
        const std::size_t start = xml.rfind("<w:r>", end);
        return xml.substr(start, end - start);
    };
    CHECK(numberIn(document) == "<w:r><w:rPr><w:rStyle w:val=\"FootnoteReference\"/></w:rPr>");
    document.styles = ref(StyleSheet());
    CHECK(numberIn(document) == "<w:r><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr>");
}

TEST_CASE("docx writer: a note without a number in its text does not get one") {
    const Document opened = read(docx(reference, {notes(noteOf("<w:r><w:t>a</w:t></w:r>"))})).document;
    const Written written = write(opened);
    CHECK_FALSE(has(partOf(written.file, "word/notes.xml"), "w:footnoteRef/"));
    CHECK(differenceOf(canonical(read(written.file).document), canonical(opened)) == "");
}
