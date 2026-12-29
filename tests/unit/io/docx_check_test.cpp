#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "support/docx.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

// The check of a written file before it takes the place of the old one (SPEC 8.7): it finds what is missing,
// and it does not refuse a good file, which would keep a person from saving.

namespace {

std::string run(std::string_view inside) { return "<w:r>" + std::string(inside) + "</w:r>"; }
std::string words(std::string_view text) { return run("<w:t>" + std::string(text) + "</w:t>"); }
std::string line(std::string_view inside) { return "<w:p>" + std::string(inside) + "</w:p>"; }
std::string marked(const std::string& id, std::string_view inside) {
    return "<w:commentRangeStart w:id=\"" + id + "\"/>" + std::string(inside) + "<w:commentRangeEnd w:id=\"" +
           id + "\"/>" + run("<w:commentReference w:id=\"" + id + "\"/>");
}
std::string comment(const std::string& id, const std::string& text) {
    return "<w:comment w:id=\"" + id + "\" w:author=\"Ann\">" + line(words(text)) + "</w:comment>";
}
DocxPart endnotes(std::string_view inside) {
    return wordPart("endnotes", "endnotes", rootOf("endnotes", inside));
}

// The file with other text in one of its parts.
std::string withPart(std::string_view file, std::string_view name, std::string_view xml) {
    OpcPackage package = packageOf(file);
    const std::string type = package.find(name)->contentType;
    const auto bytes = bytesOf(xml);
    REQUIRE(package.setPart(name, type, {bytes.begin(), bytes.end()}).ok());
    MemorySink sink;
    REQUIRE(package.write(sink).ok());
    std::string result;
    for (const std::byte each : sink.bytes())
        result += static_cast<char>(each);
    return result;
}

// Without the first piece of the part that goes from `start` to the end of `end`.
std::string without(std::string_view file, std::string_view name, std::string_view start,
                    std::string_view end) {
    std::string xml = partOf(file, name);
    const std::size_t from = xml.find(start);
    REQUIRE(from != std::string::npos);
    const std::size_t to = xml.find(end, from);
    REQUIRE(to != std::string::npos);
    xml.erase(from, to + end.size() - from);
    return withPart(file, name, xml);
}

void replaceText(Editor& editor, std::u16string_view old, std::u16string_view now) {
    const auto& paragraph = get<Paragraph>(body(editor.document()), 0);
    const std::size_t at = paragraph.text.find(old);
    REQUIRE(at != paragraph.text.npos);
    const auto from = static_cast<std::uint32_t>(at);
    const auto to = static_cast<std::uint32_t>(at + old.size());
    REQUIRE(editor.run(insertText(editor.context(), now, TextRange{{paragraph.id, from}, {paragraph.id, to}}))
                .ok());
}

} // namespace

TEST_CASE("docx: the check before a save finds each thing that is missing") {
    const std::string content =
        line(words("a") + run("<w:pict><x:y/></w:pict>") + words("b") +
             run("<w:drawing><wp:inline><wp:extent cx=\"9525\" cy=\"9525\"/><wp:docPr id=\"1\" name=\"p\"/>"
                 "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
                 "<pic:pic><pic:blipFill><a:blip r:embed=\"p\"/></pic:blipFill></pic:pic></a:graphicData>"
                 "</a:graphic></wp:inline></w:drawing>") +
             words("c") + run("<w:endnoteReference w:id=\"2\"/>") + words("d") +
             run("<w:footnoteReference w:id=\"2\"/>") + marked("1", words("e"))) +
        "<w:p/>" + line(words("f")) + "<w:tbl><w:tr><w:tc><w:p/><w:p/></w:tc></w:tr></w:tbl>" +
        line(words("g"));
    const Document document =
        read(docx(content, {media("p", pngFile()), comments(comment("1", "said")),
                            notes("<w:footnote w:id=\"2\">" + line(words("foot")) + "</w:footnote>"),
                            endnotes("<w:endnote w:id=\"2\">" + line(words("end")) + "</w:endnote>")}))
            .document;
    const std::string file = write(document).file;
    REQUIRE(verified(document, file) == "");

    struct Piece {
        std::string_view part, start, end;
    };
    constexpr std::string_view main = "word/document.xml";
    const std::vector<Piece> pieces{{main, "<w:pict", "</w:pict>"},
                                    {main, "<w:drawing", "</w:drawing>"},
                                    {main, "<w:endnoteReference", "/>"},
                                    {main, "<w:footnoteReference", "/>"},
                                    {main, "<w:commentReference", "/>"},
                                    {main, "<w:commentRangeStart", "<w:commentReference w:id=\"1\"/></w:r>"},
                                    {main, "<w:p/>", "/>"},
                                    {main, "<w:p/><w:p/>", "/>"}, // of two in a cell
                                    {"word/endnotes.xml", "<w:endnote ", "</w:endnote>"},
                                    {"word/notes.xml", "<w:footnote w:id=\"2\"", "</w:footnote>"},
                                    {"word/comments.xml", "<w:comment ", "</w:comment>"}};
    for (const Piece& each : pieces) {
        CAPTURE(each.start);
        CHECK(verified(document, without(file, each.part, each.start, each.end)) != "");
    }
}

TEST_CASE("docx: the check lets pass what already led nowhere in the file") {
    const Document document =
        read(docx(line(words("a") + run("<w:endnoteReference w:id=\"7\"/>") +
                       run("<w:pict>" + run("<w:commentReference w:id=\"8\"/>") + "</w:pict>") +
                       marked("9", words("b"))),
                  {endnotes("<w:endnote w:id=\"2\">" + line(words("end")) + "</w:endnote>")}))
            .document;
    CHECK(verified(document, write(document).file) == "");
}

TEST_CASE("docx: a file can be saved once a field has lost what kept it from being one") {
    const auto field = [](const std::string& result, const std::string& code = "SEQ Figure") {
        return line(words("Figure ") + "<w:fldSimple w:instr=\" " + code + " \">" + result +
                    "</w:fldSimple>" + words(": A cat"));
    };
    const std::string change = " w:id=\"5\" w:author=\"Ann\">";
    const std::vector<DocxPart> parts{
        comments(comment("1", "said")),
        notes("<w:footnote w:id=\"2\">" + line(words("foot")) + "</w:footnote>")};
    SECTION("a tracked change") {
        Editor editor(read(docx(field("<w:del" + change + run("<w:delText>1</w:delText>") + "</w:del><w:ins" +
                                      change + words("2") + "</w:ins>")))
                          .document);
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
        editor.setTracking(false);
        replaceText(editor, u"12", u"3");
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
    }
    SECTION("a comment") {
        Editor editor(read(docx(field(marked("1", words("1")) + words("2")), parts)).document);
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
        replaceText(editor, u"1", u"3");
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
    }
    SECTION("a note") {
        Editor editor(
            read(docx(field(words("2") + run("<w:footnoteReference w:id=\"2\"/>")), parts)).document);
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
        replaceText(editor, u"2\uFFFC", u"3");
        CHECK(verified(editor.document(), write(editor.document()).file) == "");
    }
    SECTION("a link, the text of which counts") {
        Editor editor(
            read(docx(field(marked("1", words("1")) + words("2"), "HYPERLINK \\l here"), parts)).document);
        replaceText(editor, u"1", u"3");
        const std::string file = write(editor.document()).file;
        CHECK(verified(editor.document(), file) == "");
        std::string xml = partOf(file, "word/document.xml");
        const std::size_t at = xml.find("2</w:t>");
        REQUIRE(at != std::string::npos);
        xml.replace(at, 1, "4");
        CHECK(verified(editor.document(), withPart(file, "word/document.xml", xml)) != "");
    }
}

TEST_CASE("docx: a file with things in wrong places can be saved") {
    SECTION("properties of a paragraph in a run, which stay there and give it no look") {
        const Document document =
            read(docx(line(words("a") + run("<w:pPr><w:keepNext/></w:pPr><w:t>b</w:t>")) +
                      line(run("<w:pPr><w:keepNext/></w:pPr><w:t>c</w:t>"))))
                .document;
        const std::string file = write(document).file;
        CHECK(verified(document, file) == "");
        const Document again = read(file).document;
        for (std::size_t i = 0; i < 2; ++i)
            CHECK_FALSE(get<Paragraph>(body(again), i).props->keepWithNext);
    }
    SECTION("a field in an element that cannot be used, the result of which is text then") {
        const Document document =
            read(docx(line(words("a") +
                           "<w:fldSimple xmlns:w14=\"urn:other\" w:instr=\"PAGE\"><w:fldData>AA"
                           "</w:fldData>" +
                           words("3") + "</w:fldSimple>")))
                .document;
        CHECK(verified(document, write(document).file) == "");
    }
}
