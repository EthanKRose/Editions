#include "layout/page_builder.h"

#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/pages.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

LayoutState laidOut(const Document& document) {
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}

// The block and the number of lines of each fragment, page by page.
struct Item {
    std::uint64_t block = 0;
    std::size_t lines = 0;
    bool operator==(const Item&) const = default;
};
std::vector<std::vector<Item>> itemsOf(const LayoutState& state) {
    std::vector<std::vector<Item>> result;
    for (const Ref<PageLayout>& page : state.pages) {
        result.emplace_back();
        for (const PlacedFragment& item : page->items)
            result.back().push_back({item.fragment->block.value, item.fragment->lines.size()});
    }
    return result;
}
template <class... Parts> std::vector<std::vector<Item>> itemsOn(Parts... parts) {
    return itemsOf(laidOut(pages(std::move(parts)...)));
}
using Items = std::vector<std::vector<Item>>;

ParagraphBox boxOf(const LayoutState& state, std::size_t item, std::size_t page = 0) {
    const std::optional<ParagraphBox>& box = state.pages.at(page)->items.at(item).fragment->box;
    REQUIRE(box);
    return box.value_or(ParagraphBox());
}

ParagraphProps keepNext() { return only(&ParagraphProps::keepWithNext, true); }
ParagraphProps keepLines() { return only(&ParagraphProps::keepLinesTogether, true); }
ParagraphProps widows() { return only(&ParagraphProps::widowControl, true); }

} // namespace

TEST_CASE("lines fill a page from its margin on and go on with the next") {
    const LayoutState state = laidOut(pages(rows(3), rows(4)));
    CHECK(itemsOf(state) == Items{{{1, 3}, {2, 2}}, {{2, 2}}});
    const PageLayout& first = *state.pages[0];
    CHECK(first.width == pt(120));
    CHECK(first.height == pt(80));
    CHECK(first.body.rect == Rect{pt(10), pt(10), pt(100), pt(50)});
    CHECK(first.items[0].origin == Point{pt(10), pt(10)});
    CHECK(first.items[1].origin == Point{pt(10), pt(40)});
    CHECK(first.items[1].fragment->lines[1].y == pt(10));
    CHECK(state.pages[1]->items[0].origin == Point{pt(10), pt(10)});
    CHECK(state.pages[1]->items[0].fragment->lines[0].line->begin == 4);
}

TEST_CASE("each page starts where the one before it ends") {
    const Document document = pages(rows(3), p({r(u"a"), obj(NoteRef{{2}, false}), obj(NoteRef{{2}, true}),
                                                r(u"\nb\nc\nd"), obj(Break{}), r(u"e")}));
    const LayoutState state = laidOut(document);
    REQUIRE(state.pages.size() == 3);
    const Checkpoint& start = state.pages[0]->start;
    CHECK(start.block == BlockId{1});
    CHECK(start.isAfterBreak);
    CHECK(*start.section == *document.finalSection);
    const Checkpoint& second = state.pages[1]->start;
    CHECK(second.block == BlockId{2});
    CHECK(second.offset == 6);
    CHECK(second.linesBefore == 2);
    CHECK(second.notesBefore == 1); // the one with its own mark has no number
    CHECK_FALSE(second.isAfterBreak);
    CHECK(state.pages[2]->start.isAfterBreak);
    CHECK(state.pages[0]->end == second);
    CHECK(state.pages[1]->end == state.pages[2]->start);
    CHECK(state.pages[2]->end.block == BlockId{});
    CHECK_FALSE(state.pages[2]->end.section);
}

TEST_CASE("page breaks, breaks before a paragraph and sections start a page, but never an empty one") {
    const ParagraphProps before = only(&ParagraphProps::pageBreakBefore, true);
    CHECK(itemsOn(p({r(u"a"), obj(Break{}), r(u"b")}), p(u"c")) == Items{{{1, 1}}, {{1, 1}, {2, 1}}});
    CHECK(itemsOn(p({r(u"a"), obj(Break{})}), p(u"b")) == Items{{{1, 1}}, {{2, 1}}});
    CHECK(itemsOn(p({obj(Break{}), obj(Break{BreakKind::Column})}), p(u"b")) ==
          Items{{{1, 1}}, {{1, 1}}, {{2, 1}}});
    CHECK(itemsOn(with(before, p(u"a")), with(before, p(u"b"))) == Items{{{1, 1}}, {{2, 1}}});
    CHECK(itemsOn(p({r(u"a"), obj(Break{})}), with(before, p(u"b"))) == Items{{{1, 1}}, {{2, 1}}});

    Paragraph last = p({r(u"a"), obj(Break{})});
    SectionProps wide = section(200, 20);
    wide.start = SectionStart::Continuous;
    last.mark.sectionBreak = ref(wide);
    const LayoutState state = laidOut(pages(p(u"0"), wrapper(last), rows(3)));
    CHECK(itemsOf(state) == Items{{{1, 1}, {3, 1}}, {{4, 3}}});
    CHECK(state.pages[0]->body.rect.width == pt(200));
    CHECK(state.pages[1]->body.rect.width == pt(100));
    CHECK(state.pages[1]->start.isAfterBreak);
    CHECK(*state.pages[0]->start.section == wide);
}

TEST_CASE("a paragraph that is kept with the next one goes with its first lines") {
    CHECK(itemsOn(rows(4), rows(1, keepNext()), rows(2)) == Items{{{1, 4}}, {{2, 1}, {3, 2}}});
    CHECK(itemsOn(rows(3), rows(1, keepNext()), rows(2)) == Items{{{1, 3}, {2, 1}, {3, 1}}, {{3, 1}}});
    // Its other lines may stay.
    CHECK(itemsOn(rows(2), rows(3, keepNext()), rows(1)) == Items{{{1, 2}, {2, 2}}, {{2, 1}, {3, 1}}});
    // A chain, and one that is longer than a page.
    CHECK(itemsOn(rows(2), rows(1, keepNext()), rows(1, keepNext()), rows(1, keepNext()), rows(1)) ==
          Items{{{1, 2}}, {{2, 1}, {3, 1}, {4, 1}, {5, 1}}});
    CHECK(itemsOn(rows(1), rows(3, keepNext()), rows(1, keepNext()), rows(1, keepNext()), rows(1)) ==
          Items{{{1, 1}, {2, 2}}, {{2, 1}, {3, 1}, {4, 1}, {5, 1}}});
    ParagraphProps both = keepNext();
    both.keepLinesTogether = true;
    CHECK(itemsOn(rows(1), rows(3, both), rows(3, both), rows(1)) ==
          Items{{{1, 1}}, {{2, 3}, {3, 2}}, {{3, 1}, {4, 1}}});
    // Before a break there is nothing to go with, nor at the end.
    CHECK(itemsOn(rows(4), rows(1, keepNext())) == Items{{{1, 4}, {2, 1}}});
    CHECK(
        itemsOn(rows(4), rows(1, keepNext()), with(only(&ParagraphProps::pageBreakBefore, true), rows(1))) ==
        Items{{{1, 4}, {2, 1}}, {{3, 1}}});
}

TEST_CASE("lines that are kept together, widows and orphans") {
    CHECK(itemsOn(rows(3), rows(3, keepLines())) == Items{{{1, 3}}, {{2, 3}}});
    CHECK(itemsOn(rows(1), rows(7, keepLines())) == Items{{{1, 1}}, {{2, 5}}, {{2, 2}}});
    CHECK(itemsOn(rows(4), rows(4, widows())) == Items{{{1, 4}}, {{2, 4}}});         // one line alone below
    CHECK(itemsOn(rows(2), rows(4, widows())) == Items{{{1, 2}, {2, 2}}, {{2, 2}}}); // and above
    CHECK(itemsOn(rows(3), rows(3, widows())) == Items{{{1, 3}}, {{2, 3}}});         // both
    CHECK(itemsOn(rows(3), rows(4, widows())) == Items{{{1, 3}, {2, 2}}, {{2, 2}}});
    CHECK(itemsOn(rows(6, widows())) == Items{{{1, 4}}, {{1, 2}}});
    CHECK(itemsOn(rows(11, widows())) == Items{{{1, 5}}, {{1, 4}}, {{1, 2}}}); // counts from its real start
    CHECK(itemsOn(rows(3), rows(3)) == Items{{{1, 3}, {2, 2}}, {{2, 1}}});     // without control
}

TEST_CASE("a paragraph that is all hidden takes no line and no space") {
    ParagraphProps spaced;
    spaced.spaceBefore = spaced.spaceAfter = pt(5);
    const LayoutState state = laidOut(
        pages(with(spaced, rows(1)), hidden(with(spaced, rows(3))), hidden(p()), with(spaced, rows(1))));
    CHECK(itemsOf(state) == Items{{{1, 1}, {4, 1}}});
    CHECK(state.pages[0]->items[1].origin.y == pt(10 + 5 + 10 + 10));
    // Its mark or its text alone takes one.
    Paragraph onlyText = hidden(p(u"x")), onlyMark = onlyText;
    onlyText.mark = {};
    onlyMark.runs = p(u"x").runs;
    CHECK(itemsOn(rows(1), onlyText, onlyMark, rows(1)) == Items{{{1, 1}, {2, 1}, {3, 1}, {4, 1}}});

    // No break comes from it, and a paragraph is kept with the next one that shows.
    CHECK(itemsOn(rows(1), hidden(with(only(&ParagraphProps::pageBreakBefore, true), p())), rows(1)) ==
          Items{{{1, 1}, {3, 1}}});
    CHECK(itemsOn(rows(4), rows(1, keepNext()), hidden(p(u"x")), rows(2)) ==
          Items{{{1, 4}}, {{2, 1}, {4, 2}}});
    CHECK(itemsOn(rows(4), rows(1), hidden(rows(1, keepNext())), rows(2)) ==
          Items{{{1, 4}, {2, 1}}, {{4, 2}}});
    // At both ends of a page, in a section of its own, and at the end of the document.
    CHECK(itemsOn(hidden(p()), rows(5), hidden(p()), hidden(p()), rows(5), hidden(p())) ==
          Items{{{2, 5}}, {{5, 5}}});
    Paragraph alone = hidden(p(u"x"));
    alone.mark.sectionBreak = ref(section(200, 20));
    CHECK(itemsOn(rows(1), alone, rows(1)) == Items{{{1, 1}}, {{3, 1}}});
    CHECK(itemsOn(p({r(u"a"), obj(Break{})}), hidden(p())) == Items{{{1, 1}}});
}

TEST_CASE("a document of hidden paragraphs only shows the last of them as an empty line") {
    CHECK(itemsOn(hidden(p(u"x"))) == Items{{{1, 1}}});
    CHECK(itemsOn(hidden(p(u"x")), hidden(p(u"y")), hidden(p())) == Items{{{3, 1}}});
    CHECK(itemsOn(hidden(p(u"x")), opaque(), hidden(p(u"y"))) == Items{{{2, 1}, {3, 1}}});
    CHECK(itemsOn(rows(1), opaque(), hidden(p(u"y"))) == Items{{{1, 1}, {2, 1}}});
}

TEST_CASE("space between paragraphs, and at the top of a page") {
    ParagraphProps props;
    props.spaceBefore = pt(15);
    props.spaceAfter = pt(10);
    const LayoutState state = laidOut(pages(rows(1, props), rows(1, props), rows(1, props),
                                            with(props, p({obj(Break{})})), rows(1, props)));
    const auto tops = [&state](std::size_t page) {
        std::vector<double> result;
        for (const PlacedFragment& item : state.pages.at(page)->items)
            result.push_back(toPoints(item.origin.y) - 10);
        return result;
    };
    CHECK(tops(0) == std::vector<double>{15});    // 15 to 25, and then 50 to 60 does not fit
    CHECK(tops(1) == std::vector<double>{0, 35}); // the space below needs no room
    CHECK(tops(2) == std::vector<double>{0});
    CHECK(tops(3) == std::vector<double>{15});

    // More space than the page has moves the line only as far as it still fits.
    props.spaceBefore = pt(500);
    CHECK(laidOut(pages(rows(1, props))).pages.at(0)->items.at(0).origin.y == pt(50));
}

TEST_CASE("borders take room above and below, and stand beside the text") {
    const LayoutState state = laidOut(pages(with(boxed(), rows(1)), rows(1)));
    const auto& items = state.pages.at(0)->items;
    CHECK(items[0].origin == Point{pt(10), pt(15)});
    CHECK(items[1].origin == Point{pt(10), pt(30)});
    const ParagraphBox box = boxOf(state, 0);
    CHECK(box.rect == Rect{pt(-5), pt(-5), pt(110), pt(20)});
    CHECK((box.top == line() && box.bottom == line() && box.left == line() && box.right == line()));
    CHECK_FALSE(box.goesOn);
    CHECK_FALSE(items[1].fragment->box);

    // At the indents, or where a first line hangs out, on the sides of the paragraph's direction.
    ParagraphProps props;
    props.indentStart = pt(20);
    props.indentFirstLine = pt(-5);
    props.indentEnd = pt(10);
    props.borderStart = line(BorderStyle::Triple); // five times as thick as one line
    CHECK(boxOf(laidOut(pages(with(props, rows(1)))), 0).rect == Rect{pt(15 - 13), 0, pt(75 + 13), pt(10)});
    props.rightToLeft = true;
    const ParagraphBox right = boxOf(laidOut(pages(with(props, rows(1)))), 0);
    CHECK(right.rect == Rect{pt(10), 0, pt(75 + 13), pt(10)});
    CHECK(right.left.style == BorderStyle::None);
    CHECK(right.right.style == BorderStyle::Triple);

    // The last line goes to the next page if there is no room for the border below it.
    CHECK(itemsOn(with(boxed(), rows(4))) == Items{{{1, 4}}});
    CHECK(itemsOn(rows(1), with(boxed(), rows(3))) == Items{{{1, 1}, {2, 3}}});
    CHECK(itemsOn(rows(1), with(boxed(), rows(4))) == Items{{{1, 1}, {2, 3}}, {{2, 1}}});
    CHECK(itemsOn(rows(4), with(boxed(), rows(1))) == Items{{{1, 4}}, {{2, 1}}});
}

TEST_CASE("neighbours with the same borders and indents share a box") {
    ParagraphProps props = boxed();
    props.spaceAfter = pt(4);
    const auto two = [](const ParagraphProps& a, const ParagraphProps& b) {
        return laidOut(pages(with(a, rows(1)), with(b, rows(1))));
    };
    const LayoutState joined = two(props, props);
    CHECK(boxOf(joined, 0).rect == Rect{pt(-5), pt(-5), pt(110), pt(5 + 10 + 4)}); // with the space
    CHECK(boxOf(joined, 0).bottom.style == BorderStyle::None);
    CHECK(boxOf(joined, 1).rect == Rect{pt(-5), 0, pt(110), pt(10 + 5)});
    CHECK(boxOf(joined, 1).goesOn);
    CHECK(boxOf(joined, 1).top.style == BorderStyle::None);

    const auto isJoined = [&](const ParagraphProps& a, const ParagraphProps& b) {
        return boxOf(two(a, b), 1).goesOn && boxOf(two(a, b), 0).bottom == Border{};
    };
    ParagraphProps other = props;
    other.shading = filled();
    other.indentFirstLine = pt(7);
    CHECK(isJoined(props, other));
    other.indentFirstLine = pt(-7);
    CHECK_FALSE(isJoined(props, other));
    for (const auto field : {&ParagraphProps::indentStart, &ParagraphProps::indentEnd}) {
        other = props;
        other.*field = pt(3);
        CHECK_FALSE(isJoined(props, other));
    }
    for (const auto field :
         {&ParagraphProps::borderTop, &ParagraphProps::borderBottom, &ParagraphProps::borderStart,
          &ParagraphProps::borderEnd, &ParagraphProps::borderBetween}) {
        other = props;
        other.*field = line(BorderStyle::Dotted);
        CHECK_FALSE(isJoined(props, other));
        CHECK_FALSE(isJoined(other, props));
        CHECK(isJoined(other, other));
    }
    // Shading alone makes a box too, but there is none with a paragraph that has neither.
    const ParagraphProps shaded = only(&ParagraphProps::shading, filled());
    CHECK(isJoined(shaded, only(&ParagraphProps::shading, filled(0xFF00FF))));
    CHECK_FALSE(two(shaded, {}).pages[0]->items[1].fragment->box);
    CHECK(boxOf(two(shaded, {}), 0).rect == Rect{0, 0, pt(100), pt(10)});

    // Over what is hidden, but not over an opaque block or into another cell.
    CHECK(boxOf(laidOut(pages(with(props, rows(1)), hidden(rows(1)), with(props, rows(1)))), 1).goesOn);
    CHECK_FALSE(boxOf(laidOut(pages(with(shaded, rows(1)), opaque(), with(shaded, rows(1)))), 2).goesOn);
    const LayoutState cells =
        laidOut(pages(table(row(cell(with(props, rows(1))), cell(with(props, rows(1))))), p()));
    CHECK_FALSE(boxOf(cells, 1).goesOn);
    Paragraph last = with(props, rows(1));
    last.mark.sectionBreak = ref(section());
    const LayoutState sections = laidOut(pages(last, with(props, rows(1))));
    CHECK_FALSE(boxOf(sections, 0, 1).goesOn);
    CHECK(boxOf(sections, 0).bottom == line());
}

TEST_CASE("the line between two paragraphs of a box") {
    ParagraphProps props = boxed();
    props.spaceAfter = pt(4);
    props.borderBetween = Border{BorderStyle::Single, 8, pt(2), {}};
    const LayoutState state = laidOut(pages(with(props, rows(1)), with(props, rows(1))));
    const auto& items = state.pages.at(0)->items;
    CHECK(items[1].origin.y - items[0].origin.y == pt(10 + 4 + 2 + 1 + 2));
    CHECK(boxOf(state, 0).rect.height == pt(5 + 10 + 4 + 2));
    CHECK(boxOf(state, 1).rect.y == pt(-3));
    CHECK(boxOf(state, 1).top == *props.borderBetween);
    CHECK(boxOf(state, 1).goesOn);
}

TEST_CASE("a box goes on over the end of a page") {
    ParagraphProps props = boxed();
    props.borderBetween = line();
    props.spaceBefore = pt(3);
    const LayoutState split = laidOut(pages(with(props, rows(6))));
    CHECK(itemsOf(split) == Items{{{1, 4}}, {{1, 2}}});
    CHECK(boxOf(split, 0).rect == Rect{pt(-5), pt(-5), pt(110), pt(45)});
    CHECK(boxOf(split, 0).bottom.style == BorderStyle::None);
    CHECK(boxOf(split, 0, 1).rect == Rect{pt(-5), 0, pt(110), pt(25)});
    CHECK(boxOf(split, 0, 1).top.style == BorderStyle::None);
    CHECK(boxOf(split, 0, 1).goesOn);

    // The end of the page is between two paragraphs, by itself and at a break.
    const LayoutState two = laidOut(pages(with(props, rows(4)), with(props, rows(1))));
    CHECK(itemsOf(two) == Items{{{1, 4}}, {{2, 1}}});
    CHECK(two.pages[1]->start.isInBox);
    CHECK(boxOf(two, 0).bottom.style == BorderStyle::None);
    CHECK(boxOf(two, 0, 1).rect == Rect{pt(-5), 0, pt(110), pt(15)});
    ParagraphProps broken = props;
    broken.pageBreakBefore = true;
    const LayoutState apart = laidOut(pages(with(props, rows(1)), with(broken, rows(1))));
    CHECK(apart.pages.at(1)->items[0].origin.y == pt(13));
    CHECK(boxOf(apart, 0, 1).rect == Rect{pt(-5), pt(-3), pt(110), pt(18)}); // from the top of the page on
    CHECK_FALSE(two.pages[0]->start.isInBox);
    // The page ends before the second one, though the first would have room for its own border.
    CHECK(itemsOn(rows(1), with(boxed(), rows(1)), with(boxed(), rows(2))) ==
          Items{{{1, 1}, {2, 1}, {3, 2}}});
}

TEST_CASE("borders of a damaged file") {
    constexpr Emu most = std::numeric_limits<Emu>::max(), least = std::numeric_limits<Emu>::min();
    for (const Emu space : {least, Emu{0}, most})
        for (const std::uint32_t width : {0U, 0xFFFFFFFFU}) {
            ParagraphProps props;
            props.borderTop = props.borderStart = Border{BorderStyle::Triple, width, space, {}};
            const Rect rect = boxOf(laidOut(pages(with(props, rows(1)))), 0).rect;
            const Emu room = (width == 0 ? pt(1.25) : pt(60)) + (space == most ? pt(31) : 0);
            CHECK(rect == Rect{-room, -room, pt(100) + room, pt(10) + room});
        }
}

TEST_CASE("what stands in for containers and opaque blocks") {
    OpaqueBlock chart = opaque();
    chart.xml = ref(OpaqueXml{"<x/>", {}, {}, std::u16string(30, u'c'), {}});
    const LayoutState state =
        laidOut(pages(contents(rows(2), rows(2)), table(row(cell(rows(2)), cell(rows(1)))),
                      wrapper(wrapper(p(u"in"))), chart, p()));
    CHECK(itemsOf(state) == Items{{{2, 2}, {3, 2}, {7, 1}, {9, 1}}, {{7, 1}, {12, 1}, {13, 1}}, {{14, 1}}});
    const Fragment& box = *state.pages[1]->items[2].fragment;
    CHECK_FALSE(box.content);
    const Line& line = *box.lines.at(0).line;
    CHECK(line.height == pt(30)); // three lines of the default font
    CHECK(line.parts.at(0).kind == LinePart::Kind::Object);
    CHECK(line.parts.at(0).width == pt(100));
    CHECK(line.parts.at(0).glyphs.width == pt(100)); // as much of the label as there is room for
}

TEST_CASE("the style of a table and list labels count") {
    ParagraphProps listed = only(&ParagraphProps::numbering, NumId{1});
    Table around = table(row(cell(with(listed, p(u"a")))));
    around.props = ref(only(&TableProps::style, "Big"));
    Document document = pages(around, p());
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    document.numbering = ref(numbering);
    Style style;
    style.id = "Big";
    style.kind = StyleKind::Table;
    style.run = ref(only(&RunProps::size, pt(20)));
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    document.styles = ref(sheet);
    const LayoutState state = laidOut(document);
    const Line& line = *state.pages.at(0)->items.at(0).fragment->lines.at(0).line;
    CHECK(line.height == pt(20));
    CHECK(line.parts.at(0).kind == LinePart::Kind::Label);
}

TEST_CASE("a page has all that is needed to paint labels and what stands for an object") {
    NumberingLevel level;
    level.text = u"%1.";
    RunProps look = only(&RunProps::size, pt(30));
    look.verticalPosition = VerticalPosition::Superscript;
    look.color = Color{false, 0xFF0000};
    level.run = ref(look);
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    OpaqueBlock chart = opaque();
    chart.xml = ref(OpaqueXml{"<x/>", {}, {}, std::u16string(30, u'c'), {}});
    Document document = pages(with(only(&ParagraphProps::numbering, NumId{1}), p(u"a\nb")),
                              p({obj(NoteRef{{2}, false})}), // to no note, which would need room here
                              chart, p());
    document.numbering = ref(numbering);

    const LayoutState state = laidOut(document);
    const auto fragment = [&](std::size_t page, std::size_t item) -> const Fragment& {
        return *state.pages.at(page)->items.at(item).fragment;
    };
    REQUIRE(fragment(0, 0).labelLook);
    CHECK(fragment(0, 0).labelLook->color == Color{false, 0xFF0000});
    const LinePart& label = fragment(0, 0).lines.at(0).line->parts.at(0);
    CHECK(label.shown == u"1.");
    CHECK(label.glyphs.visual.at(0).positions.at(0) == Point{0, -pt(10)}); // a third of the size up
    CHECK_FALSE(fragment(0, 1).labelLook);
    CHECK(fragment(0, 1).lines.at(0).line->parts.at(0).shown == u"1");
    CHECK(fragment(1, 0).lines.at(0).line->parts.at(0).shown == std::u16string(20, u'c'));
}

TEST_CASE("notes are numbered through the document") {
    const Piece note = obj(NoteRef{{2}, false});
    const LayoutState state = laidOut(pages(p({note, note}), p({note})));
    const Line& line = *state.pages.at(0)->items.at(1).fragment->lines.at(0).line;
    CHECK(line.parts.at(0).glyphs.visual.at(0).glyphs == std::vector<std::uint32_t>{u'3'});
}

TEST_CASE("the time for one paragraph over very many pages is in proportion to them") {
    // Each page counted all pictures again once, which took minutes for this one.
    constexpr std::size_t count = 100'000;
    Image image;
    image.width = image.height = pt(50);
    const Piece one = obj(image);
    Piece all = one;
    all.text = std::u16string(count, u'\uFFFC');
    all.objects.assign(count, one.objects.front());
    const LayoutState state =
        laidOut(pages(p({obj(NoteRef{{2}, false}), all, obj(NoteRef{{2}, false})}), p()));
    CHECK(state.pages.size() >= count / 2);
    CHECK(state.pages.at(count / 4)->end.notesBefore == 1);
    CHECK(state.pages.back()->end.notesBefore == 2);
}

TEST_CASE("two layouts of one document are equal, and any difference counts") {
    const Document document = pages(rows(3), p({r(u"aaaa "), r(u"b", bold())}), opaque(), p());
    const LayoutState state = laidOut(document);
    CHECK(state == laidOut(document));
    CHECK(state == LayoutState(state));
    const auto other = [&](std::size_t block, const auto& change) {
        return laidOut(
            withBody(document, withParagraph(body(document), blockId(body(document).at(block)), change)));
    };
    CHECK(state == other(1, [](Paragraph&) {}));
    CHECK_FALSE(state == other(1, [](Paragraph& each) { each.text.back() = u'c'; }));
    // Only the look, which moves nothing.
    CHECK_FALSE(state == other(1, [](Paragraph& each) {
                    each.runs[0].props = ref(only(&RunProps::color, Color{false, 1}));
                }));
    CHECK_FALSE(state == other(0, [](Paragraph& each) {
                    each.props =
                        ref(only(&ParagraphProps::shading, Shading{ShadingPattern::Solid, 0, {}, {}}));
                }));
    Document wider = document;
    SectionProps props = section();
    props.marginRight = pt(9);
    wider.finalSection = ref(props);
    CHECK_FALSE(state == laidOut(wider));
    Document longer = pages(rows(3), p({r(u"aaaa "), r(u"b", bold())}), opaque(), p(), rows(5));
    CHECK_FALSE(state == laidOut(longer));
}

TEST_CASE("pages are compared by every part") {
    const PageLayout page = *laidOut(pages(rows(3), rows(4))).pages.at(0);
    CHECK(page == PageLayout(page));
    PageLayout moved = page;
    moved.items[0].origin.y += 1;
    CHECK_FALSE(page == moved);
    PageLayout shorter = page;
    shorter.end.offset += 1;
    CHECK_FALSE(page == shorter);
    PageLayout changed = page;
    Fragment fragment = *changed.items[0].fragment;
    Line line = *fragment.lines[1].line;
    line.parts.at(0).x += 1;
    fragment.lines[1].line = ref(line);
    changed.items[0].fragment = ref(fragment);
    CHECK_FALSE(page == changed);
}

TEST_CASE("pages of a damaged file") {
    constexpr Emu least = std::numeric_limits<Emu>::min(), most = std::numeric_limits<Emu>::max();
    for (const Emu value : {least, Emu{-1}, Emu{0}, Emu{1}, most}) {
        for (std::optional<Emu> SectionProps::* const field :
             {&SectionProps::pageWidth, &SectionProps::pageHeight, &SectionProps::marginTop,
              &SectionProps::marginBottom, &SectionProps::marginLeft, &SectionProps::marginRight,
              &SectionProps::gutter}) {
            Document document = pages(p(u"aaa bbb ccc"), rows(3), p({obj(Image{})}));
            SectionProps props = section();
            props.*field = value;
            document.finalSection = ref(props);
            const LayoutState state = laidOut(document);
            CHECK(state.pages.size() <= 16);
            for (const Ref<PageLayout>& page : state.pages) {
                CHECK(page->body.rect.width > 0);
                CHECK(page->body.rect.height > 0);
                CHECK_FALSE(page->items.empty());
            }
        }
    }
    const LayoutState bare = laidOut(doc(p(u"a"))); // says nothing: the page of Word
    CHECK(bare.pages.at(0)->width == pt(612));
    CHECK(bare.pages.at(0)->body.rect.width == pt(468));
    CHECK(laidOut(doc()).pages.size() == 1);

    // Lines without a height all go on one page, those higher than the page each get one.
    const auto exactly = [](Emu height) {
        return rows(100, only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, height}));
    };
    CHECK(laidOut(pages(exactly(1))).pages.size() == 1);
    CHECK(laidOut(pages(exactly(pt(200)))).pages.size() == 100);
}
