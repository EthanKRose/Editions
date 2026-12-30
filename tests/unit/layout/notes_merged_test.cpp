#include "layout/geometry.h"
#include "support/carets.h"
#include "support/notes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Notes that are referred to from cells merged down rows, on pages with five lines (SPEC 7.5, 7.7).

using namespace de;
using namespace de::test;

namespace {

Cell merged(VerticalMerge merge, Paragraph text) {
    return with(only(&CellProps::verticalMerge, merge), cell(std::move(text)));
}
Cell start(Paragraph text) { return merged(VerticalMerge::Start, std::move(text)); }
Cell rest() { return merged(VerticalMerge::Continue, p()); }

// Lines "a1", "a2", one of which refers to the note.
Paragraph referring(char16_t name, int count, int line, std::uint64_t note) {
    std::vector<Piece> pieces;
    for (int i = 1; i <= count; ++i) {
        pieces.push_back(r((i > 1 ? u"\n" : u"") + std::u16string{name, static_cast<char16_t>(u'0' + i)}));
        if (i == line)
            pieces.push_back(noteRef(note));
    }
    return p(pieces);
}

// The pages, which must keep to all rules.
Texts shownWith(Document document, const std::vector<int>& notes) {
    const LayoutState state = laidOut(withNotes(std::move(document), notes));
    CHECK(state.isComplete());
    CHECK(NotesCheck(state).problem() == "");
    return notesIn(state);
}

} // namespace

TEST_CASE("a note of a merged cell is on the page with the part that refers to it") {
    const auto text = [](int line) {
        return pages(fixedTable({40, 40}, row(start(referring(u'a', 8, line, 1)), cell(named('b', 3))),
                                row(rest(), cell(named('c', 3)))),
                     p(u"z"));
    };
    CHECK(shownWith(text(1), {1}) == Texts{"a1 a2 a3 b1 b2 b3 ~ 1:A1", "a4 a5 a6 a7 a8 c1 c2 c3", "z"});
    CHECK(shownWith(text(7), {1}) == Texts{"a1 a2 a3 a4 a5 b1 b2 b3 c1 c2", "a6 a7 a8 c3 ~ 1:A1", "z"});
    // Its reference goes to the next page with it.
    CHECK(shownWith(text(5), {1}) == Texts{"a1 a2 a3 a4 b1 b2 b3 c1", "a5 a6 a7 c2 c3 ~ 1:A1", "a8 z"});
}

TEST_CASE("only the first line of merged rows waits for no notes if they have no room beside it") {
    // The second note does not even begin on the first page, wherever the rows are split.
    const Document document =
        pages(fixedTable({40, 40}, row(start(p({r(u"a1"), noteRef(1), noteRef(2)})), cell(p(u"b1"))),
                         row(rest(), cell(p({r(u"c1"), noteRef(3)}))), row(rest(), cell(named('d', 2)))),
              p(u"z"));
    CHECK(shownWith(document, {9, 1, 1}) ==
          Texts{"a1 b1 ~ 1:A1 A2 A3..", " ~ ..A4 A5 A6 A7..", "c1 ~ ..A8 A9, 2:B1", "d1 d2 z ~ 3:C1"});
}

TEST_CASE("notes of a merged cell and of the rows beside it are in the order of the text on each page") {
    const Document document =
        pages(fixedTable({40, 40}, row(start(referring(u'a', 6, 6, 1)), cell(referring(u'b', 2, 1, 2))),
                         row(rest(), cell(referring(u'c', 4, 4, 3)))),
              p(u"z"));
    // The part that refers to the first note is on a later page than the second one. The third page has the
    // sixth line of `a` and the fourth of `c`: on the second there is no room for both of their notes.
    CHECK(shownWith(document, {1, 1, 1}) ==
          Texts{"a1 a2 a3 b1 b2 c1 ~ 2:B1", "a4 a5 c2 c3", "a6 c4 z ~ 1:A1, 3:C1"});
    // One goes on beside the rest of the cells.
    const Texts longer = shownWith(document, {5, 5, 5});
    CHECK(longer.size() < 12);
}

TEST_CASE("merged cells of a header that repeats have their notes once") {
    const Document document =
        pages(fixedTable({40, 40}, with(headerRow(), row(start(referring(u'h', 2, 1, 1)), cell(p(u"i")))),
                         with(headerRow(), row(rest(), cell(p({r(u"j"), noteRef(2)})))),
                         row(cell(named('a', 5)), cell(p({r(u"b"), noteRef(3)})))),
              p(u"z"));
    const Texts all = shownWith(document, {1, 1, 1});
    std::size_t headers = 0, notes = 0;
    for (const std::string& page : all) {
        headers += page.find("h1*") != std::string::npos ? 1U : 0U;
        notes += page.find("A1") != std::string::npos ? 1U : 0U;
    }
    INFO(all.size() << " pages");
    CHECK(headers > 0);
    CHECK(notes == 1);
}

TEST_CASE("notes of merged cells stand under the column with their part") {
    const Document document = inSection(
        doc(fixedTable({20, 20}, row(start(referring(u'a', 8, 7, 1)), cell(referring(u'b', 3, 1, 2))),
                       row(rest(), cell(named('c', 3)))),
            p(u"z")),
        columned(2));
    CHECK(shownWith(document, {1, 1}) ==
          Texts{"a1 a2 a3 b1 b2 b3 | a4 a5 a6 c1 c2 c3 ~ 2:B1", "a7 a8 z | ~ 1:A1"});
}

TEST_CASE("merged cells with notes that fit nowhere end, and lose nothing") {
    for (const double height : {0., 10., 45., 60., 500.})
        for (const bool isWhole : {false, true})
            for (const std::vector<int>& notes : {std::vector<int>{1, 1, 1}, {9, 9, 9}, {2, 40, 1}})
                for (const std::uint32_t columns : {1U, 3U}) {
                    INFO("height " << height << ", whole " << isWhole << ", " << notes[1] << " lines, "
                                   << columns << " columns");
                    RowProps props = height > 0 ? rowHeight(height, HeightRule::Exactly) : RowProps();
                    props.cantSplit = isWhole;
                    const Document document = inSection(
                        doc(p(u"x"),
                            fixedTable({15, 15},
                                       with(props, row(start(referring(u'a', 9, 8, 1)), cell(p(u"b")))),
                                       with(props, row(rest(), cell(referring(u'c', 9, 2, 2)))),
                                       with(props, row(rest(), cell(referring(u'd', 1, 1, 3))))),
                            p(u"e")),
                        columned(columns));
                    CHECK(shownWith(document, notes).size() <= 70);
                }
}

TEST_CASE("a selection over merged cells shows in all columns that they go through") {
    // The first column ends in the second row, and the text of the first one goes on in the next column.
    const LayoutState state = laidOut(withNotes(
        inSection(doc(p(u"x"),
                      fixedTable({20, 20}, row(start(referring(u'a', 8, 7, 1)), cell(named('b', 2))),
                                 row(rest(), cell(named('c', 6)))),
                      p(u"z")),
                  columned(2)),
        {1}));
    REQUIRE(notesIn(state).at(0) == "x a1 a2 a3 a4 b1 b2 c1 c2 | a5 a6 a7 c3 c4 c5 ~ 1:A1");
    checkClicks(state);
    std::size_t lines = 0;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            lines += item.region == RegionKind::Body ? item.fragment->lines.size() : 0;
    const std::vector<Leaf>& leaves = state.leaves->all;
    CHECK(Geometry(state).selectionRects({{leaves.front().id(), 0}, {leaves.back().id(), 1}}).size() ==
          lines);
}

TEST_CASE("a note that begins with merged cells goes on inside them") {
    // The first page has room for one row of the note, and the merged cell goes on in the others.
    const auto withRows = [](std::size_t count) {
        Table table = fixedTable({20, 20}, row(start(p(u"m")), cell(p(u"r1"))));
        for (std::size_t i = 2; i <= count; ++i)
            table.rows.push_back(
                ref(row(rest(), cell(p(u"r" + std::u16string(1, static_cast<char16_t>(u'0' + i)))))));
        const BlockList text = Numberer(1000).list(blocks(std::move(table), p(u"n")));
        return laidOut(withStory(pages(p({r(u"a1\na2\na3"), noteRef(1)}), p(u"z")),
                                 Story{{100}, StoryKind::Footnote, text, {}, ref(RunProps()), true}));
    };
    for (const std::size_t count : {2U, 3U, 6U}) {
        INFO(count << " rows");
        const LayoutState state = withRows(count);
        std::size_t found = 0;
        for (const Ref<PageLayout>& page : state.pages)
            for (const PlacedFragment& item : page->items)
                found += item.region == RegionKind::Note ? 1 : 0;
        CHECK(state.isComplete());
        CHECK(found == count + 2);
    }
}
