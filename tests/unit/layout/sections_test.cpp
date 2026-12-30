#include "support/columns.h"

#include "support/page_numbers.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Where sections begin, and what a page with several of them is.

using namespace de;
using namespace de::test;

namespace {

const auto even = SectionStart::EvenPage, odd = SectionStart::OddPage;

std::vector<std::uint32_t> numbersOf(const LayoutState& state) {
    std::vector<std::uint32_t> result;
    result.reserve(state.roles.size());
    for (const LayoutState::Role& role : state.roles)
        result.push_back(role.number);
    return result;
}
using Numbers = std::vector<std::uint32_t>;

SectionProps numbered(std::uint32_t start, SectionProps result) {
    result.pageNumberStart = start;
    return result;
}

} // namespace

TEST_CASE("a continuous section goes on below the one before") {
    const LayoutState state = laidOut(inSection(
        doc(ending(section(), named('a', 1)), ending(continuous(columned(2)), named('b', 3)), named('c', 4)),
        continuous()));
    CHECK(columnsOn(state) == Texts{"a1 / b1 b2 | b3 / c1 c2", "c3 c4"});
    const std::vector<BodyColumn>& columns = state.pages.at(0)->columns;
    REQUIRE(columns.size() == 4);
    CHECK(columns[0] == BodyColumn{{pt(10), pt(10), pt(100), pt(10)}, 0});
    CHECK(columns[2] == BodyColumn{{pt(65), pt(20), pt(45), pt(20)}, 1});
    CHECK(columns[3] == BodyColumn{{pt(10), pt(40), pt(100), pt(20)}, 2});
    CHECK(state.pages[0]->items.at(3).origin == Point{pt(10), pt(40)});
    CHECK(state.roles.at(0).section == 0);
    CHECK(state.roles.at(0).last == 2);
    CHECK(state.roles.at(1).section == 2);
}

TEST_CASE("a section that does not fit below begins on the next page") {
    // All of it, and the columns above it are balanced still.
    const Document document = inSection(doc(ending(columned(2), named('a', 9)), named('b', 1)), continuous());
    CHECK(columnsOn(document) == Texts{"a1 a2 a3 a4 a5 | a6 a7 a8 a9", "b1"});
    ParagraphProps together = only(&ParagraphProps::keepLinesTogether, true);
    CHECK(columnsOn(inSection(doc(ending(columned(2), named('a', 6)), named('b', 3, together)),
                              continuous())) == Texts{"a1 a2 a3 | a4 a5 a6", "b1 b2 b3"});
    CHECK(columnsOn(inSection(doc(ending(section(), named('a', 3)), named('b', 6)),
                              continuous(columned(2)))) == Texts{"a1 a2 a3 / b1 b2 | b3 b4", "b5 b6 |"});
    // Lines that no column of a low band has room for go on on the next page.
    ParagraphProps props = only(&ParagraphProps::keepWithNext, true);
    CHECK(columnsOn(inSection(doc(ending(section(), named('a', 4)), named('b', 1, props), named('c', 1)),
                              continuous())) == Texts{"a1 a2 a3 a4", "b1 c1"});
    CHECK(columnsOn(inSection(doc(ending(section(), named('a', 4, props)), named('b', 2, together)),
                              continuous())) == Texts{"a1 a2 a3 a4", "b1 b2"});
}

TEST_CASE("space around a continuous section is kept") {
    ParagraphProps props;
    props.spaceBefore = pt(3);
    props.spaceAfter = pt(4);
    const LayoutState state = laidOut(inSection(
        doc(ending(columned(2), named('a', 2, props)), named('b', 1, props)), continuous(columned(2))));
    const std::vector<PlacedFragment>& items = state.pages.at(0)->items;
    REQUIRE(items.size() == 3);
    CHECK(items[0].origin.y == pt(10 + 3));
    CHECK(items[1].origin.y == pt(10)); // the top of a column
    // Below the longer column with its space, and with the own space above.
    CHECK(items[2].origin.y == pt(10 + 3 + 10 + 4 + 3));
}

TEST_CASE("another page size in a continuous section starts a page") {
    const auto withNext = [](const SectionProps& next) {
        return columnsOn(inSection(doc(ending(columned(2), named('a', 2)), named('b', 1)), next));
    };
    CHECK(withNext(continuous()) == Texts{"a1 | a2 / b1"});
    CHECK(withNext(continuous(section(101, 50))) == Texts{"a1 a2 |", "b1"});
    CHECK(withNext(continuous(section(100, 51))) == Texts{"a1 a2 |", "b1"});
    SectionProps turned = section();
    std::swap(turned.pageWidth, turned.pageHeight);
    turned.landscape = true;
    CHECK(withNext(continuous(turned)) == Texts{"a1 a2 |", "b1"});
    // Other margins at the sides count at once, those above and below on the next page.
    SectionProps margins = section();
    margins.marginLeft = pt(30);
    margins.marginTop = pt(20);
    const LayoutState state =
        laidOut(inSection(doc(ending(section(), named('a', 1)), named('b', 6)), continuous(margins)));
    CHECK(columnsOn(state) == Texts{"a1 / b1 b2 b3 b4", "b5 b6"});
    CHECK(state.pages[0]->columns.at(1).rect == Rect{pt(30), pt(20), pt(80), pt(40)});
    CHECK(state.pages[1]->columns.at(0).rect == Rect{pt(30), pt(20), pt(80), pt(40)});
}

TEST_CASE("a section begins on an even or odd page, behind an empty one if it must") {
    const auto numbers = [](const SectionProps& next, int lines = 1) {
        return numbersOf(laidOut(inSection(doc(ending(section(), named('a', lines)), named('b', 6)), next)));
    };
    CHECK(numbers(starting(even, section())) == Numbers{1, 2, 3});
    CHECK(numbers(starting(odd, section())) == Numbers{1, 2, 3, 4});
    CHECK(numbers(starting(even, section()), 6) == Numbers{1, 2, 3, 4, 5});
    CHECK(numbers(starting(odd, section()), 6) == Numbers{1, 2, 3, 4});

    const LayoutState state = laidOut(
        inSection(doc(ending(with(section(), &SectionProps::headerDefault, StoryId{2}), named('a', 1)),
                      named('b', 1), story(StoryKind::Header, p(u"head"))),
                  starting(odd, columned(2))));
    CHECK(columnsOn(state) == Texts{"a1", "", "b1 |"});
    const PageLayout& blank = *state.pages.at(1);
    CHECK(blank.isBlank());
    CHECK(blank.items.empty()); // no header either
    CHECK(blank.start == blank.end);
    CHECK(blank.width == pt(120));
    CHECK(blank.body.rect == Rect{pt(10), pt(10), pt(100), pt(50)});
    CHECK_FALSE(state.pages[0]->isBlank());
    CHECK(shown::header(state, 2).starts_with("head"));
    CHECK(state.roles.at(1).section == 0);
}

TEST_CASE("the first section of a document can begin on an even page") {
    CHECK(numbersOf(laidOut(inSection(doc(named('a', 6)), starting(even, section())))) == Numbers{2, 3});
    CHECK(numbersOf(laidOut(inSection(doc(named('a', 6)), starting(odd, section())))) == Numbers{1, 2});
}

TEST_CASE("page numbers that begin anew") {
    const auto numbers = [](const SectionProps& next) {
        return numbersOf(laidOut(inSection(doc(ending(section(), named('a', 1)), named('b', 6)), next)));
    };
    CHECK(numbers(numbered(5, section())) == Numbers{1, 5, 6});
    // Both sides of a sheet have an even and an odd number.
    CHECK(numbers(numbered(1, starting(odd, section()))) == Numbers{1, 2, 1, 2});
    CHECK(numbers(numbered(6, starting(even, section()))) == Numbers{1, 6, 7});
    // The kind of the page counts more than the number.
    CHECK(numbers(numbered(4, starting(odd, section()))) == Numbers{1, 2, 5, 6});
    // In the middle of a page, the next one counts on from there.
    CHECK(numbers(numbered(5, continuous())) == Numbers{1, 6});
}

TEST_CASE("a page with several sections has the header of the first one") {
    SectionProps first = with(headed(), &SectionProps::headerDefault, StoryId{2});
    SectionProps second = with(continuous(headed()), &SectionProps::headerDefault, StoryId{3});
    second.headerFirst = StoryId{4};
    second.differentFirstPage = true;
    const Document document =
        inSection(doc(ending(first, named('a', 1)), named('b', 12), story(StoryKind::Header, p(u"one")),
                      story(StoryKind::Header, p(u"two")), story(StoryKind::Header, p(u"first"))),
                  second);
    const LayoutState state = laidOut(document);
    REQUIRE(state.pages.size() == 2);
    CHECK(shown::header(state, 0).starts_with("one"));
    // Its first page is the one that it begins on.
    CHECK(shown::header(state, 1).starts_with("two"));
    // It has its first page if it begins there after all.
    const LayoutState pushed =
        laidOut(withBody(document, withParagraph(body(document), {1}, [](Paragraph& each) {
                             const Paragraph full = named('a', 11);
                             each.text = full.text;
                             each.runs = full.runs;
                         })));
    CHECK(shown::header(pushed, 1).starts_with("first"));
}

TEST_CASE("a section can end inside a wrapper or a contents list") {
    for (const bool isWrapper : {true, false}) {
        INFO("in a wrapper: " << isWrapper);
        const Paragraph last = ending(columned(2), named('b', 1));
        const Document document = isWrapper ? doc(wrapper(named('a', 3), wrapper(last)), named('c', 1))
                                            : doc(contents(named('a', 3), last), named('c', 1));
        CHECK(columnsOn(inSection(document, continuous())) == Texts{"a1 a2 | a3 b1 / c1"});
        CHECK(columnsOn(inSection(document, section())) == Texts{"a1 a2 a3 b1 |", "c1"});
    }
    // And what is in one can be of several.
    CHECK(columnsOn(inSection(doc(wrapper(ending(columned(2), named('a', 2)), named('b', 1)), named('c', 1)),
                              continuous())) == Texts{"a1 | a2 / b1 c1"});
}

TEST_CASE("sections without any text that shows") {
    const Paragraph hiddenEnd = hidden(ending(continuous(columned(2)), p(u"x")));
    CHECK(columnsOn(inSection(doc(ending(section(), named('a', 1)), hiddenEnd, named('b', 1)),
                              continuous())) == Texts{"a1 / b1"});
    // Empty paragraphs are lines.
    CHECK(columnsOn(inSection(doc(ending(columned(2), p()), ending(continuous(), p()), named('b', 1)),
                              continuous())) == Texts{" | /  / b1"});
    CHECK(laidOut(inSection(doc(ending(columned(2), p()), hidden(p())), continuous())).isComplete());
}

TEST_CASE("page numbers and references count the empty page") {
    const auto state = settled(withBookmark(
        inSection(doc(ending(section(), p({pageRef(u"there"), r(u" "), countField()})), p({pageField()})),
                  starting(odd, section())),
        u"there", 2));
    CHECK(columnsOn(state.state) == Texts{"3 3", "", "3"});
    CHECK(wrongNumber(state.state).empty());
}
