#include "core/style/default_document.h"
#include "io/base/unicode.h"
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

TEST_CASE("docx writer: the addresses of files are written as Word does") {
    // The one in the document, and the one in the file.
    const std::vector<std::pair<std::u16string, std::string>> cases{
        {u"\\\\server\\share\\My File.docx", "file:///\\\\server\\share\\My%20File.docx"},
        {u"C:\\x\\50% \u00E9.docx", "file:///C:\\x\\50%25%20\xC3\xA9.docx"},
        {u"d:/x", "file:///d:/x"},
        {u"file:///\\\\server\\My%20File.docx", "file:///\\\\server\\My%20File.docx"},
        {u"docs\\a b.docx", "docs\\a%20b.docx"},
        {u"https://e.org/a b?q={x}", "https://e.org/a%20b?q=%7Bx%7D"}};
    for (const auto& [url, target] : cases) {
        CAPTURE(target);
        Paragraph line = p(u"x");
        line.id = {1};
        line.runs.front().link = ref(Link{url, {}, {}});
        const Document document = withBody(defaultDocument(PageSize::Letter), blocks(line));
        const Written written = write(document);
        const OpcPackage package = packageOf(written.file);
        std::string found;
        for (const Relationship& each : package.relationships("word/document.xml"))
            if (each.external)
                found = each.target;
        CHECK(found == target);
        const Document again = read(written.file).document;
        CHECK(differenceOf(canonical(again), canonical(document)) == "");
        CHECK(write(again).file == written.file);
    }
}

TEST_CASE("docx writer: links that are more than a file may have relationships are fields") {
    const std::size_t count = Limits().relationships + 100;
    std::vector<Block> list;
    for (std::size_t i = 0; i < count; ++i) {
        Paragraph line = p(u"x");
        line.id = {i + 1};
        Link link{u"https://e.org/" + toUtf16(std::to_string(i)), {}, {}};
        if (i + 1 == count) {
            link = {u"\\\\server\\a \"b\".docx", u"place", u"a \"tip\""};
            link.unknown.attributes = {{"", "w:tgtFrame", "_blank", std::string(wordUri)},
                                       {"", "w:history", "1", std::string(wordUri)}};
        }
        line.runs.front().link = ref(std::move(link));
        list.push_back(ref(std::move(line)));
    }
    const Document document = withBody(defaultDocument(PageSize::Letter), BlockList(list));
    const Written written = write(document);
    CHECK(linesOf(written.report) == Lines{"Lost UnknownElement w:hyperlink w:history"});
    CHECK(verified(document, written.file) == "");
    const Document again = read(written.file).document;
    std::size_t same = 0;
    for (std::size_t i = 0; i + 1 < count; ++i)
        same += get<Paragraph>(body(again), i).runs.front().link->url ==
                        get<Paragraph>(body(document), i).runs.front().link->url
                    ? 1
                    : 0;
    CHECK(same == count - 1);
    const Link& last = *get<Paragraph>(body(again), count - 1).runs.front().link;
    CHECK(last.url == u"\\\\server\\a \"b\".docx");
    CHECK(last.anchor == u"place");
    CHECK(last.tooltip == u"a \"tip\"");
    CHECK(last.unknown.attributes ==
          std::vector<UnknownAttribute>{{"", "w:tgtFrame", "_blank", std::string(wordUri)}});
}

TEST_CASE("docx writer: the margins of a page have all that the format requires") {
    CHECK(has(partOf(write(defaultDocument(PageSize::Letter)).file, "word/document.xml"),
              "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"1440\" w:header=\"720\" "
              "w:footer=\"720\" w:gutter=\"0\"/>"));
    const auto saved = [](const std::string& margins) {
        const Document opened = read(docx("<w:p/><w:sectPr>" + margins + "</w:sectPr>")).document;
        return partOf(write(opened).file, "word/document.xml");
    };
    // What the layout takes where a file says nothing.
    CHECK(has(saved("<w:pgMar w:left=\"200\"/>"),
              "<w:pgMar w:top=\"1440\" w:right=\"1440\" w:bottom=\"1440\" w:left=\"200\" w:header=\"720\" "
              "w:footer=\"720\" w:gutter=\"0\"/>"));
    CHECK_FALSE(has(saved("<w:type w:val=\"nextPage\"/>"), "w:pgMar"));
}
