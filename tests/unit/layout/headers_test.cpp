#include "support/headers.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using shown::footer;
using shown::header;

constexpr StoryKind top = StoryKind::Header, bottom = StoryKind::Footer;

Rect rect(double x, double y, double width, double height) { return {pt(x), pt(y), pt(width), pt(height)}; }

// Pages with a header and a footer of so many lines; none for 0.
PageLayout pageWith(int above, int below, SectionProps section = headed()) {
    if (above > 0)
        section.headerDefault = StoryId{2};
    if (below > 0)
        section.footerDefault = StoryId{3};
    return *laidOut(inSection(doc(rows(30), story(top, rows(above)), story(bottom, rows(below))), section))
                .pages.at(0);
}

} // namespace

TEST_CASE("each page of a section shows its header and footer") {
    const LayoutState state =
        laidOut(inSection(doc(rows(30), story(top, p(u"head")), story(bottom, p(u"foot"), p(u"end"))),
                          with(with(headed(), &SectionProps::headerDefault, StoryId{2}),
                               &SectionProps::footerDefault, StoryId{3})));
    REQUIRE(state.pages.size() == 3);
    for (std::size_t page = 0; page < 3; ++page) {
        CHECK(header(state, page) == "head@5");
        CHECK(footer(state, page) == "foot@125 end@135");
        const PageLayout& each = *state.pages[page];
        CHECK(each.header == Region{RegionKind::Header, rect(10, 5, 100, 10), {2}});
        CHECK(each.footer == Region{RegionKind::Footer, rect(10, 125, 100, 20), {3}});
        CHECK(each.body == Region{RegionKind::Body, rect(10, 20, 100, 105)});
    }
}

TEST_CASE("a page without a header or footer has only its body") {
    const PageLayout page = pageWith(0, 0);
    CHECK(page.header.story == StoryId{});
    CHECK(page.footer.story == StoryId{});
    CHECK(page.body.rect == rect(10, 20, 100, 110));
    // Nor does one whose story is not there, or is another kind of story.
    for (const std::uint64_t id : {1U, 3U, 99U}) {
        const LayoutState state =
            laidOut(inSection(doc(p(u"x"), story(top, p(u"head")), story(bottom, p(u"foot"))),
                              with(headed(), &SectionProps::headerDefault, StoryId{id})));
        CHECK(header(state, 0).empty());
    }
}

TEST_CASE("a section shows its own header, or that of the section before") {
    const LayoutState state = laidOut(
        inSection(doc(ending(with(headed(), &SectionProps::headerDefault, StoryId{2}), p(u"a")),
                      ending(with(headed(), &SectionProps::headerDefault, StoryId{3}), p(u"b")), p(u"c"),
                      story(top, p(u"one")), story(top, p(u"two")), story(bottom, p(u"foot"))),
                  with(headed(), &SectionProps::footerDefault, StoryId{4})));
    REQUIRE(state.pages.size() == 3);
    CHECK(header(state, 0) == "one@5");
    CHECK(header(state, 1) == "two@5");
    CHECK(header(state, 2) == "two@5");
    CHECK(footer(state, 1).empty());
    CHECK(footer(state, 2) == "foot@135");
}

TEST_CASE("the first page of a section, and even pages, can have others") {
    SectionProps section = with(headed(), &SectionProps::headerDefault, StoryId{2});
    section.headerFirst = StoryId{3};
    section.headerEven = StoryId{4};
    const Document document = inSection(doc(ending(section, rows(40)), rows(30), story(top, p(u"usual")),
                                            story(top, p(u"first")), story(top, p(u"even"))),
                                        headed());
    const auto headers = [](const Document& each) {
        const LayoutState state = laidOut(each);
        std::vector<std::string> result;
        result.reserve(state.pages.size());
        for (std::size_t page = 0; page < state.pages.size(); ++page)
            result.push_back(header(state, page));
        return result;
    };
    const auto differentFirst = [&](Document each) {
        each = withBody(each, withParagraph(body(each), {1}, [](Paragraph& last) {
                            last.mark.sectionBreak =
                                ref(with(*last.mark.sectionBreak, &SectionProps::differentFirstPage, true));
                        }));
        return each;
    };
    using Headers = std::vector<std::string>;
    const std::string usual = "usual@5", first = "first@5", even = "even@5";
    CHECK(headers(document) == Headers(7, usual));
    CHECK(headers(withEvenPages(document)) == Headers{usual, even, usual, even, usual, even, usual});
    // The second section does not ask for another first page.
    CHECK(headers(differentFirst(document)) == Headers{first, usual, usual, usual, usual, usual, usual});
    CHECK(headers(withEvenPages(differentFirst(document))) ==
          Headers{first, even, usual, even, usual, even, usual});
    // A page that has no such story shows nothing, and not the usual one.
    SectionProps bare = with(headed(), &SectionProps::headerDefault, StoryId{2});
    bare.differentFirstPage = true;
    CHECK(headers(withEvenPages(inSection(doc(rows(30), story(top, p(u"usual"))), bare))) ==
          Headers{"", "", usual});
}

TEST_CASE("a tall header moves the body down, and a tall footer up") {
    CHECK(pageWith(1, 1).body.rect == rect(10, 20, 100, 110));
    const PageLayout tall = pageWith(4, 3);
    CHECK(tall.header.rect == rect(10, 5, 100, 40));
    CHECK(tall.body.rect == rect(10, 45, 100, 70));
    CHECK(tall.footer.rect == rect(10, 115, 100, 30));
    CHECK(tall.items.front().fragment->lines.size() == 7);
    CHECK_FALSE(tall.header.isCut);
    CHECK(shown::in(tall, RegionKind::Footer) == "x@115 x@125 x@135");
}

TEST_CASE("the body keeps a third of the page, and what does not fit in a header is cut off") {
    // The margin below has 20 points, and the body 50.
    const PageLayout header = pageWith(9, 0);
    CHECK(header.body.rect == rect(10, 80, 100, 50));
    CHECK(header.header.rect == rect(10, 5, 100, 75));
    CHECK(header.header.isCut);
    const PageLayout footer = pageWith(0, 9);
    CHECK(footer.body.rect == rect(10, 20, 100, 50));
    CHECK(footer.footer.rect == rect(10, 70, 100, 75));
    CHECK(footer.footer.isCut);
    CHECK(shown::in(footer, RegionKind::Footer).starts_with("x@70 x@80"));
    // Both share what there is, and one that needs less leaves the rest to the other.
    const PageLayout both = pageWith(40, 40);
    CHECK(both.body.rect == rect(10, 50, 100, 50));
    const PageLayout one = pageWith(40, 3);
    CHECK(one.body.rect == rect(10, 65, 100, 50));
    CHECK_FALSE(one.footer.isCut);
    CHECK(pageWith(3, 40).body.rect == rect(10, 35, 100, 50));
    // Margins that leave less than a third themselves stay as they are.
    CHECK(
        pageWith(40, 40,
                 with(with(headed(), &SectionProps::marginTop, pt(60)), &SectionProps::marginBottom, pt(60)))
            .body.rect == rect(10, 60, 100, 30));
}

TEST_CASE("a negative margin keeps the body in its place, and the header out of it") {
    const PageLayout page = pageWith(
        4, 4, with(with(headed(), &SectionProps::marginTop, pt(-20)), &SectionProps::marginBottom, pt(-20)));
    CHECK(page.body.rect == rect(10, 20, 100, 110));
    CHECK(page.header.rect == rect(10, 5, 100, 15));
    CHECK(page.header.isCut);
    CHECK(page.footer.rect == rect(10, 130, 100, 15));
    CHECK(page.footer.isCut);
}

TEST_CASE("a header holds tables and all else that the body does") {
    const LayoutState state = laidOut(inSection(
        doc(fixedTable({30, 30}, row(cell(p(u"a")), cell(p(u"b")))), rows(1),
            story(top, tableOf(ruled(), {40, 40}, row(cell(rows(3)), cell(p(u"two")))), opaque(), p(u"end"))),
        with(headed(), &SectionProps::headerDefault, StoryId{2})));
    const PageLayout& page = *state.pages.at(0);
    // Two borders of 2 points, three lines, a box of three lines, and one more.
    CHECK(header(state, 0) == "x@7 x@17 x@27 two@7 @39 end@69");
    CHECK(page.body.rect.y == pt(79));
    const auto regionsOf = [](const auto& list) {
        std::vector<RegionKind> result;
        result.reserve(list.size());
        for (const auto& each : list)
            result.push_back(each.region);
        return result;
    };
    using enum RegionKind;
    CHECK(regionsOf(page.cells) == std::vector{Body, Body, Header, Header});
    CHECK(page.items.at(3).cell == 2);
    CHECK(page.lines.size() >= 5);
    CHECK(std::ranges::all_of(regionsOf(page.lines), [](RegionKind each) { return each == Header; }));
}

TEST_CASE("a page number in a header is that of the page, in the format of its section") {
    const auto number = [](const std::u16string& switches = {}) {
        return field(FieldKind::Page, u" PAGE " + switches, {}, u"old");
    };
    SectionProps roman = with(headed(), &SectionProps::headerDefault, StoryId{2});
    roman.pageNumberFormat = NumberFormat::LowerRoman;
    SectionProps counted = headed();
    counted.pageNumberStart = 9;
    const Document document =
        inSection(doc(ending(roman, rows(30)), rows(20),
                      story(top, p({r(u"p "), number(), r(u" "), number(u"\\* ALPHABETIC"), r(u" "),
                                    number(u"\\* MERGEFORMAT"), r(u" "), number(u"\\# 00")}))),
                  counted);
    const LayoutState state = laidOut(document);
    REQUIRE(state.pages.size() == 5);
    CHECK(header(state, 0) == "p i A i old@5");
    CHECK(header(state, 2) == "p iii C iii old@5");
    CHECK(header(state, 3) == "p 9 I 9 old@5");
    CHECK(header(state, 4) == "p 10 J 10 old@5");
    CHECK(state.roles.at(4) == LayoutState::Role{1, 1, 10, PagePart::Default});
}
