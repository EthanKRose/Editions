#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

std::string note(std::string_view id, std::string_view text) {
    return "<w:footnote w:id=\"" + std::string(id) + "\"><w:p><w:r><w:footnoteRef/><w:t>" +
           std::string(text) + "</w:t></w:r></w:p></w:footnote>";
}
std::string reference(std::string_view id, std::string_view more = "") {
    return "<w:p><w:r><w:footnoteReference w:id=\"" + std::string(id) + "\"" + std::string(more) +
           "/></w:r></w:p>";
}
const NoteRef& noteAt(const ImportResult& result, std::size_t block) {
    return *std::get<Ref<NoteRef>>(paragraphAt(result, block).objects.at(0));
}
const Story& storyOf(const ImportResult& result, const NoteRef& note) {
    return *result.document.stories->find(note.story);
}
std::u16string textOf(const Story& story) { return get<Paragraph>(story.blocks, 0).text; }

} // namespace

TEST_CASE("docx: footnotes are stories, and separators stay in their part") {
    const std::string separator =
        "<w:footnote w:type=\"separator\" w:id=\"-1\"><w:p><w:r><w:separator/></w:r></w:p></w:footnote>";
    const ImportResult result = read(docx(reference("5") + reference("2", " w:customMarkFollows=\"1\""),
                                          {notes(separator + note("2", "two") + note("5", "five"))}));
    const Story& five = storyOf(result, noteAt(result, 0));
    CHECK(five.kind == StoryKind::Footnote);
    CHECK(five.docxId == "5");
    CHECK(textOf(five) == u"five"); // without the mark in front of it
    CHECK_FALSE(noteAt(result, 0).customMark);
    CHECK(textOf(storyOf(result, noteAt(result, 1))) == u"two");
    CHECK(noteAt(result, 1).customMark);
    CHECK(result.document.stories->all().size() == 3);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: a separator that is no line is kept, and told") {
    const auto told = [](const std::string& type, const std::string& inside) {
        const std::string part = "<w:footnote w:type=\"" + type + "\" w:id=\"-1\"><w:p>" + inside +
                                 "</w:p></w:footnote>" + note("1", "one");
        return linesOf(read(docx(reference("1"), {notes(part)})).report);
    };
    const std::string layout = "<w:pPr><w:spacing w:after=\"0\"/></w:pPr>";
    CHECK(told("separator", layout + "<w:r><w:rPr><w:b/></w:rPr><w:separator/></w:r>").empty());
    CHECK(told("continuationSeparator", "<w:r><w:continuationSeparator/></w:r>").empty());
    CHECK(told("separator", "").empty());
    CHECK(told("continuationNotice", "").empty());
    CHECK(told("separator", "<w:r><w:t>* * *</w:t></w:r>") == Lines{"Preserved NotShown w:separator"});
    CHECK(told("continuationNotice", "<w:r><w:t>goes on</w:t></w:r>") ==
          Lines{"Preserved NotShown w:separator"});
}

TEST_CASE("docx: references and notes that do not belong together") {
    const ImportResult result =
        read(docx(reference("7") + reference("1") + reference("1"),
                  {notes(note("1", "one") + note("1", "again") + note("3", "nobody") + "<x:other/>")}));
    CHECK(textOf(storyOf(result, noteAt(result, 0))).empty());
    CHECK(textOf(storyOf(result, noteAt(result, 1))) == u"one");
    CHECK(noteAt(result, 1).story == noteAt(result, 2).story);
    CHECK(linesOf(result.report) == Lines{"Approximated Repeated w:footnote 1", "Lost UnknownElement x:other",
                                          "Approximated MissingTarget w:footnoteReference 7",
                                          "Lost UnknownElement w:footnote 3"});
    // Without any notes the same, and with damaged ones the reference is kept.
    CHECK(textOf(storyOf(read(docx(reference("1"))), noteAt(read(docx(reference("1"))), 0))).empty());
    DocxPart damaged = notes("");
    damaged.content = "<broken";
    const ImportResult partial = read(docx(reference("1"), {damaged}));
    CHECK(partial.isPartial);
    CHECK(opaqueAt(paragraphAt(partial, 0), 0).label == u"Footnote");
}

TEST_CASE("docx: a mark of a note that is not at its start, and notes in notes, are kept") {
    const std::string inside = "<w:footnote w:id=\"1\"><w:p><w:r><w:t>a</w:t><w:footnoteRef/>"
                               "<w:footnoteReference w:id=\"1\"/></w:r></w:p></w:footnote>";
    const ImportResult result = read(docx(reference("1"), {notes(inside)}));
    CHECK(textOf(storyOf(result, noteAt(result, 0))) == u"a\uFFFC\uFFFC");
    CHECK(linesOf(result.report) ==
          Lines{"Preserved UnknownElement w:footnoteRef", "Preserved UnknownElement w:footnoteReference"});
}
