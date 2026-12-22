#include "core/model/document.h"

#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

using namespace de;
using namespace de::test;

TEST_CASE("the builders number blocks in reading order, the body first") {
    const Document d = doc(p(u"a"), story(StoryKind::Footnote, p(u"n")),
                           table(row(cell(p(u"b")), cell(p(u"c")))), wrapper(p()));
    CHECK(get<Paragraph>(body(d), 0).id == BlockId{1});
    const Table& t = get<Table>(body(d), 1);
    CHECK(t.id == BlockId{2});
    CHECK(t.grid.size() == 2);
    CHECK(t.rows[0]->id == BlockId{3});
    CHECK(t.rows[0]->cells[0]->id == BlockId{4});
    CHECK(get<Paragraph>(t.rows[0]->cells[0]->children, 0).id == BlockId{5});
    CHECK(get<Paragraph>(t.rows[0]->cells[1]->children, 0).text == u"c");
    CHECK(get<Paragraph>(get<Wrapper>(body(d), 2).children, 0).id == BlockId{9});
    CHECK(get<Paragraph>(d.stories->find({2})->blocks, 0).id == BlockId{10});
}

TEST_CASE("the paragraph builder computes run ends and merges equal neighbours") {
    const Paragraph mixed = p({r(u"ab"), r(u"c"), obj(Break{}), r(u"de", bold()), r(u"")});
    CHECK(mixed.text == u"abc\uFFFCde");
    REQUIRE(mixed.runs.size() == 2);
    CHECK(mixed.runs[0].end == 4);
    CHECK(mixed.runs[1].end == 6);
    CHECK(mixed.objects.size() == 1);
    CHECK(p().runs.empty());
}

TEST_CASE("runs merge if only the text differs, but not across two links") {
    Run a;
    Run b;
    b.end = 5;
    CHECK(sameAttributes(a, b));
    a.props = ref(bold());
    CHECK_FALSE(sameAttributes(a, b));
    b.props = ref(bold());
    CHECK(sameAttributes(a, b));
    a.link = ref(Link{u"https://example.org", {}, {}});
    CHECK_FALSE(sameAttributes(a, b));
    b.link = ref(*a.link); // equal, but another link
    CHECK_FALSE(sameAttributes(a, b));
    b.link = a.link;
    CHECK(sameAttributes(a, b));
    b.marks = ref(RevisionMarks{ChangeMark{}, {}, {}});
    CHECK_FALSE(sameAttributes(a, b));
}

TEST_CASE("stories, comments and anchors are found by ID in any order of construction") {
    const auto header = ref(Story{{7}, StoryKind::Header, {}});
    const auto main = ref(Story{{9}, StoryKind::Body, {}});
    const StoryMap stories({main, header});
    CHECK(stories.find({7}) == header);
    CHECK(stories.find({8}) == nullptr);
    CHECK(stories.body() == main);
    CHECK(stories.all().front() == header);
    CHECK(StoryMap().body() == nullptr);

    Comment first;
    first.id = {2};
    first.author = u"Ann";
    Comment second;
    second.id = {1};
    const CommentTable comments({first, second});
    REQUIRE(comments.find({2}) != nullptr);
    CHECK(comments.find({2})->author == u"Ann");
    CHECK(comments.find({3}) == nullptr);
    CHECK(comments.all().front().id == CommentId{1});

    const AnchorRecord late{{{5}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 2}},
                            ref(AnchorPayload{u"late", {}, {}})};
    const AnchorRecord early{{{3}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 0}},
                             ref(AnchorPayload{u"early", {}, {}})};
    const AnchorTable anchors({late, early});
    REQUIRE(anchors.size() == 2);
    CHECK(anchors.anchors()[0].id == AnchorId{3});
    CHECK(anchors.at(0) == early);
    CHECK(anchors.find({5}) == late);
    CHECK_FALSE(anchors.find({4}).has_value());
}

TEST_CASE("an anchor table with other positions shares the payloads of the old one") {
    const AnchorTable old(
        {{{{5}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 2}}, ref(AnchorPayload{u"a", {}, {}})},
         {{{3}, AnchorKind::Bookmark, {{1}, 0}, {{1}, 0}}, ref(AnchorPayload{u"b", {}, {}})}});
    std::vector<Anchor> anchors(old.anchors().begin(), old.anchors().end());
    anchors[1].end = {{2}, 7};
    const AnchorTable moved(old, anchors);
    CHECK(std::ranges::equal(moved.anchors(), anchors));
    CHECK(moved.at(0).payload == old.at(0).payload);
    CHECK(moved.at(1).payload == old.at(1).payload);
}

TEST_CASE("styles and list definitions are found by ID") {
    Style heading;
    heading.id = "Heading1";
    const StyleSheet sheet{.styles = {nullptr, ref(heading)}, .unknown = {}};
    CHECK(sheet.find("Heading1") == sheet.styles[1]);
    CHECK(sheet.find("Heading2") == nullptr);

    Numbering numbering;
    numbering.abstracts.push_back({{0}, {}, {}, {}, {}});
    numbering.instances.push_back({{4}, {0}, {}});
    CHECK(numbering.findInstance({4}) == numbering.instances.data());
    CHECK(numbering.findInstance({5}) == nullptr);
    CHECK(numbering.findAbstract({0}) == numbering.abstracts.data());
    CHECK(numbering.findAbstract({1}) == nullptr);
}

TEST_CASE("a blob shares its bytes and compares them") {
    const std::vector<std::byte> bytes{std::byte{1}, std::byte{0}, std::byte{255}};
    const Blob blob(bytes);
    const Blob copy = blob; // NOLINT(performance-unnecessary-copy-initialization): the copy is the test
    CHECK(copy.bytes().data() == blob.bytes().data());
    CHECK(blob == Blob(bytes));
    CHECK(blob.hash() == Blob(bytes).hash());
    CHECK_FALSE(blob == Blob({std::byte{1}, std::byte{0}, std::byte{254}}));
    CHECK_FALSE(blob == Blob());
    CHECK(Blob().bytes().empty());
}
