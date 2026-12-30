#include "layout/placed_floats.h"

#include "support/columns.h"
#include "support/floats.h"
#include "support/notes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Pictures beside the text on pages of 340 by 200 points, with a body of 300 by 140 at 20, 30. A line is 10
// high and holds 60 letters, or 12 words of these tests.

using namespace de;
using namespace de::test;

namespace {

SectionProps wide() {
    SectionProps result;
    result.pageWidth = pt(340);
    result.pageHeight = pt(200);
    result.marginLeft = result.marginRight = pt(20);
    result.marginTop = result.marginBottom = pt(30);
    result.marginHeader = result.marginFooter = pt(5);
    return result;
}
template <class... Parts> Document sheets(Parts... parts) {
    return inSection(doc(std::move(parts)...), wide());
}

// So many words that say which paragraph they are of: "a001 a002 ".
std::u16string words(char16_t name, int count) {
    std::u16string result;
    for (int i = 1; i <= count; ++i) {
        result += name;
        for (int part = 100; part > 0; part /= 10)
            result += static_cast<char16_t>(u'0' + i / part % 10);
        result += u' ';
    }
    return result;
}
Paragraph text(char16_t name, int count) { return p(words(name, count)); }
Paragraph text(char16_t name, int count, Image image) {
    return p({obj(std::move(image)), r(words(name, count))});
}

Image from(FloatOrigin across, FloatOrigin down, Image image) {
    return relaid(std::move(image), [&](FloatLayout& layout) {
        layout.horizontal.origin = across;
        layout.vertical.origin = down;
    });
}
Image aligned(FloatAlignment across, FloatAlignment down, Image image) {
    return relaid(std::move(image), [&](FloatLayout& layout) {
        layout.horizontal.alignment = across;
        layout.vertical.alignment = down;
    });
}
Image onPage(Image image) { return from(FloatOrigin::Page, FloatOrigin::Page, std::move(image)); }

std::string shown(const Rect& rect) {
    std::string result;
    for (const Emu each : {rect.x, rect.y, rect.width, rect.height})
        result += (result.empty() ? "" : " ") + std::to_string(static_cast<int>(toPoints(each)));
    return result;
}
// The place and the size of each float.
Texts floatsOn(const PageLayout& page) {
    Texts result;
    for (const PlacedFloat& each : page.floats)
        result.push_back(shown(each.rect));
    return result;
}
Texts floatsOn(const Document& document, std::size_t page = 0) {
    return floatsOn(*laidOut(document).pages.at(page));
}
// Each line of the body: "30: a001-a009 a010-a012", the height on the page and the first and last word in
// each part.
Texts linesOn(const PageLayout& page) {
    Texts result;
    for (const PlacedFragment& item : page.items)
        for (const PlacedLine& line : item.fragment->lines) {
            std::string next = std::to_string(static_cast<int>(toPoints(item.origin.y + line.y))) + ":";
            for (const LinePart& part : line.line->parts) {
                if (part.kind != LinePart::Kind::Text)
                    continue;
                std::string all;
                for (std::uint32_t i = part.begin; i < part.end; ++i)
                    all += static_cast<char>(item.fragment->content->text[i]);
                next += " " + all.substr(0, 4) + "-" + all.substr(all.size() < 5 ? 0 : all.size() - 5, 4);
            }
            result.push_back(next);
        }
    return result;
}

} // namespace

TEST_CASE("a float stands where its layout says, and no line has it") {
    const auto place = [](Image image) {
        return floatsOn(sheets(text(u'a', 12), text(u'b', 12, std::move(image)))).at(0);
    };
    const Image small = floated(40, 30, WrapMode::InFront, 5, 7);
    CHECK(place(small) == "25 47 40 30"); // from the column at 20 and the paragraph at 40
    CHECK(place(from(FloatOrigin::Character, FloatOrigin::Line, small)) == "25 47 40 30");
    CHECK(place(from(FloatOrigin::Margin, FloatOrigin::Margin, small)) == "25 37 40 30");
    CHECK(place(onPage(small)) == "5 7 40 30");
    using enum FloatAlignment;
    CHECK(place(aligned(Start, Start, onPage(small))) == "0 0 40 30");
    CHECK(place(aligned(Center, Center, onPage(small))) == "150 85 40 30");
    CHECK(place(aligned(End, End, onPage(small))) == "300 170 40 30");
    CHECK(place(aligned(Inside, Outside, onPage(small))) == "0 170 40 30");
    const Image inMargins = from(FloatOrigin::Margin, FloatOrigin::Margin, small);
    CHECK(place(aligned(End, End, inMargins)) == "280 140 40 30");
    CHECK(place(aligned(Center, Center, inMargins)) == "150 85 40 30");
    CHECK(place(aligned(End, Center, from(FloatOrigin::Column, FloatOrigin::Paragraph, small))) ==
          "280 40 40 30");

    const Document document = sheets(text(u'a', 12, small));
    const Ref<PageLayout> page = laidOut(document).pages.at(0);
    CHECK(linesOn(*page) == Texts{"30: a001-a012"});
    CHECK(page->floats.at(0).from == Point{pt(20), pt(30)});
    CHECK(page->floats.at(0).at == Position{get<Paragraph>(body(document), 0).id, 0});
}

TEST_CASE("a float moves up or sideways to stay on the page") {
    const auto place = [](double width, double height, double x, double y) {
        return floatsOn(sheets(text(u'a', 3, onPage(floated(width, height, WrapMode::Behind, x, y))))).at(0);
    };
    CHECK(place(40, 30, -10, -10) == "0 0 40 30");
    CHECK(place(40, 30, 320, 190) == "300 170 40 30");
    CHECK(place(400, 300, 10, 10) == "0 0 400 300");
    CHECK(place(5000, 5000, 1e6, -1e6) == "0 0 1584 1584");
}

TEST_CASE("lines go beside a square float, below one over the full width, and through others") {
    const auto lines = [](WrapMode wrap, double x) {
        return linesOn(*laidOut(sheets(text(u'a', 30, floated(100, 15, wrap, x, 0)))).pages.at(0));
    };
    const Texts around{"30: a001-a004 a005-a008", "40: a009-a012 a013-a016", "50: a017-a028",
                       "60: a029-a030"};
    CHECK(lines(WrapMode::Square, 100) == around);
    CHECK(lines(WrapMode::Tight, 100) == around);
    CHECK(lines(WrapMode::Through, 100) == around);
    CHECK(lines(WrapMode::TopAndBottom, 100) == Texts{"45: a001-a012", "55: a013-a024", "65: a025-a030"});
    const Texts straight{"30: a001-a012", "40: a013-a024", "50: a025-a030"};
    CHECK(lines(WrapMode::InFront, 100) == straight);
    CHECK(lines(WrapMode::Behind, 100) == straight);
    // With a distance, which does not move the float.
    const Image apart = relaid(floated(100, 15, WrapMode::Square, 100, 0), [](FloatLayout& layout) {
        layout.distanceLeft = pt(20);
        layout.distanceBottom = pt(10);
    });
    const Document document = sheets(text(u'a', 30, apart));
    CHECK(floatsOn(document) == Texts{"120 30 100 15"});
    CHECK(linesOn(*laidOut(document).pages.at(0)) == Texts{"30: a001-a003 a004-a007",
                                                           "40: a008-a010 a011-a014",
                                                           "50: a015-a017 a018-a021", "60: a022-a030"});
}

TEST_CASE("a float that covers text above it begins the page again and stays in its place") {
    // Anchored in the second paragraph, but at the top of the margins.
    const Image high = from(FloatOrigin::Column, FloatOrigin::Margin, floated(200, 20));
    const Ref<PageLayout> page = laidOut(sheets(text(u'a', 24), text(u'b', 12, high))).pages.at(0);
    CHECK(floatsOn(*page) == Texts{"20 30 200 20"});
    CHECK(linesOn(*page) ==
          Texts{"30: a001-a004", "40: a005-a008", "50: a009-a020", "60: a021-a024", "70: b001-b012"});
    // From its own paragraph: 10 points above where that was before it was pushed down.
    const Ref<PageLayout> up =
        laidOut(sheets(text(u'a', 24), text(u'b', 12, floated(200, 20, WrapMode::Square, 0, -10))))
            .pages.at(0);
    CHECK(floatsOn(*up) == Texts{"20 40 200 20"});
    CHECK(linesOn(*up) ==
          Texts{"30: a001-a012", "40: a013-a016", "50: a017-a020", "60: a021-a024", "70: b001-b012"});
    CHECK(up->floats.at(0).from == Point{pt(20), pt(50)});
}

TEST_CASE("a float near the end of a page can push its own place in the text to the next one") {
    // 12 lines, then a paragraph whose picture is moved up to stay on the page.
    const Document document = sheets(text(u'a', 12 * 12), text(u'b', 24, floated(300, 60)), text(u'c', 1));
    const LayoutState state = laidOut(document);
    REQUIRE(state.pages.size() == 2);
    CHECK(floatsOn(*state.pages[0]) == Texts{"20 140 300 60"});
    CHECK(linesOn(*state.pages[0]).size() == 11);
    CHECK(state.pages[1]->floats.empty());
    CHECK(linesOn(*state.pages[1]) ==
          Texts{"30: a133-a144", "40: b001-b012", "50: b013-b024", "60: c001-c001"});
    CHECK(state.pages[1]->start.floats == std::vector{FloatId{get<Paragraph>(body(document), 1).id, 0}});
    CHECK(state.pages[1]->end.floats.empty());
}

TEST_CASE("a float goes to the next page with its paragraph if that moves there anyway") {
    const auto kept = [](std::optional<bool> ParagraphProps::* rule, Paragraph paragraph) {
        paragraph.props = ref(only(rule, true));
        return paragraph;
    };
    // How many lines each page has, and its floats.
    const auto shownOn = [](const Document& document) {
        const LayoutState state = laidOut(document);
        CHECK(FloatsCheck(state).problem() == "");
        std::string result;
        for (const Ref<PageLayout>& page : state.pages) {
            result += std::to_string(linesOn(*page).size());
            for (const std::string& each : floatsOn(*page))
                result += " (" + each + ")";
            result += "; ";
        }
        return result;
    };
    const auto lines = [](char16_t name, int count) { return text(name, 12 * count); };
    const Image image = floated(100, 40);
    const Paragraph five = text(u'b', 60, image); // 7 lines beside the picture
    SECTION("for its last lines") {
        CHECK(shownOn(sheets(lines(u'a', 13), kept(&ParagraphProps::widowControl, five))) ==
              "13; 7 (20 30 100 40); ");
    }
    SECTION("as its lines stay together") {
        CHECK(shownOn(sheets(lines(u'a', 11), kept(&ParagraphProps::keepLinesTogether, five))) ==
              "11; 7 (20 30 100 40); ");
    }
    SECTION("to stay with the next one, or two") {
        const Paragraph below = kept(&ParagraphProps::keepLinesTogether, lines(u'c', 5));
        const Paragraph with = kept(&ParagraphProps::keepWithNext, text(u'b', 5, image));
        CHECK(shownOn(sheets(lines(u'a', 11), with, below)) == "11; 7 (20 30 100 40); ");
        CHECK(shownOn(sheets(lines(u'a', 9), with, with, below)) == "9; 8 (20 30 100 40) (20 40 100 40); ");
        // Nothing but a chain that is longer than a page.
        std::vector<Block> chain;
        for (std::uint64_t i = 0; i < 40; ++i) {
            Paragraph next = with;
            next.id = {100 + i};
            chain.push_back(block(std::move(next)));
        }
        const LayoutState state = laidOut(inSection(withBody(doc(p()), BlockList(chain)), wide()));
        FloatsCheck check(state);
        CHECK(check.problem() == "");
        CHECK(check.all == 40);
        CHECK(state.pages.size() < 40);
    }
    SECTION("for the room of a note") {
        const Paragraph noted = p({obj(image), noteRef(1), r(words(u'b', 5))});
        CHECK(shownOn(withNotes(sheets(lines(u'a', 12), noted), {5})) == "12; 6 (20 30 100 40); ");
    }
    SECTION("to the next column, also if the columns are as low as they can be") {
        SectionProps two = wide();
        two.columnCount = 2;
        two.columnSpacing = pt(20); // 14 lines of 5 words
        Paragraph low = kept(&ParagraphProps::keepLinesTogether, text(u'b', 20, floated(60, 20)));
        CHECK(shownOn(inSection(doc(text(u'a', 60), low), two)) == "17 (180 30 60 20); ");
        low.mark.sectionBreak = ref(two);
        CHECK(shownOn(inSection(doc(text(u'a', 60), low, lines(u'c', 2)), continuous(wide()))) ==
              "19 (180 30 60 20); ");
        CHECK(shownOn(withNotes(inSection(doc(p({noteRef(1), r(words(u'a', 55))}), low, lines(u'c', 2)),
                                          continuous(wide())),
                                {3})) == "21 (180 40 60 20); ");
    }
}

TEST_CASE("a float that leaves no room on its page has it alone") {
    const LayoutState state = laidOut(sheets(text(u'a', 3, onPage(floated(340, 200))), text(u'b', 2)));
    REQUIRE(state.pages.size() == 2);
    CHECK(linesOn(*state.pages[0]).empty());
    CHECK(floatsOn(*state.pages[0]) == Texts{"0 0 340 200"});
    CHECK_FALSE(state.pages[0]->isBlank());
    CHECK(linesOn(*state.pages[1]) == Texts{"30: a001-a003", "40: b001-b002"});
    CHECK(state.pages[1]->floats.empty());
}

TEST_CASE("the order of floats is that of their layout, those behind the text first") {
    const auto ordered = [](std::uint32_t order, WrapMode wrap, double x) {
        return relaid(floated(40, 30, wrap, x, 0),
                      [order](FloatLayout& layout) { layout.stackOrder = order; });
    };
    Paragraph all = p({obj(ordered(3, WrapMode::InFront, 0)), obj(ordered(9, WrapMode::Behind, 1)),
                       obj(ordered(1, WrapMode::Square, 2)), obj(ordered(2, WrapMode::Behind, 3)),
                       obj(ordered(3, WrapMode::InFront, 4)), r(u"text")});
    const LayoutState state = laidOut(sheets(std::move(all)));
    const FloatStack stack = stackOf(*state.pages.at(0));
    std::vector<double> found;
    found.reserve(stack.all.size());
    for (const PlacedFloat* each : stack.all)
        found.push_back(toPoints(each->rect.x) - 20);
    CHECK(found == std::vector<double>{3, 1, 2, 0, 4});
    CHECK(stack.firstInFront == 2);
}

TEST_CASE("notes stay below the floats of their column, and the page knows those before the notes") {
    // The picture ends 20 points above the end of the body: room for the line of the note, not for two.
    const auto shownWith = [](int lines, double height) {
        const Paragraph first =
            p({noteRef(1), obj(from(FloatOrigin::Column, FloatOrigin::Margin, floated(100, height))),
               r(words(u'a', 5))});
        return notesIn(laidOut(withNotes(sheets(text(u'x', 1), first), {lines})));
    };
    CHECK(shownWith(1, 120) == Texts{"x001  a001 a002 a003 a004 a005  ~ 1:A1"});
    CHECK(shownWith(2, 110) == Texts{"x001  a001 a002 a003 a004 a005  ~ 1:A1 A2"});
    // Then the line with the reference goes to the next page, and the picture stays.
    CHECK(shownWith(2, 120) == Texts{"x001 ", "a001 a002 a003 a004 a005  ~ 1:A1 A2"});
}

TEST_CASE("the rest of a note leaves room for a float in the first line of its column") {
    // Two columns of 140 points. The first one can begin the page again for as many floats as a page can, so
    // that the float of the second one has to be known before the rest of the note takes its room.
    SectionProps two = wide();
    two.columnCount = 2;
    two.columnSpacing = pt(20);
    for (const std::size_t before : {std::size_t{0}, static_cast<std::size_t>(PageFloats::mostRestarts)}) {
        std::vector<Piece> pieces;
        pieces.reserve(before + 2);
        for (std::size_t i = 0; i < before; ++i) {
            const std::size_t line = i / 2;
            pieces.push_back(obj(from(
                FloatOrigin::Column, FloatOrigin::Margin,
                floated(10, 5, WrapMode::Square, i % 2 == 0 ? 0 : 130, 10 * static_cast<double>(line)))));
        }
        pieces.push_back(noteRef(1));
        const Paragraph below = text(u'b', 60, floated(60, 60));
        pieces.push_back(obj(Break{BreakKind::Column}));
        const LayoutState state =
            laidOut(withNotes(inSection(doc(text(u'a', 45), p(pieces), below), two), {40}));
        const PageLayout& page = *state.pages.at(0);
        INFO(before << " floats, " << page.floats.size());
        CHECK(page.floats.size() == before + 1);
        REQUIRE(page.notes.size() == 2);
        CHECK(page.notes[1].isBegun);
        CHECK(page.notes[1].rect.y >= pt(90));
    }
}

TEST_CASE("floats in columns take room in every column that they touch") {
    SectionProps two = wide();
    two.columnCount = 2;
    two.columnSpacing = pt(20); // of 140 points: 28 letters
    // Over the end of the first column into the second one.
    const Document document = inSection(doc(text(u'a', 100, floated(100, 20, WrapMode::Square, 90, 0))), two);
    const Ref<PageLayout> page = laidOut(document).pages.at(0);
    CHECK(floatsOn(*page) == Texts{"110 30 100 20"});
    const Texts lines = linesOn(*page);
    CHECK(lines.at(0) == "30: a001-a003");
    CHECK(lines.at(2) == "50: a007-a011");
    CHECK(lines.at(14) == "30: a067-a070");
    CHECK(page->items.at(1).fragment->lines.at(0).line->parts.at(0).x == pt(30));
    CHECK(lines.at(16) == "50: a075-a079");
}

TEST_CASE("rows of tables go below a float that they would touch") {
    const auto table = [] { return fixedTable({150, 150}, row(cell(p(u"one")), cell(p(u"two")))); };
    const Ref<PageLayout> page =
        laidOut(sheets(text(u'a', 1, floated(100, 35)), table(), text(u'b', 1))).pages.at(0);
    CHECK(linesOn(*page).at(0) == "30: a001-a001");
    CHECK(toPoints(page->cells.at(0).rect.y) == 65);
}

// ---- In cells, headers and footers ----

namespace {

Document inCell(Paragraph paragraph, const SectionProps& section = wide()) {
    return inSection(doc(fixedTable({200, 100}, row(cell(std::move(paragraph)), cell(p(u"z"))))), section);
}

} // namespace

TEST_CASE("a float in a cell stays there and makes the cell higher") {
    const Ref<PageLayout> page = laidOut(inCell(text(u'a', 10, floated(80, 60)))).pages.at(0);
    CHECK(floatsOn(*page) == Texts{"20 30 80 60"});
    CHECK(linesOn(*page) == Texts{"30: a001-a005", "40: a006-a010", "30: z-z"});
    CHECK(toPoints(page->cells.at(0).rect.height) == 60);
    CHECK(page->floats.at(0).cell == 0);
    CHECK(page->floats.at(0).from == Point{pt(20), pt(30)});
    // Not out of its sides, nor above its paragraph; one that takes no room may.
    CHECK(floatsOn(inCell(text(u'a', 1, floated(80, 20, WrapMode::Square, 150, -20)))) ==
          Texts{"140 30 80 20"});
    CHECK(floatsOn(inCell(text(u'a', 1, onPage(floated(80, 20, WrapMode::Square, 10, 90))))) ==
          Texts{"30 120 80 20"});
    CHECK(floatsOn(inCell(text(u'a', 1, floated(80, 20, WrapMode::InFront, 150, -20)))) ==
          Texts{"170 10 80 20"});
}

TEST_CASE("a cell goes on on the next page with the line of a float that has no room") {
    // 90 points below the start of the paragraph, where the page has 50 left.
    const Paragraph all =
        p({r(words(u'a', 72)), obj(floated(80, 60, WrapMode::Square, 0, 90)), r(words(u'b', 8))});
    const LayoutState state = laidOut(inCell(all)); // lines of 8 words
    REQUIRE(state.pages.size() == 2);
    CHECK(state.pages[0]->floats.empty());
    CHECK(linesOn(*state.pages[0]).size() == 10); // and that of the other cell
    CHECK(floatsOn(*state.pages[1]) == Texts{"20 120 80 60"});
    CHECK(linesOn(*state.pages[1]) == Texts{"30: b001-b008"});
    // One that no page has room for is placed where it must be.
    const LayoutState high = laidOut(inCell(text(u'a', 10, floated(80, 400))));
    CHECK(high.pages.size() == 1);
    CHECK(floatsOn(*high.pages[0]) == Texts{"20 0 80 400"});
}

TEST_CASE("floats of headers and footers stand where they say on the page, and only their text gives way") {
    SectionProps section = wide();
    section.headerDefault = StoryId{2};
    section.footerDefault = StoryId{3};
    const auto with = [&](const Image& header, const Image& footer) {
        return inSection(doc(text(u'a', 20), story(StoryKind::Header, text(u'h', 3), text(u'i', 3, header)),
                             story(StoryKind::Footer, text(u'f', 3, footer))),
                         section);
    };
    const Ref<PageLayout> page =
        laidOut(with(onPage(floated(100, 50)),
                     aligned(FloatAlignment::End, FloatAlignment::End, onPage(floated(100, 40)))))
            .pages.at(0);
    CHECK(floatsOn(*page) == Texts{"0 0 100 50", "240 160 100 40"});
    CHECK(linesOn(*page) ==
          Texts{"30: a001-a012", "40: a013-a020", "5: h001-h003", "15: i001-i003", "185: f001-f003"});
    // Beside the picture, both lines of the header, although its place is in the second one.
    CHECK(page->items.at(1).fragment->lines.at(0).line->parts.at(0).x == pt(80));
    CHECK(page->body.rect == Rect{pt(20), pt(30), pt(300), pt(140)});
    CHECK(page->floats.at(1).region == RegionKind::Footer);
}

TEST_CASE("a float in a header row is on each page that repeats it") {
    std::vector<Row> rows;
    Row header = row(cell(p({obj(floated(50, 30)), r(u"head")})));
    RowProps props = *header.props;
    props.repeatAsHeader = true;
    header.props = ref(props);
    rows.push_back(header);
    for (int i = 0; i < 20; ++i)
        rows.push_back(row(cell(text(u'a', 1))));
    Table all = fixedTable({200}, rows.front());
    for (std::size_t i = 1; i < rows.size(); ++i)
        all.rows.push_back(ref(rows[i]));
    const LayoutState state = laidOut(sheets(all));
    REQUIRE(state.pages.size() == 2);
    CHECK(floatsOn(*state.pages[0]) == Texts{"20 30 50 30"});
    CHECK(floatsOn(*state.pages[1]) == Texts{"20 30 50 30"});
    CHECK_FALSE(state.pages[0]->floats[0].isRepeated);
    CHECK(state.pages[1]->floats[0].isRepeated);
}

TEST_CASE("the rest of a paragraph is on a page once when its columns are made as low as they can be") {
    // One word is in a line of the first column and two are in one of the second, with five lines in each.
    // The paragraph stays together, so no trial with less room takes a part of it into the first column. The
    // float is in the margin of the page, but lines look for it.
    SectionProps props = continuous(columned(2));
    props.unequalColumns = std::vector<Column>{{pt(20), pt(5)}, {pt(45), pt(0)}};
    Paragraph lines = p({r(words(u'a', 20)), obj(floated(5, 10, WrapMode::Square, 400))});
    lines.props = ref(only(&ParagraphProps::keepLinesTogether, true));
    const LayoutState state = laidOut(inSection(doc(ending(props, lines), p(u"c")), props));
    std::string all;
    for (const std::string& page : columnsOn(state))
        all += page;
    std::erase(all, ' ');
    CHECK(all == "a001a002a003a004a005|a006a007a008a009a010a011a012a013a014a015"
                 "a016a017a018a019a020|c|");
}

// ---- That it ends ----

TEST_CASE("however many floats a page has, all of them are placed once and the text goes on") {
    const auto check = [](const Document& document, std::size_t floats) {
        const LayoutState state = laidOut(document);
        std::size_t found = 0;
        std::string all;
        for (const Ref<PageLayout>& page : state.pages) {
            found += page->floats.size();
            all += shown::columns(*page);
        }
        CHECK(found == floats);
        CHECK(state.pages.size() <= floats + 3);
        std::erase(all, ' ');
        return all;
    };
    const auto many = [](std::size_t count, const auto& make) {
        std::vector<Block> result;
        std::string expected;
        for (std::size_t i = 0; i < count; ++i) {
            Paragraph next = text(u'a', 3, make(i));
            next.id = {1000 + i};
            result.push_back(block(std::move(next)));
            expected += "a001a002a003";
        }
        return std::pair(inSection(withBody(doc(p()), BlockList(result)), wide()), expected);
    };
    const auto at = [](std::size_t i) { return static_cast<double>(i); };
    // Each over the start of the page, one below the other, all as large as the page, in one paragraph.
    const auto [first, text1] = many(60, [&](std::size_t i) {
        return from(FloatOrigin::Column, FloatOrigin::Margin, floated(50, 10, WrapMode::Square, at(i), 0));
    });
    CHECK(check(first, 60) == text1);
    const auto [second, text2] = many(60, [&](std::size_t) { return floated(300, 45); });
    CHECK(check(second, 60) == text2);
    const auto [third, text3] = many(20, [&](std::size_t) { return onPage(floated(5000, 5000)); });
    CHECK(check(third, 20) == text3);
    std::vector<Piece> pieces;
    pieces.reserve(501);
    for (std::size_t i = 0; i < 500; ++i)
        pieces.push_back(obj(floated(30, 3, WrapMode::Square, at(i % 9) * 30, at(i))));
    pieces.push_back(r(words(u'b', 40)));
    CHECK(check(sheets(p(pieces)), 500).size() == 160);
}
