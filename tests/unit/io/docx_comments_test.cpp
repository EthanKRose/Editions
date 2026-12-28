#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

std::string comment(std::string_view id, std::string_view text, std::string_view paragraph = "",
                    std::string_view more = "") {
    return "<w:comment w:id=\"" + std::string(id) +
           "\" w:author=\"Ann\" w:initials=\"A\" w:date=\"2026-01-02T03:04:05Z\"" + std::string(more) +
           "><w:p xmlns:w14=\"http://schemas.microsoft.com/office/word/2010/wordml\" w14:paraId=\"" +
           std::string(paragraph) + "\"><w:r><w:annotationRef/></w:r><w:r><w:t>" + std::string(text) +
           "</w:t></w:r></w:p></w:comment>";
}
std::string start(std::string_view id) { return "<w:commentRangeStart w:id=\"" + std::string(id) + "\"/>"; }
std::string end(std::string_view id) { return "<w:commentRangeEnd w:id=\"" + std::string(id) + "\"/>"; }
std::string reference(std::string_view id) {
    return "<w:r><w:commentReference w:id=\"" + std::string(id) + "\"/></w:r>";
}
std::string text(std::string_view inside) { return "<w:r><w:t>" + std::string(inside) + "</w:t></w:r>"; }

} // namespace

TEST_CASE("docx: a comment has its text, its author and its range") {
    const ImportResult result = read(docx("<w:p>" + text("a") + start("4") + text("bc") + "</w:p><w:p>" +
                                              text("d") + end("4") + reference("4") + text("e") + "</w:p>",
                                          {comments(comment("4", "note", "0A"))}));
    REQUIRE(result.document.comments->all().size() == 1);
    const Comment& read = result.document.comments->all()[0];
    CHECK((read.author == u"Ann" && read.initials == u"A" && read.dateText == "2026-01-02T03:04:05Z"));
    CHECK((read.docxId == "4" && read.docxParagraphId == "0A" && !read.parent && !read.resolved));
    const Ref<Story> story = result.document.stories->find(read.story);
    CHECK(story->kind == StoryKind::Comment);
    CHECK(get<Paragraph>(story->blocks, 0).text == u"note");
    REQUIRE(result.document.anchors->size() == 1);
    const AnchorRecord range = result.document.anchors->at(0);
    CHECK(range.anchor.kind == AnchorKind::CommentRange);
    CHECK(range.payload->comment == read.id);
    CHECK(range.anchor.start == Position{paragraphAt(result, 0).id, 1});
    CHECK(range.anchor.end == Position{paragraphAt(result, 1).id, 1});
    CHECK(paragraphAt(result, 1).text == u"de");
    CHECK(linesOf(result.report) == Lines{"Preserved NotShown w:comment"});
}

TEST_CASE("docx: replies, whether a thread is done and the IDs come from the parts beside the comments") {
    const std::string all =
        comment("1", "root", "0A") + comment("2", "reply", "0B") + comment("3", "to the reply", "0C");
    const ImportResult result = read(
        docx("<w:p>" + start("1") + start("2") + text("a") + end("1") + reference("1") + end("2") +
                 reference("2") + reference("3") + "</w:p>",
             {comments(all),
              extended("<c:commentEx c:paraId=\"0A\" c:done=\"1\" x:a=\"1\"/><c:commentEx c:paraId=\"0B\" "
                       "c:paraIdParent=\"0A\" c:done=\"1\"/>"
                       "<c:commentEx c:paraId=\"0C\" c:paraIdParent=\"0B\"/>"),
              ids("<c:commentId c:paraId=\"0B\" c:durableId=\"77\"/>"),
              extensible("<c:commentExtensible c:durableId=\"77\" c:dateUtc=\"2026-01-02T01:04:05Z\"/>")}));
    const auto read = result.document.comments->all();
    REQUIRE(read.size() == 3);
    CHECK((read[0].resolved && !read[0].parent));
    CHECK(keptIn(read[0].unknown) == Lines{" w:date=2026-01-02T03:04:05Z", "w15:commentEx x:a=1"});
    CHECK(read[1].parent == read[0].id);
    CHECK_FALSE(read[1].resolved); // that is said of the whole thread
    CHECK(read[1].docxDurableId == "77");
    CHECK(read[1].dateText == "2026-01-02T01:04:05Z");
    CHECK(keptIn(read[1].unknown) == Lines{" w:date=2026-01-02T03:04:05Z"});
    CHECK(read[2].parent == read[0].id); // one level only
    CHECK(result.document.anchors->size() == 1);
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repaired w15:commentEx", "Preserved NotShown w:comment (3)"});
}

TEST_CASE("docx: replies in a circle are cut, and what names no comment is reported") {
    const ImportResult result =
        read(docx("<w:p>" + reference("1") + reference("2") + "</w:p>",
                  {comments(comment("1", "a", "0A") + comment("2", "b", "0B")),
                   extended("<c:commentEx c:paraId=\"0A\" c:paraIdParent=\"0B\"/><c:commentEx "
                            "c:paraId=\"0B\" c:paraIdParent=\"0A\"/>"
                            "<c:commentEx c:paraId=\"FF\"/>")}));
    std::size_t roots = 0;
    for (const Comment& each : result.document.comments->all())
        roots += each.parent ? 0 : 1;
    CHECK(roots == 1);
    CHECK(linesOf(result.report) == Lines{"Lost MissingTarget c:commentEx FF",
                                          "Approximated Repaired w15:commentEx",
                                          "Preserved NotShown w:comment (2)"});
}

TEST_CASE("docx: ranges without a comment go, and a comment without a range is at its reference") {
    const ImportResult result = read(docx(
        start("1") + "<w:p>" + text("a") + reference("1") + start("9") + end("9") + reference("9") + "</w:p>",
        {comments(comment("1", "x") + comment("2", "nowhere") + comment("1", "again") + "<x:other/>")}));
    REQUIRE(result.document.anchors->size() == 1);
    const Anchor range = result.document.anchors->at(0).anchor;
    CHECK((range.start.offset == 0 && range.end.offset == 1)); // to its reference, where its end is missing
    CHECK(paragraphAt(result, 0).text == u"a");
    CHECK(result.document.comments->all().size() == 2);
    CHECK(linesOf(result.report) == Lines{"Lost UnknownElement x:other", "Approximated Repeated w:comment 1",
                                          "Approximated MissingTarget w:commentRangeStart 9",
                                          "Approximated MissingTarget w:commentRangeEnd 9",
                                          "Approximated MissingTarget w:commentReference 9",
                                          "Preserved NotShown w:comment (2)"});

    const ImportResult lone =
        read(docx("<w:p>" + text("ab") + reference("1") + "</w:p>", {comments(comment("1", "x"))}));
    CHECK(lone.document.anchors->at(0).anchor.start == Position{paragraphAt(lone, 0).id, 2});
    CHECK(lone.document.anchors->at(0).anchor.end == lone.document.anchors->at(0).anchor.start);
}

TEST_CASE("docx: a comment that is mentioned in front of its range is at the start of that") {
    const ImportResult result =
        read(docx("<w:p>" + reference("1") + text("a") + start("1") + text("b") + "</w:p>",
                  {comments(comment("1", "x"))}));
    const Anchor range = result.document.anchors->at(0).anchor;
    CHECK((range.start.offset == 1 && range.end.offset == 1));
}

TEST_CASE("docx: with a damaged part of comments the ranges are kept as they are") {
    DocxPart damaged = comments("");
    damaged.content = "<broken";
    const ImportResult result =
        read(docx("<w:p>" + start("1") + text("a") + end("1") + reference("1") + "</w:p>", {damaged}));
    CHECK(result.isPartial);
    CHECK(result.document.anchors->at(0).anchor.kind == AnchorKind::OpaqueRange);
    CHECK(opaqueAt(paragraphAt(result, 0), 0).xml == "<w:commentReference w:id=\"1\"/>");
}
