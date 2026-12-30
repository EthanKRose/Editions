#include "support/notes.h"

#include "support/page_numbers.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Footnotes on pages with five lines (SPEC 7.5). A line of 9 points stands above the notes of a column.

using namespace de;
using namespace de::test;

namespace {

// Lines "a1", "a2" of which these have references to the notes 1, 2, ...
Paragraph referring(char name, int count, const std::vector<int>& lines) {
    std::vector<Piece> pieces;
    std::uint64_t next = 1;
    for (int i = 1; i <= count; ++i) {
        std::u16string text = i > 1 ? u"\n" : u"";
        text += static_cast<char16_t>(name);
        text += static_cast<char16_t>(u'0' + i);
        pieces.push_back(r(text));
        for (const int line : lines)
            if (line == i)
                pieces.push_back(noteRef(next++));
    }
    return p(pieces);
}
Paragraph referring(const std::u16string& text, std::uint64_t note) { return p({r(text), noteRef(note)}); }

template <class... Parts> Document balanced(const SectionProps& props, Paragraph last, Parts... before) {
    return inSection(doc(std::move(before)..., ending(props, std::move(last)), named('z', 1)), continuous());
}

SectionProps numbered(NoteNumbering numbering, SectionProps result = section()) {
    result.footnotes = numbering;
    return result;
}

} // namespace

TEST_CASE("a note stands at the foot of the page that refers to it, and leaves less room to the text") {
    const LayoutState state = laidOut(withNotes(pages(referring('a', 4, {1})), {1}));
    CHECK(notesIn(state) == Texts{"a1 a2 a3 ~ 1:A1", "a4"});
    const PageLayout& page = *state.pages[0];
    REQUIRE(page.notes.size() == 1);
    CHECK(page.notes[0].rect == Rect{pt(10), pt(50), pt(100), pt(10)});
    CHECK(page.notes[0].story == StoryId{100});
    CHECK(page.columns.at(0).rect == Rect{pt(10), pt(10), pt(100), pt(31)}); // up to the notes
    const PlacedFragment& item = page.items.at(page.notes[0].firstItem);
    CHECK(item.region == RegionKind::Note);
    CHECK(item.origin == Point{pt(10), pt(50)});
    CHECK(item.width == pt(100));
    // The line above it: two inches, or as wide as the column.
    REQUIRE(page.lines.size() == 1);
    CHECK(page.lines[0].region == RegionKind::Note);
    CHECK(page.lines[0].rect.x == pt(10));
    CHECK(page.lines[0].rect.width == pt(100));
    CHECK(page.lines[0].rect.y > pt(41));
    CHECK(page.lines[0].rect.y < pt(50));
    const LayoutState wide =
        laidOut(inSection(withNotes(pages(referring('a', 1, {1})), {1}), section(300, 50)));
    CHECK(wide.pages.at(0)->lines.at(0).rect.width == pt(144));
}

TEST_CASE("a line goes to the next page with its note, and leaves its room empty") {
    const auto at = [](int line) { return notesIn(withNotes(pages(referring('a', 6, {line})), {1})); };
    CHECK(at(1) == Texts{"a1 a2 a3 ~ 1:A1", "a4 a5 a6"});
    CHECK(at(2) == Texts{"a1 a2 a3 ~ 1:A1", "a4 a5 a6"});
    CHECK(at(3) == Texts{"a1 a2 a3 ~ 1:A1", "a4 a5 a6"});
    CHECK(at(4) == Texts{"a1 a2 a3", "a4 a5 a6 ~ 1:A1"});
    CHECK(at(5) == Texts{"a1 a2 a3 a4", "a5 a6 ~ 1:A1"});
    CHECK(at(6) == Texts{"a1 a2 a3 a4 a5", "a6 ~ 1:A1"});
}

TEST_CASE("a note that does not fit is split, and its rest comes first on the next page") {
    // Beside a line of text there is room for three lines of notes.
    CHECK(notesIn(withNotes(pages(referring('a', 3, {1})), {8})) ==
          Texts{"a1 ~ 1:A1 A2 A3..", "a2 ~ ..A4 A5 A6..", "a3 ~ ..A7 A8"});
    // The rest of the note, then the next one.
    CHECK(notesIn(withNotes(pages(referring('a', 4, {1, 2})), {4, 1})) ==
          Texts{"a1 ~ 1:A1 A2 A3..", "a2 a3 ~ ..A4, 2:B1", "a4"});
    // Where the text ends, only notes are left.
    const LayoutState state = laidOut(withNotes(pages(referring('a', 1, {1})), {9}));
    CHECK(notesIn(state) == Texts{"a1 ~ 1:A1 A2 A3..", " ~ ..A4 A5 A6 A7..", " ~ ..A8 A9"});
    CHECK(state.isComplete());
    CHECK(state.pages[1]->width == pt(120));
    CHECK_FALSE(state.pages[1]->isBlank());
    CHECK(state.pages[1]->start.block == BlockId{});
    CHECK(state.pages[2]->end.isEnd());
    CHECK_FALSE(state.pages[1]->end.isEnd());
}

TEST_CASE("a note of two lines is not split") {
    CHECK(notesIn(withNotes(pages(referring('a', 3, {3})), {2})) == Texts{"a1 a2", "a3 ~ 1:A1 A2"});
    CHECK(notesIn(withNotes(pages(referring('a', 3, {3})), {3})) == Texts{"a1 a2 a3 ~ 1:A1..", " ~ ..A2 A3"});
    // Nor is it if it is the second one there.
    CHECK(notesIn(withNotes(pages(referring('a', 2, {1, 2})), {1, 2})) == Texts{"a1 ~ 1:A1", "a2 ~ 2:B1 B2"});
}

TEST_CASE("lines that are kept together take their notes with them") {
    const ParagraphProps next = only(&ParagraphProps::keepWithNext, true);
    CHECK(notesIn(withNotes(pages(named('a', 2), with(next, referring(u"h", 1)),
                                  named('b', 3, only(&ParagraphProps::keepLinesTogether, true))),
                            {1})) == Texts{"a1 a2", "h b1 b2 ~ 1:A1", "b3"});
}

TEST_CASE("a line that fills the page is there without its note") {
    const ParagraphProps high =
        only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(45)});
    CHECK(notesIn(withNotes(pages(with(high, referring(u"x", 1)), named('b', 2)), {2})) ==
          Texts{"x", "b1 b2 ~ 1:A1 A2"});
    // While a note is left, one that comes new does not pass it by.
    CHECK(notesIn(
              withNotes(pages(with(high, referring(u"x", 1)), with(high, referring(u"y", 2)), named('b', 1)),
                        {1, 1})) == Texts{"x", " ~ 1:A1", "y", "b1 ~ 2:B1"});
}

TEST_CASE("notes stand under their own column, and go on in the next one") {
    const SectionProps two = columned(2);
    const auto in = [&two](Document document, const std::vector<int>& notes) {
        return notesIn(withNotes(inSection(std::move(document), two), notes));
    };
    const LayoutState state = laidOut(withNotes(inSection(doc(referring('a', 7, {1, 5})), two), {1, 2}));
    CHECK(notesIn(state) == Texts{"a1 a2 a3 | a4 a5 ~ 1:A1, 2:B1 B2", "a6 a7 |"});
    CHECK(state.pages[0]->notes[0].rect == Rect{pt(10), pt(50), pt(45), pt(10)});
    CHECK(state.pages[0]->notes[1].rect == Rect{pt(65), pt(40), pt(45), pt(20)});
    CHECK(state.pages[0]->notes[1].inColumn == 1);
    CHECK(state.pages[0]->items.at(state.pages[0]->notes[1].firstItem).inColumn == 1);
    CHECK(in(doc(referring('a', 3, {1})), {5}) == Texts{"a1 | a2 a3 ~ 1:A1 A2 A3.., ..A4 A5"});
    // The text ends in the first column.
    CHECK(in(doc(referring('a', 1, {1})), {5}) == Texts{"a1 | ~ 1:A1 A2 A3.., ..A4 A5"});
}

TEST_CASE("a note that goes on in a wider column is broken again there") {
    SectionProps props = section();
    props.unequalColumns = std::vector<Column>{{pt(30), pt(5)}, {pt(65), 0}};
    const Document document = withNote(inSection(doc(referring(u"a", 1)), props), 1,
                                       blocks(p(u"aaa bbb ccc ddd eee fff ggg hhh iii jjj kkk lll")));
    const LayoutState state = laidOut(document);
    CHECK(notesIn(state) == Texts{"a | ~ 1:aaa  bbb  ccc .., ..ddd eee fff  ggg hhh iii  jjj kkk lll"});
    CHECK(NotesCheck(state).problem() == "");
}

TEST_CASE("the notes of a section stand above those of the next one on the page") {
    const Document document = withNotes(
        inSection(doc(ending(section(), referring(u"a", 1)), referring(u"b", 2), p(u"c")), continuous()),
        {1, 1});
    const LayoutState state = laidOut(document);
    // 10 + 19 + 10 leaves 11 points, less than the second note and its line.
    CHECK(notesIn(state) == Texts{"a ~ 1:A1", "b c ~ 2:B1"});
    const LayoutState higher =
        laidOut(withSections(document, [](SectionProps& each) { each.pageHeight = pt(90); }));
    CHECK(notesIn(higher) == Texts{"a / b ~ 1:A1, 2:B1", "c"});
    const PageLayout& page = *higher.pages[0];
    CHECK(page.notes[0].rect.y == pt(10 + 60 - 19 - 10));
    CHECK(page.notes[1].rect.y == pt(10 + 60 - 10));
    CHECK(NotesCheck(higher).problem() == "");
}

TEST_CASE("notes that move up do not reach the text of another column below") {
    // The second section has a note in its second column only. Its first one would fill the room that the
    // note of the first section moves into.
    Document document = inSection(
        doc(ending(section(100, 80), referring(u"a", 1)), named('b', 4), referring(u"c", 2), named('d', 3)),
        continuous(columned(2, section(100, 80))));
    const LayoutState state = laidOut(withNotes(document, {1, 1}));
    CHECK(NotesCheck(state).problem() == "");
    CHECK(notesIn(state).at(0) == "a / b1 b2 b3 | b4 c d1 ~ 1:A1, 2:B1");
}

TEST_CASE("a section begins below only when no note before it is left") {
    CHECK(notesIn(withNotes(inSection(doc(ending(section(), referring(u"a", 1)), p(u"b")), continuous()),
                            {4})) == Texts{"a ~ 1:A1 A2 A3..", "b ~ ..A4"});
}

TEST_CASE("balanced columns have their notes at the foot of the page") {
    const auto two = columned(2, section(100, 80));
    const auto text = [&](const std::vector<int>& lines, const std::vector<int>& notes) {
        return notesIn(withNotes(inSection(doc(ending(two, referring('a', 4, lines)), named('z', 1)),
                                           continuous(section(100, 80))),
                                 notes));
    };
    CHECK(text({1}, {2}) == Texts{"a1 a2 | a3 a4 / z1 ~ 1:A1 A2"});
    CHECK(text({1, 4}, {2, 1}) == Texts{"a1 a2 | a3 a4 / z1 ~ 1:A1 A2, 2:B1"});
    // A note that would be left if the columns were higher.
    CHECK(text({4}, {5}) == Texts{"a1 a2 | a3 a4 ~ 1:A1 A2 A3 A4 A5", "z1"});
}

TEST_CASE("the notes of a row stand below it, and those of a split row below its parts") {
    const auto notes = [](Document document, const std::vector<int>& lines) {
        return notesIn(withNotes(std::move(document), lines));
    };
    const Table two = fixedTable({40, 40}, row(cell(referring(u"a", 1)), cell(referring(u"b", 2))),
                                 row(cell(p(u"c")), cell(p(u"d"))));
    CHECK(notes(pages(two), {1, 1}) == Texts{"a b c d ~ 1:A1, 2:B1"});
    CHECK(notes(pages(named('x', 3), two), {1, 1}) == Texts{"x1 x2 x3", "a b c d ~ 1:A1, 2:B1"});
    // The second reference goes to the next page with the rest of its row.
    const Table split = fixedTable({40}, row(cell(referring('a', 5, {1, 5}))));
    CHECK(notes(pages(split), {1, 1}) == Texts{"a1 a2 a3 ~ 1:A1", "a4 a5 ~ 2:B1"});
    CHECK(notes(pages(split, p(u"e")), {1, 4}) ==
          Texts{"a1 a2 a3 ~ 1:A1", "a4 a5 ~ 2:B1 B2..", "e ~ ..B3 B4"});
    // Less of the row fits because of the note of its fourth line.
    const Table late = fixedTable({40}, row(cell(referring('a', 6, {4}))));
    CHECK(notes(pages(late), {1}) == Texts{"a1 a2 a3", "a4 a5 a6 ~ 1:A1"});
}

TEST_CASE("a repeated header row has its notes once") {
    const Table table =
        fixedTable({40}, with(headerRow(), row(cell(referring(u"h", 1)))), row(cell(named('a', 6))));
    const LayoutState state = laidOut(withNotes(pages(table), {1}));
    CHECK(notesIn(state) == Texts{"h a1 a2 ~ 1:A1", "h* a3 a4 a5 a6"});
}

TEST_CASE("a row that never fits is there with its notes, however many pages these take") {
    RowProps props = rowHeight(200, HeightRule::Exactly);
    props.cantSplit = true;
    const Table table =
        fixedTable({40}, with(headerRow(), row(cell(p(u"h")))), with(props, row(cell(referring(u"a", 1)))));
    const LayoutState state = laidOut(withNotes(pages(p(u"x"), table, p(u"e")), {7}));
    CHECK(state.isComplete());
    CHECK(NotesCheck(state).problem() == "");
}

TEST_CASE("notes have the numbers that the document and its sections ask for") {
    const auto marks = [](const Document& document) {
        std::string result;
        for (const std::string& page : notesIn(withNotes(document, {1, 1, 1, 1})))
            result += page.substr(page.find('~') + 2) + " ";
        return result;
    };
    const SectionProps high = section(100, 200);
    const auto text = [&](const SectionProps& first, const SectionProps& second) {
        return inSection(doc(p({r(u"x"), noteRef(1)}), ending(first, p({r(u"y"), noteRef(2)})),
                             p({r(u"z"), noteRef(3), r(u"u"), noteRef(4)})),
                         second);
    };
    CHECK(marks(text(high, high)) == "1:A1, 2:B1 3:C1, 4:D1 ");
    NoteNumbering roman{NumberFormat::LowerRoman, 4U, {}};
    CHECK(marks(text(numbered(roman, high), high)) == "iv:A1, v:B1 6:C1, 7:D1 ");
    // The start of a later section counts only if it begins anew.
    CHECK(marks(text(high, numbered(roman, high))) == "1:A1, 2:B1 iii:C1, iv:D1 ");
    roman.restart = NoteRestart::EachSection;
    CHECK(marks(text(high, numbered(roman, high))) == "1:A1, 2:B1 iv:C1, v:D1 ");
    Document document = text(high, high);
    DocSettings settings = *document.settings;
    settings.footnotes = {NumberFormat::UpperLetter, 26U, NoteRestart::EachSection};
    document.settings = de::test::ref(settings);
    CHECK(marks(document) == "Z:A1, AA:B1 Z:C1, AA:D1 ");
    settings.footnotes = {NumberFormat::None, {}, NoteRestart::EachPage}; // digits, and numbers go on
    document.settings = de::test::ref(settings);
    CHECK(marks(document) == "1:A1, 2:B1 3:C1, 4:D1 ");
}

TEST_CASE("the reference shows the same number as its note, and a mark of its own is text") {
    const SectionProps roman = numbered({NumberFormat::LowerRoman, 3U, {}});
    Document document =
        inSection(doc(p({r(u"a"), noteRef(1), noteRef(2, true), r(u"*"), noteRef(3)})), roman);
    document = withNote(withNote(document, 1, blocks(p(u"A"))), 2, blocks(p(u"* B")), false);
    document = withNote(document, 3, blocks(p(u"C")),
                        false); // without a number, although it counts
    const LayoutState state = laidOut(document);
    CHECK(notesIn(state) == Texts{"a* ~ iii:A, * B, C"});
    std::u16string shown;
    for (const LinePart& part : state.pages.at(0)->items.at(0).fragment->lines.at(0).line->parts)
        shown += part.shown;
    CHECK(shown == u"iiiiv");
}

TEST_CASE("the number in front of a note is raised, and its text follows at once") {
    Document document = withNote(pages(referring(u"a", 1)), 1, blocks(p(u" note"), p(u"two")));
    Story note = *document.stories->find({100});
    note.numberLook = nullptr; // as a new one has it
    document = withStory(document, note);
    const LayoutState state = laidOut(document);
    const Fragment& fragment = *state.pages.at(0)->items.at(1).fragment;
    REQUIRE(fragment.labelLook);
    CHECK(fragment.labelLook->verticalPosition == VerticalPosition::Superscript);
    const std::vector<LinePart>& parts = fragment.lines.at(0).line->parts;
    REQUIRE(parts.size() == 2);
    CHECK(parts[0].kind == LinePart::Kind::Label);
    CHECK(parts[1].x == parts[0].x + parts[0].width);
    CHECK_FALSE(state.pages[0]->items.at(2).fragment->labelLook);
}

TEST_CASE("references to nothing, and two references to one note") {
    CHECK(notesIn(pages(referring(u"a", 7), p(u"b"))) == Texts{"a b"});
    CHECK(notesIn(withNotes(pages(p({r(u"a"), noteRef(1), noteRef(1)})), {1})) == Texts{"a ~ 1:A1, 2:A1"});
}

TEST_CASE("a page number in a note is that of the page with the note") {
    const Document document =
        withNote(withNote(pages(named('x', 5), referring(u"a", 1), referring(u"b", 2)), 1, blocks(p(u"A"))),
                 2, blocks(p({r(u"on "), field(FieldKind::Page, u"PAGE", {}, u"7")})));
    const LayoutState first = laidOut(document);
    FakeShaper shaper;
    FlowCache cache(shaper);
    const DerivedData::PageValues values = pageValuesOf(first, cache);
    REQUIRE(values.size() == 1);
    const std::u16string shown = values.begin()->second.text;
    CHECK(std::string(shown.begin(), shown.end()) == "2");
}

TEST_CASE("a note that does not fit beside a line has the next column for itself") {
    const auto high = [](const Document& document, double height, int lines) {
        return withNote(document, 1,
                        blocks(named('A', lines,
                                     only(&ParagraphProps::lineSpacing,
                                          LineSpacing{LineSpacingRule::Exactly, pt(height)}))));
    };
    const Document text = pages(referring(u"a", 1), named('b', 7), referring(u"c", 2));
    for (const auto& [height, lines] : {std::pair{35., 1}, {18., 2}}) {
        INFO(lines << " lines");
        const LayoutState state = laidOut(high(withNote(text, 2, blocks(p(u"B"))), height, lines));
        const std::string note = lines == 1 ? "1:A1" : "1:A1 A2";
        CHECK(notesIn(state) == Texts{"a b1 b2 b3 b4", " ~ " + note, "b5 b6 b7", "c ~ 2:B"});
        CHECK(NotesCheck(state).problem() == "");
    }
    const LayoutState two =
        laidOut(high(inSection(doc(referring(u"a", 1), named('b', 7)), columned(2)), 35, 1));
    CHECK(notesIn(two) == Texts{"a b1 b2 b3 b4 | ~ 1:A1", "b5 b6 b7 |"});
}

TEST_CASE("a header row is repeated above notes that go on") {
    const Table table = fixedTable({40}, with(headerRow(), row(cell(p(u"h")))), row(cell(referring(u"a", 1))),
                                   row(cell(p(u"b"))), row(cell(p(u"c"))));
    CHECK(notesIn(withNotes(pages(table), {6})) ==
          Texts{"h a ~ 1:A1 A2..", "h* b ~ ..A3 A4..", "h* c ~ ..A5 A6"});
}

TEST_CASE("the rest of a note goes on in the next column also where the section or the page ends") {
    const Document document =
        inSection(doc(ending(columned(2), referring(u"a", 1)), named('z', 2)), continuous());
    const LayoutState state = laidOut(withNotes(document, {6}));
    CHECK(notesIn(state) == Texts{"a | ~ 1:A1 A2 A3.., ..A4 A5 A6", "z1 z2"});
    CHECK(NotesCheck(state).problem() == "");
    // The section below begins on the page if there is room.
    const LayoutState higher = laidOut(withSections(withNotes(document, {6}), [](SectionProps& each) {
        each.pageHeight = pt(90);
        each.footnotes = {};
    }));
    CHECK(NotesCheck(higher).problem() == "");
    const auto broken =
        inSection(doc(referring(u"a", 1), with(only(&ParagraphProps::pageBreakBefore, true), named('z', 2))),
                  columned(2));
    CHECK(notesIn(withNotes(broken, {6})) == Texts{"a | ~ 1:A1 A2 A3.., ..A4 A5 A6", "z1 z2 |"});
}
