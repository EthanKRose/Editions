#include "support/page_numbers.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Page numbers and references to pages. A body holds five lines of 20 letters.

using namespace de;
using namespace de::test;

namespace {

// The text of all lines of a page, one behind another.
std::string textOn(const LayoutState& state, std::size_t page, RegionKind region = RegionKind::Body) {
    std::string result;
    for (const PlacedFragment& item : state.pages.at(page)->items)
        if (item.region == region)
            for (const PlacedLine& line : item.fragment->lines)
                for (const char16_t c : std::u16string_view(item.fragment->content->text)
                                            .substr(line.line->begin, line.line->end - line.line->begin))
                    result += static_cast<char>(c);
    return result;
}

// A paragraph that fills this many pages.
Paragraph filled(int count) { return rows(count * 5); }

// The document with a bookmark on the first letter of the paragraph.
Document marked(const Document& document, const std::u16string& name, std::uint64_t block) {
    return withBookmark(document, name, {{block}, 0}, {{block}, 1});
}

} // namespace

TEST_CASE("page fields show the page they are on, and how many there are, in the format they ask for") {
    SectionProps roman = section();
    roman.pageNumberFormat = NumberFormat::UpperRoman;
    roman.pageNumberStart = 4;
    const auto fields = [] {
        return p({pageField(), r(u" "), pageField(u"\\* alphabetic"), r(u" "), pageField(u"\\* CardText"),
                  r(u" "), countField(), r(u" "), countField(u"\\* ROMAN")});
    };
    const Settled shown =
        settled(inSection(doc(filled(2), ending(section(), fields()), filled(1), fields()), roman));
    REQUIRE(shown.state.pages.size() == 5);
    CHECK(textOn(shown.state, 2) == "3 c three 5 V");
    CHECK(textOn(shown.state, 4) == "V e five 5 V");
    CHECK(shown.passes == 2);
}

TEST_CASE("a page field shows the page of the line it is on") {
    std::vector<Piece> pieces;
    for (int i = 0; i < 12; ++i) {
        pieces.push_back(pageField());
        pieces.push_back(r(u"\n"));
    }
    const LayoutState state = settled(pages(p(pieces))).state;
    REQUIRE(state.pages.size() == 3);
    CHECK(textOn(state, 0) == "1\n1\n1\n1\n1\n");
    CHECK(textOn(state, 1) == "2\n2\n2\n2\n2\n");
    // The same in a row that goes on.
    const LayoutState table = settled(pages(fixedTable({50, 50}, row(cell(p(u"a")), cell(p(pieces)))))).state;
    CHECK(textOn(table, 0) == "a1\n1\n1\n1\n1\n");
    CHECK(textOn(table, 1) == "2\n2\n2\n2\n2\n");
    // In a cell that goes on beside other rows.
    const auto merged = [](VerticalMerge merge, Cell cell) {
        return with(only(&CellProps::verticalMerge, merge), std::move(cell));
    };
    const LayoutState beside =
        settled(pages(fixedTable({50, 50}, row(merged(VerticalMerge::Start, cell(p(pieces))), cell(rows(3))),
                                 row(merged(VerticalMerge::Continue, cell(p())), cell(rows(2))),
                                 row(merged(VerticalMerge::Continue, cell(p())), cell(p(u"b"))))))
            .state;
    CHECK(textOn(beside, 1) == "2\n2\n2\n2\n2\nb");
}

TEST_CASE("a reference shows the page of its target in the format of the section there") {
    SectionProps roman = section();
    roman.pageNumberFormat = NumberFormat::LowerRoman;
    Document document = inSection(doc(ending(section(), p({pageRef(u"near"), r(u" "), pageRef(u"FAR", u"\\h"),
                                                           r(u" "), pageRef(u"far", u"\\* Arabic")})),
                                      p(u"near"), filled(2), p(u"far")),
                                  roman);
    document = marked(marked(document, u"near", 2), u"far", 4);
    CHECK(textOn(settled(document).state, 0) == "ii iv 4");
    // The place in the paragraph counts.
    document = withBookmark(pages(p({pageRef(u"in")}), rows(12)), u"in", {{2}, 18}, {{2}, 19});
    CHECK(textOn(settled(document).state, 0).starts_with('3'));
}

TEST_CASE("a reference to hidden text in a table shows the page where the row begins") {
    // The first page is full before the row. In the second table it goes on over the next one.
    for (const int count : {1, 7}) {
        Document document =
            pages(p({pageRef(u"t")}), rows(4),
                  fixedTable({50, 50}, row(cell(hidden(p(u"t")), rows(count)), cell(p(u"b")))));
        for (const auto& [id, paragraph] : paragraphsOf(document))
            if (paragraph->text == u"t")
                document = marked(document, u"t", id.value);
        const LayoutState state = settled(document).state;
        CHECK(state.pages.size() == (count == 1 ? 2 : 3));
        CHECK(textOn(state, 0) == "2x\nx\nx\nx");
    }
}

TEST_CASE("a page field without a value shows what was saved") {
    Field locked;
    locked.spec = {FieldKind::Page, u" PAGE ", {}, true};
    locked.cached = slice({r(u"L")});
    Document document = pages(
        p({pageRef(u"none", {}, u"7"), r(u"\n"), pageRef(u"none", {}, u""), r(u"\n"), pageRef(u"at", u"\\p"),
           r(u" "), pageField(u"\\# 000"), r(u" "), obj(locked), r(u" "), pageRef(u"head", {}, u"h")}),
        p(u"x"), story(StoryKind::Header, p(u"head")));
    document = marked(marked(document, u"at", 2), u"head", 3);
    const LayoutState state = settled(document).state;
    const std::string missing = narrow(missingReference);
    CHECK(textOn(state, 0) == "7\n" + missing + "\n9 9 L hx");
    const InlineContent& content = *state.pages[0]->items.at(0).fragment->content;
    CHECK(content.fields.at(0).missingTarget);
    CHECK(content.looks.front().missingTarget);
    CHECK_FALSE(content.fields.at(2).missingTarget);
    CHECK_FALSE(content.fields.at(5).missingTarget);
}

TEST_CASE("headers show the count and references too") {
    SectionProps props = section();
    props.marginHeader = 0;
    props.headerDefault = StoryId{2};
    const Document document =
        marked(inSection(doc(filled(11), p(u"end"),
                             story(StoryKind::Header, p({r(u"P "), pageField(), r(u" of "), countField(),
                                                         r(u" to "), pageRef(u"end")}))),
                         props),
               u"end", 2);
    const Settled shown = settled(document);
    REQUIRE(shown.state.pages.size() == 12);
    CHECK(textOn(shown.state, 2, RegionKind::Header) == "P 3 of 12 to 12");
    CHECK(shown.passes == 2);
    // The document has the old numbers.
    CHECK(shown.state.document.stories == document.stories);
    CHECK(std::get<Ref<Field>>(paragraphsOf(document).at({3})->objects.at(1))->cached.text == u"9");
}

TEST_CASE("a reference that grows from 9 to 10 can move its own target") {
    // With one digit the target is the last line of page 9, with two it is on page 10. Both are right.
    const std::u16string full = u"xxxxxxxxx xxxxxxxxx";
    const auto document = [&full](const std::u16string& saved) {
        return marked(pages(filled(8), rows(3), p({r(full), pageRef(u"t", {}, saved)}), p(u"target")), u"t",
                      4);
    };
    const Settled nine = settled(document(u"9")), ten = settled(document(u"10"));
    CHECK(nine.passes == 2); // the value takes the place of the saved text
    CHECK(nine.state.pages.size() == 9);
    CHECK(wrongNumber(nine.state).empty());
    CHECK(ten.state.pages.size() == 10);
    CHECK(wrongNumber(ten.state).empty());
    // And so can a count.
    const auto counted = [&full](const std::u16string& saved) {
        return settled(pages(filled(8), rows(3), p({r(full), countField({}, saved)}), p(u"x"))).state;
    };
    CHECK(counted(u"9").pages.size() == 9);
    CHECK(counted(u"10").pages.size() == 10);
    CHECK(wrongNumber(counted(u"10")).empty());
}

TEST_CASE("a reference that flips ends with the number of the final pages") {
    // As a word, 9 is wider than 10: "nine" moves the target to page 10, and "ten" lets it back.
    const Document document =
        marked(pages(filled(8), rows(3),
                     p({r(u"xxxxxxxx xxxxxxxx"), pageRef(u"t", u"\\* CardText", u"nine")}), p(u"target")),
               u"t", 4);
    const Settled shown = settled(document);
    CHECK(shown.passes <= 5);
    REQUIRE(shown.state.pages.size() == 10);
    CHECK(textOn(shown.state, 8).ends_with("ten"));
    CHECK(textOn(shown.state, 9) == "target");
}

TEST_CASE("a count in a header that flips keeps the room of the longer number") {
    // With VIII the header has two lines and the body needs nine pages; with IX one, and eight are enough.
    const Document document = inSection(
        doc(rows(88), story(StoryKind::Header, p({r(u"xxxxxxxx xxxxxxxx "), countField(u"\\* ROMAN")}))),
        with(headed(), &SectionProps::headerDefault, StoryId{2}));
    const Settled shown = settled(document);
    CHECK(shown.passes <= LayoutPasses::most);
    CHECK(shown.state.pages.size() == 9);
    CHECK(shown::header(shown.state, 0) == "xxxxxxxx xxxxxxxx @5 IX@15");
}

TEST_CASE("after five passes the numbers are those of the pages, whatever is still to move") {
    // Each section begins with a reference to the end of the one before. Its second digit takes a line more,
    // which moves the end of this section to a next page, and so on: a pass for each section.
    constexpr std::uint64_t sections = 12;
    const auto name = [](std::uint64_t i) { return u"t" + std::u16string(i, u'i'); };
    std::vector<Block> list;
    for (std::uint64_t i = 1; i <= sections; ++i) {
        SectionProps props = section();
        props.pageNumberStart = 9;
        list.push_back(block(i == 1 ? rows(2) : p({r(u"xxxxxxxxx xxxxxxxxx"), pageRef(name(i - 1))})));
        list.push_back(block(rows(3)));
        list.push_back(block(ending(props, p(u"t"))));
    }
    Document document = withBody(pages(p()), Numberer(1).list(BlockList(list)));
    for (std::uint64_t i = 1; i <= sections; ++i)
        document = marked(document, name(i), 3 * i);
    const Settled shown = settled(document);
    CHECK(shown.passes == 5);
    CHECK(shown.state.pages.size() > sections + 3);
    CHECK(shown.state.pages.size() < 2 * sections); // not all of them have moved
    CHECK(wrongNumber(shown.state).empty());
    // The next version goes on from there.
    FakeShaper shaper;
    FlowCache cache(shaper);
    CHECK(wrongNumber(settled(document, cache, shown.state).state).empty());
}

TEST_CASE("page numbers go on in the next version") {
    const Document document = marked(pages(p({r(u"see "), pageRef(u"t")}), filled(10), p(u"t")), u"t", 3);
    const LayoutState state = settled(document).state;
    CHECK(textOn(state, 0).starts_with("see 11"));
    // The field has another offset now.
    const Document typed = withBody(document, withParagraph(body(document), {1}, [](Paragraph& each) {
                                        each.text.insert(0, u"oh ");
                                        for (Run& run : each.runs)
                                            run.end += 3;
                                    }));
    const DerivedData derived = nextDerivedData(typed, state);
    REQUIRE(derived.value({1}, 7));
    CHECK(derived.value({1}, 7)->text == u"11");
    CHECK(derived.pageValues.size() == 1);
    FakeShaper shaper;
    FlowCache cache(shaper);
    CHECK(settled(typed, cache, state).passes == 1);
}
