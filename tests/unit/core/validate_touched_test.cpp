#include "core/model/validate.h"

#include "support/everything.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Found = std::multiset<std::pair<int, std::uint64_t>>;

Found summary(const std::vector<Violation>& violations) {
    Found result;
    for (const Violation& violation : violations)
        result.emplace(violation.invariant, violation.block.value);
    return result;
}

// Both functions report the same, and something exactly if `isBroken`.
void checkAgrees(const Document& before, const Document& after, bool isBroken) {
    REQUIRE(validate(before).empty());
    const Found all = summary(validate(after));
    CHECK(all.empty() != isBroken);
    CHECK(summary(validateTouched(before, after)) == all);
}

Document withBodyParagraph(const Document& d, std::size_t index,
                           const std::function<void(Paragraph&)>& change) {
    Paragraph copy = get<Paragraph>(body(d), index);
    change(copy);
    return withBody(d, body(d).replace(index, block(std::move(copy))));
}

} // namespace

TEST_CASE("an unchanged document has no touched violations") {
    const Document d = everything();
    CHECK(validateTouched(d, d).empty());
    CHECK(validateTouched(d, everything()).empty());
}

TEST_CASE("a change in one paragraph: touched validation finds what full validation finds") {
    const Document d = everything();
    const auto check = [&d](std::size_t index, bool isBroken, const std::function<void(Paragraph&)>& change) {
        checkAgrees(d, withBodyParagraph(d, index, change), isBroken);
    };
    check(0, false, [](Paragraph& v) { v.mark.props = ref(bold()); });
    check(0, true, [](Paragraph& v) { v.runs.clear(); });
    check(0, true, [](Paragraph& v) { v.text[0] = 1; });
    check(0, true, [](Paragraph& v) { // u"tab\tline\n", then a character of two units
        Run first;
        first.end = 10;
        first.props = ref(only(&RunProps::italic, true));
        v.runs.insert(v.runs.begin(), first);
    });
    check(0, true, [](Paragraph& v) { v.props = nullptr; });
    check(0, true, [](Paragraph& v) { v.props = ref(only(&ParagraphProps::numbering, NumId{9})); });
    check(0, true, [](Paragraph& v) { v.id = {3}; });  // another block's ID; its anchors lose their place
    check(0, true, [](Paragraph& v) { v.id = {99}; }); // new, but the anchors still name the old one
    check(7, false, [](Paragraph& v) { v.id = {99}; });
    check(7, true, [](Paragraph& v) { v.id = {}; });
    // Four anchors point into the first two paragraphs.
    check(0, true, [](Paragraph& v) {
        v.text = u"a";
        v.runs.resize(1);
        v.runs[0].end = 1;
    });
    check(1, true, [](Paragraph& v) { v = Paragraph{v.id, {}, {}, {}, v.props, {}, {}}; });
    // The end marker of a field goes away.
    check(1, true, [](Paragraph& v) {
        v.text.pop_back();
        v.objects.pop_back();
        --v.runs.back().end;
    });
    check(1, true, [](Paragraph& v) { v.objects[2] = ref(NoteRef{{3}, false}); });
    check(7, true, [](Paragraph& v) {
        const Paragraph marked = p({obj(OpaqueInline{ref(OpaqueXml{}), MarkerRole::FieldEnd, {1}})});
        v.text = marked.text;
        v.runs = marked.runs;
        v.objects = marked.objects;
    });
}

TEST_CASE("the same holds for every paragraph of the document, however deep it is nested") {
    const Document d = everything();
    const std::vector<std::function<void(Paragraph&)>> changes{
        [](Paragraph& v) { v.mark.props = ref(bold()); },
        [](Paragraph& v) { v.mark.sectionBreak = ref(SectionProps{}); },
        [](Paragraph& v) { v.mark.sectionBreak = nullptr; },
        [](Paragraph& v) { v.runs.emplace_back(); },
        [](Paragraph& v) { v.id = {1000}; },
        [](Paragraph& v) { v.id = {1}; },
        [](Paragraph& v) { v.propsChange = ref(PropsChange<ParagraphProps>{nullptr, nullptr}); },
        [](Paragraph& v) { v = Paragraph{v.id, {}, {}, {}, v.props, {}, {}}; },
    };
    std::size_t compared = 0;
    std::size_t invalid = 0;
    for (const Ref<Story>& each : d.stories->all()) {
        for (std::uint64_t id = 1; id < 60; ++id) {
            for (std::size_t i = 0; i < changes.size(); ++i) {
                Story changed = *each;
                changed.blocks = withParagraph(each->blocks, {id}, changes[i]);
                if (sharesNodes(changed.blocks, each->blocks))
                    continue; // not a paragraph of this story
                const Document after = withStory(d, changed);
                const Found all = summary(validate(after));
                INFO("block " << id << ", change " << i);
                CHECK(summary(validateTouched(d, after)) == all);
                ++compared;
                invalid += all.empty() ? 0U : 1U;
            }
        }
    }
    CHECK(compared == 19 * changes.size()); // all paragraphs of everything()
    CHECK(invalid > compared / 3);
    CHECK(invalid < compared);
}

TEST_CASE("touched validation finds the references to a note that was removed") {
    const Document d = doc(table(row(cell(p({obj(NoteRef{{2}, false})})))), p(u"a"),
                           story(StoryKind::Footnote, p(u"note")), story(StoryKind::Footnote, p(u"b")));
    const auto without = [&d](std::uint64_t story) {
        Document result = d;
        result.stories = ref(d.stories->with({story}, nullptr));
        return result;
    };
    checkAgrees(d, without(2), true);
    checkAgrees(d, without(3), false);
}

TEST_CASE("touched validation of new, moved and removed blocks") {
    const Document d = everything();
    const BlockList& all = body(d);
    const auto check = [&d](const BlockList& changed, bool isBroken) {
        checkAgrees(d, withBody(d, changed), isBroken);
    };
    Paragraph fresh = p(u"new");
    fresh.id = {500};
    check(all.insert(3, std::vector<Block>{block(fresh)}), false);
    check(all.insert(3, std::vector<Block>{all.at(3)}), true); // the same table twice
    check(all.erase(0), true);                                 // anchors point into it
    check(all.erase(2, 3), false);
    check(all.erase(7), true); // ends with an opaque block now
    fresh.id = blockId(get<Table>(all, 3).rows[0]->cells[0]->children.front());
    check(all.insert(8, std::vector<Block>{block(fresh)}),
          true); // its ID is deep in a table that did not change
}

TEST_CASE("touched validation finds the anchors that differ between two tables") {
    Document d = doc(p(u"text"));
    const auto mark = [](std::uint64_t id, std::u16string name, std::uint32_t end = 1) {
        return AnchorRecord{{{id}, AnchorKind::Bookmark, {{1}, 0}, {{1}, end}},
                            ref(AnchorPayload{std::move(name), {}, {}})};
    };
    const std::vector<AnchorRecord> old{mark(2, u"a"), mark(4, u"b"), mark(6, u"c")};
    d.anchors = ref(AnchorTable(old));
    REQUIRE(validate(d).empty());
    const auto check = [&d](std::vector<AnchorRecord> records, bool isBroken) {
        Document after = d;
        after.anchors = ref(AnchorTable(std::move(records)));
        checkAgrees(d, after, isBroken);
    };
    const std::u16string bad = u"\x01"; // no document may hold it
    check({old[0], old[1], old[2]}, false);
    check({old[1], old[2]}, false);
    check({old[1], mark(6, bad)}, true); // other payload, after one that went
    check({mark(1, bad), old[0], old[1], old[2]}, true);
    check({old[0], mark(3, bad), old[1], old[2]}, true);
    check({old[0], old[1], old[2], mark(7, bad)}, true);
    check({old[0], mark(4, u"b", 99), old[2]}, true); // same payload text, another range
    check({old[0], old[1], mark(6, u"c")}, false);    // equal, but not shared
}

TEST_CASE("touched validation inside tables and containers") {
    const Document d = everything();
    const BlockList& all = body(d);

    Table t = get<Table>(all, 3);
    t.grid.pop_back();
    checkAgrees(d, withBody(d, all.replace(3, block(t))), true);

    t = get<Table>(all, 3);
    t.rows.erase(t.rows.begin()); // the merge below loses its start
    checkAgrees(d, withBody(d, all.replace(3, block(t))), true);

    t = get<Table>(all, 3);
    Row last = *t.rows[2];
    Cell nested = *last.cells[1];
    nested.children = nested.children.erase(1); // now ends with a table
    last.cells[1] = ref(nested);
    t.rows[2] = ref(last);
    checkAgrees(d, withBody(d, all.replace(3, block(t))), true);

    // A paragraph added after the one that ends the section: the old one did not change, but is now wrong.
    FieldBlock list = get<FieldBlock>(all, 4);
    Paragraph added = p(u"one more");
    added.id = {500};
    list.children = list.children.insert(2, std::vector<Block>{block(added)});
    checkAgrees(d, withBody(d, all.replace(4, block(list))), true);

    // The wrapper with a section break inside moves into a cell, unchanged.
    t = get<Table>(all, 3);
    Row first = *t.rows[0];
    Cell target = *first.cells[1];
    target.children = target.children.insert(0, std::vector<Block>{all.at(5)});
    first.cells[1] = ref(target);
    t.rows[0] = ref(first);
    checkAgrees(d, withBody(d, all.replace(3, block(t)).erase(5)), true);
}

TEST_CASE("touched validation of a wrapper whose place in the contents changed") {
    Paragraph end = p(u"end");
    end.mark.sectionBreak = ref(SectionProps{});
    const Document d = doc(contents(p(), wrapper(p(), end)), p());
    FieldBlock list = get<FieldBlock>(body(d), 0);
    Wrapper changed = get<Wrapper>(list.children, 1);
    changed.shell = ref(OpaqueXml{"<b/>", {}, {}, {}, {}});
    Paragraph added = p();
    added.id = {500};
    list.children = BlockList(std::vector<Block>{list.children.at(0), block(changed), block(added)});
    checkAgrees(d, withBody(d, body(d).replace(0, block(list))), true);
}

TEST_CASE("touched validation of document parts") {
    const Document d = everything();
    Document after = d;
    after.finalSection = ref(only(&SectionProps::headerEven, StoryId{99}));
    checkAgrees(d, after, true);

    after = d;
    after.settings = nullptr;
    checkAgrees(d, after, true);

    after = d;
    after.comments = ref(CommentTable()); // the comment's range is left behind
    checkAgrees(d, after, true);

    after = d;
    std::vector<Ref<Story>> stories(d.stories->all().begin(), d.stories->all().end());
    stories.pop_back(); // the reply's text
    after.stories = ref(StoryMap(stories));
    checkAgrees(d, after, true);

    after = d;
    after.stories = ref(StoryMap());
    CHECK_FALSE(validateTouched(d, after).empty());

    after = d;
    StyleSheet sheet;
    Style style;
    style.paragraph = ref(only(&ParagraphProps::numbering, NumId{9}));
    sheet.styles = {ref(style)};
    after.styles = ref(sheet);
    checkAgrees(d, after, true);

    after = d;
    AnchorRecord moved = d.anchors->at(0);
    moved.anchor.start.offset = 1000;
    after.anchors = ref(AnchorTable({moved, d.anchors->at(1)}));
    checkAgrees(d, after, true);

    checkAgrees(d, withStory(d, Story{{9}, StoryKind::Footnote, {}}), true);
}

TEST_CASE("touched validation of field markers that moved") {
    const auto marker = [](MarkerRole role) { return obj(OpaqueInline{ref(OpaqueXml{}), role, {1}}); };
    const Document d = doc(p({marker(MarkerRole::FieldBegin)}), p({marker(MarkerRole::FieldEnd)}), p(),
                           story(StoryKind::Footnote, p()));
    const BlockList& all = body(d);

    // The begin marker moves behind the end marker, which stays in an unchanged paragraph.
    Paragraph first = p();
    first.id = {1};
    Paragraph third = p({marker(MarkerRole::FieldBegin)});
    third.id = {3};
    checkAgrees(d, withBody(d, all.splice(0, 3, std::vector<Block>{block(first), all.at(1), block(third)})),
                true);

    // A new paragraph brings a second end marker, as a paste without new pair IDs would.
    Paragraph pasted = p({marker(MarkerRole::FieldEnd)});
    pasted.id = {100};
    checkAgrees(d, withBody(d, all.insert(2, std::vector<Block>{block(pasted)})), true);

    // The unchanged paragraph with the begin marker moves into the footnote.
    Story note = *d.stories->find({2});
    note.blocks = note.blocks.insert(0, std::vector<Block>{all.at(0)});
    checkAgrees(d, withStory(withBody(d, all.erase(0)), note), true);

    // Into a container of the same story, still in order, and behind the end marker.
    Wrapper control = wrapper(p());
    control = get<Wrapper>(Numberer(100).list(blocks(control)), 0);
    control.children = control.children.insert(0, std::vector<Block>{all.at(0)});
    checkAgrees(d, withBody(d, all.replace(0, block(control))), false);
    checkAgrees(d, withBody(d, all.erase(0).insert(1, std::vector<Block>{block(control)})), true);
}

TEST_CASE("touched validation of a story whose kind changed") {
    Document d = everything();
    d.finalSection = ref(only(&SectionProps::headerDefault, StoryId{3}));
    Story changed = *d.stories->find({3});
    changed.kind = StoryKind::Footer;
    CHECK_FALSE(validate(withStory(d, changed)).empty());
    CHECK_FALSE(validateTouched(d, withStory(d, changed)).empty());

    changed = *d.stories->find({4}); // a comment
    changed.kind = StoryKind::Header;
    checkAgrees(d, withStory(d, changed), true);
}

TEST_CASE("touched validation of crossing inline wrappers") {
    const auto xml = ref(OpaqueXml{});
    const auto control = [&xml](std::uint64_t id, std::uint32_t start, std::uint32_t end) {
        return AnchorRecord{{{id}, AnchorKind::InlineWrapper, {{1}, start}, {{1}, end}},
                            ref(AnchorPayload{{}, xml, {}})};
    };
    Document d = doc(p(u"abcdefgh"), p());
    const AnchorRecord unchanged = control(1, 0, 3);
    d.anchors = ref(AnchorTable({unchanged, control(2, 3, 5)}));
    Document after = d;
    after.anchors = ref(AnchorTable({unchanged, control(2, 2, 5)})); // the paragraph did not change
    checkAgrees(d, after, true);
    after.anchors = ref(AnchorTable({unchanged, control(2, 1, 3)}));
    checkAgrees(d, after, false);
}

TEST_CASE("a missing part does not stop touched validation") {
    const Document d = everything();
    Document nothing;
    nothing.stories = nullptr;
    nothing.styles = nullptr;
    nothing.numbering = nullptr;
    nothing.anchors = nullptr;
    nothing.comments = nullptr;
    nothing.settings = nullptr;
    nothing.finalSection = nullptr;
    CHECK_FALSE(validateTouched(d, nothing).empty());
    CHECK(validateTouched(nothing, d).empty());
    CHECK_FALSE(validateTouched(nothing, nothing).empty());
}

TEST_CASE("references that a removed definition leaves in unchanged paragraphs need full validation") {
    const Document d = everything();
    Document after = d;
    after.numbering = ref(Numbering{});
    CHECK_FALSE(validate(after).empty());
    CHECK(validateTouched(d, after).empty()); // documented in validate.h
}

TEST_CASE("one changed paragraph of 10,000 is validated without reading the others") {
    // The other paragraphs are broken, so reading one would report it.
    Paragraph bad = p(u"x");
    bad.runs.clear();
    std::vector<Block> all;
    for (std::uint64_t id = 1; id <= 10000; ++id) {
        bad.id = {id};
        all.push_back(block(bad));
    }
    const Document d = withBody(doc(p()), BlockList(all));
    Paragraph good = p(u"typed");
    good.id = {5000};
    CHECK(validateTouched(d, withBody(d, body(d).replace(4999, block(good)))).empty());
    good.id = {20000}; // a new block: IDs are compared, contents still are not
    CHECK(validateTouched(d, withBody(d, body(d).insert(5000, std::vector<Block>{block(good)}))).empty());
}
