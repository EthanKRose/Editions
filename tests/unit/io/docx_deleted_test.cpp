#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "support/docx.h"
#include "support/docx_out.h"
#include "support/kept.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

// What a person has deleted is not in the file that is saved then (SPEC 6.1).

namespace {

std::string run(std::string_view inside) { return "<w:r>" + std::string(inside) + "</w:r>"; }
std::string words(std::string_view text) { return run("<w:t>" + std::string(text) + "</w:t>"); }
std::string marked(const std::string& id, std::string_view inside) {
    return "<w:commentRangeStart w:id=\"" + id + "\"/>" + std::string(inside) + "<w:commentRangeEnd w:id=\"" +
           id + "\"/>" + run("<w:commentReference w:id=\"" + id + "\"/>");
}
std::string comment(const std::string& id, const std::string& author, const std::string& text) {
    return "<w:comment w:id=\"" + id + "\" w:author=\"" + author + "\"><w:p w14:paraId=\"0000000" + id +
           "\">" + words(text) + "</w:p></w:comment>";
}
std::string person(const std::string& name) {
    return "<c:person c:author=\"" + name + "\"><c:presenceInfo c:providerId=\"AD\" c:userId=\"" + name +
           "@example.org\"/></c:person>";
}

// Ann's comment 1 with Bo's reply 2 on "secret", and Cy's comment 3 on "other".
std::vector<DocxPart> threads() {
    return {
        comments(comment("1", "Ann", "root words") + comment("2", "Bo", "reply words") +
                 comment("3", "Cy", "third words")),
        extended("<c:commentEx c:paraId=\"00000001\"/><c:commentEx c:paraId=\"00000002\" "
                 "c:paraIdParent=\"00000001\"/><c:commentEx c:paraId=\"00000003\"/>"),
        ids("<c:commentId c:paraId=\"00000001\" c:durableId=\"2C9A0001\"/><c:commentId "
            "c:paraId=\"00000003\" c:durableId=\"2C9A0003\"/>"),
        extensible("<c:commentExtensible c:durableId=\"2C9A0001\" c:dateUtc=\"2026-01-02T01:04:05Z\"/>"
                   "<c:commentExtensible c:durableId=\"2C9A0003\" c:dateUtc=\"2026-01-02T01:04:05Z\"/>"),
        companion("people", "2011", "people", "2012/wordml", person("Ann") + person("Bo") + person("Cy"))};
}
std::string twoComments() {
    return "<w:p>" + words("a ") + marked("1", words("secret")) + words(" b ") + marked("3", words("other")) +
           "</w:p>";
}

void remove(Editor& editor, std::u16string_view text) {
    const auto& line = get<Paragraph>(body(editor.document()), 0);
    const std::size_t at = line.text.find(text);
    REQUIRE(at != line.text.npos);
    const auto from = static_cast<std::uint32_t>(at);
    REQUIRE(editor
                .run(insertText(
                    editor.context(), u"",
                    TextRange{{line.id, from}, {line.id, from + static_cast<std::uint32_t>(text.size())}}))
                .ok());
}

// The parts, also those with relationships, that have this text.
Lines partsWith(std::string_view file, std::string_view text) {
    const OpcPackage package = packageOf(file);
    Lines result;
    for (const auto& [key, part] : package.parts())
        if (partOf(package, key).find(text) != std::string::npos)
            result.push_back(key);
    return result;
}

} // namespace

TEST_CASE("docx writer: a comment goes from all parts with its text, and with its replies") {
    Editor editor(read(docx(twoComments(), threads())).document);
    remove(editor, u"secret");
    const Written written = write(editor.document());
    CHECK(verified(editor.document(), written.file) == "");
    CHECK(written.report.items.empty()); // it is what was asked for
    for (const std::string_view gone :
         {"root words", "reply words", "Ann", "Bo", "00000001", "00000002", "2C9A0001"}) {
        CAPTURE(gone);
        CHECK(partsWith(written.file, gone) == Lines{});
    }
    CHECK(partsWith(written.file, "third words") == Lines{"word/comments.xml"});
    CHECK(partsWith(written.file, "\"Cy\"") == Lines{"word/comments.xml", "word/people.xml"});
    CHECK(partsWith(written.file, "2C9A0003") ==
          Lines{"word/commentsextensible.xml", "word/commentsids.xml"});

    REQUIRE(editor.undo());
    CHECK(partsWith(write(editor.document()).file, "root words") == Lines{"word/comments.xml"});
}

TEST_CASE("docx writer: a comment stays when its text is only marked as deleted") {
    Editor editor(read(docx(twoComments(), threads())).document);
    editor.setTracking(true);
    remove(editor, u"secret");
    const Written written = write(editor.document());
    CHECK(partsWith(written.file, "root words") == Lines{"word/comments.xml"});
    CHECK(partsWith(written.file, "Bo") == Lines{"word/comments.xml", "word/people.xml"});
    CHECK(verified(editor.document(), written.file) == "");
}

TEST_CASE("docx writer: a person stays whom something else names") {
    const std::string change = "<w:ins w:id=\"9\" w:author=\"Ann\">" + words("new") + "</w:ins>";
    const std::string box = run("<w:pict><w:txbxContent><w:p><w:ins w:id=\"8\" w:author=\"Bo\">" +
                                words("in") + "</w:ins></w:p></w:txbxContent></w:pict>");
    Editor editor(read(docx(twoComments() + "<w:p>" + change + box + "</w:p>", threads())).document);
    remove(editor, u"secret");
    const Written written = write(editor.document());
    CHECK(partsWith(written.file, "root words") == Lines{});
    CHECK(partsWith(written.file, "Ann@example.org") == Lines{"word/people.xml"});
    CHECK(partsWith(written.file, "Bo@example.org") == Lines{"word/people.xml"});
}

TEST_CASE("docx writer: a comment that never had a place stays") {
    Editor editor(read(docx("<w:p>" + words("text") + "</w:p>", threads())).document);
    remove(editor, u"text");
    const Written written = write(editor.document());
    CHECK(partsWith(written.file, "root words") == Lines{"word/comments.xml"});
    CHECK(verified(editor.document(), written.file) == "");
    // Also when that file is opened and saved.
    CHECK(partsWith(write(read(written.file).document).file, "reply words") == Lines{"word/comments.xml"});
}

TEST_CASE("docx writer: a comment on a text box goes with the box") {
    const std::string box =
        run("<w:pict><w:txbxContent><w:p>" + marked("1", words("in")) + "</w:p></w:txbxContent></w:pict>");
    Editor editor(read(docx("<w:p>" + words("x") + box + words("y") + "</w:p>", threads())).document);
    CHECK(partsWith(write(editor.document()).file, "root words") == Lines{"word/comments.xml"});
    remove(editor, u"x\uFFFCy");
    CHECK(partsWith(write(editor.document()).file, "root words") == Lines{});
}

TEST_CASE("docx writer: notes go with their numbers, and what is only in them") {
    const std::string box =
        run("<w:pict><w:txbxContent><w:p>" + marked("1", words("in")) + "</w:p></w:txbxContent></w:pict>");
    const auto note = [](const std::string& kind, const std::string& id, const std::string& inside) {
        return "<w:" + kind + " w:id=\"" + id + "\"><w:p>" + inside + "</w:p></w:" + kind + ">";
    };
    const std::string line = "<w:p>" + words("a") + run("<w:footnoteReference w:id=\"2\"/>") + words("b") +
                             run("<w:endnoteReference w:id=\"2\"/>") + words("c") +
                             run("<w:endnoteReference w:id=\"3\"/>") + "</w:p>";
    std::vector<DocxPart> parts = threads();
    parts.push_back(notes(note("footnote", "2", words("foot words") + box)));
    parts.push_back(wordPart(
        "endnotes", "endnotes",
        rootOf("endnotes",
               "<w:endnote w:type=\"separator\" w:id=\"-1\"><w:p/></w:endnote>" +
                   note("endnote", "2",
                        words("end words") +
                            run("<w:drawing><wp:inline><a:blip r:embed=\"p\"/></wp:inline></w:drawing>")) +
                   note("endnote", "3", words("more end")) + note("endnote", "4", words("of nobody")))));
    std::vector<RawEntry> entries = entriesOf(rootOf("document", "<w:body>" + line + "</w:body>"), parts);
    entries.push_back(
        {"word/_rels/endnotes.xml.rels", relationshipsPart({relationshipTo("p", "image", "media/p.png")})});
    entries.push_back({"word/media/p.png", pngFile()});
    Editor editor(read(zipOf(entries)).document);
    const Written before = write(editor.document());
    CHECK(partOf(before.file, "word/endnotes.xml") == partOf(zipOf(entries), "word/endnotes.xml"));
    CHECK(partsWith(before.file, "root words") == Lines{"word/comments.xml"});

    remove(editor, u"a\uFFFCb\uFFFC");
    const Written written = write(editor.document());
    CHECK(verified(editor.document(), written.file) == "");
    for (const std::string_view gone : {"foot words", "end words", "root words", "media/p.png"}) {
        CAPTURE(gone);
        CHECK(partsWith(written.file, gone) == Lines{});
    }
    for (const std::string_view kept : {"more end", "of nobody", "w:type=\"separator\""}) {
        CAPTURE(kept);
        CHECK(partsWith(written.file, kept) == Lines{"word/endnotes.xml"});
    }
}

TEST_CASE("docx writer: a comment on the text of a comment stays, and goes with it") {
    std::vector<DocxPart> parts = threads();
    parts.front() = comments(
        "<w:comment w:id=\"1\" w:author=\"Ann\"><w:p>" + marked("2", words("root words")) +
        "</w:p></w:comment><w:comment w:id=\"2\" w:author=\"Bo\"><w:p>" + marked("3", words("inner words")) +
        "</w:p></w:comment>" + comment("3", "Cy", "third words"));
    parts.resize(1);
    Editor editor(
        read(docx("<w:p>" + words("a ") + marked("1", words("secret")) + "</w:p>", parts)).document);
    const Written before = write(editor.document());
    CHECK(verified(editor.document(), before.file) == "");
    for (const std::string_view kept : {"root words", "inner words", "third words"}) {
        CAPTURE(kept);
        CHECK(partsWith(before.file, kept) == Lines{"word/comments.xml"});
    }
    remove(editor, u"secret");
    const Written written = write(editor.document());
    CHECK(verified(editor.document(), written.file) == "");
    CHECK(partsWith(written.file, "words") == Lines{});
}
