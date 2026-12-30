#include "support/notes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Notes that do not fit in any way: layout ends, and each note is there once (SPEC 7.5).

using namespace de;
using namespace de::test;

namespace {

// Lays the document out, and checks it by all rules.
std::size_t checkedPages(const Document& document) {
    const LayoutState state = laidOut(document);
    CHECK(state.isComplete());
    CHECK(NotesCheck(state).problem() == "");
    return state.pages.size();
}

// References to the notes from `first` on, one behind the other.
Paragraph crowded(std::uint64_t first, std::uint64_t count) {
    std::vector<Piece> pieces;
    pieces.reserve(count);
    for (std::uint64_t i = 0; i < count; ++i)
        pieces.push_back(noteRef(first + i));
    return p(pieces);
}

} // namespace

TEST_CASE("a note taller than any page") {
    CHECK(checkedPages(withNotes(pages(p({r(u"a"), noteRef(1)}), named('b', 3)), {400})) <= 135);
    // With other notes before and behind it.
    CHECK(checkedPages(withNotes(pages(p({r(u"a"), noteRef(1), noteRef(2), noteRef(3)}), named('b', 30)),
                                 {2, 100, 2})) <= 50);
}

TEST_CASE("a hundred notes in one line") {
    Document document = inSection(doc(p(u"a"), crowded(1, 100), named('b', 9)), section(1000, 50));
    CHECK(checkedPages(withNotes(document, std::vector<int>(100, 1))) <= 30);
    CHECK(checkedPages(withNotes(document, std::vector<int>(100, 3))) <= 110);
    // Of these, one line is as wide as the page and refers to notes that are empty.
    for (std::uint64_t i = 1; i <= 100; ++i)
        document = withNote(document, i, {});
    CHECK(laidOut(document).pages.size() == 3);
}

TEST_CASE("many notes in balanced columns") {
    for (const std::uint32_t count : {2U, 3U, 5U})
        for (const std::uint64_t notes : {1U, 7U, 40U})
            for (const int lines : {1, 3, 8}) {
                INFO(count << " columns, " << notes << " notes with " << lines << " lines");
                const Document document = inSection(
                    doc(p(u"x"),
                        ending(continuous(columned(count, section(300, 100))),
                               p({r(u"a\nb\n"), noteRef(1), r(u"\nc\nd\n")})),
                        ending(continuous(columned(count, section(300, 100))), crowded(1, notes)), p(u"z")),
                    continuous(section(300, 100)));
                const LayoutState state =
                    laidOut(withNotes(document, std::vector<int>(static_cast<std::size_t>(notes), lines)));
                CHECK(state.isComplete());
                CHECK(NotesCheck(state).problem() == "");
                CHECK(state.pages.size() <= 20 + notes * static_cast<std::size_t>(lines) / 2);
            }
}

TEST_CASE("notes in repeated headers, and in rows that never fit") {
    const auto text = [](const RowProps& header, const RowProps& props) {
        return pages(
            p(u"x"),
            fixedTable({30, 30}, with(header, row(cell(p({r(u"h"), noteRef(1)})), cell(p()))),
                       with(props, row(cell(p({r(u"a"), noteRef(2)})), cell(p({r(u"b"), noteRef(3)})))),
                       row(cell(named('c', 9)), cell(p({r(u"d"), noteRef(4)})))),
            p(u"e"));
    };
    for (const double height : {10., 45., 50., 60., 500.})
        for (const std::vector<int>& notes : {std::vector<int>{1, 1, 1, 1}, {9, 9, 9, 9}, {1, 40, 1, 2}})
            for (const bool isWhole : {false, true}) {
                INFO("height " << height << ", " << notes[1] << " lines, whole " << isWhole);
                RowProps props = rowHeight(height, HeightRule::Exactly);
                props.cantSplit = isWhole;
                CHECK(checkedPages(withNotes(text(headerRow(), props), notes)) <= 70);
                RowProps high = props;
                high.repeatAsHeader = true;
                CHECK(checkedPages(withNotes(text(high, {}), notes)) <= 70);
            }
}

TEST_CASE("lines and notes with heights that make no sense") {
    for (const Emu height : {std::numeric_limits<Emu>::min(), Emu{0}, Emu{1}, pt(49), pt(50), pt(5000),
                             std::numeric_limits<Emu>::max()}) {
        INFO("height " << height);
        const ParagraphProps props =
            only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, height});
        Document document = pages(p({r(u"a"), noteRef(1)}), named('b', 9));
        document = withNote(document, 1, blocks(named('n', 12, props)));
        CHECK(checkedPages(document) <= 40);
        document = withNotes(
            pages(with(props, p({r(u"a"), noteRef(1)})), with(props, p({r(u"b"), noteRef(2)}))), {4, 4});
        CHECK(laidOut(document).pages.size() <= 40);
    }
}

TEST_CASE("notes that hold what no program writes there") {
    // A reference to a note in a note, one to itself, tables, and nothing.
    const Document document = pages(p({r(u"a"), noteRef(1), noteRef(2), noteRef(3)}), p(u"b"));
    const Document odd = withNote(
        withNote(
            withNote(document, 1, blocks(p({r(u"in"), noteRef(1), noteRef(2)}))), 2,
            blocks(fixedTable({40}, with(headerRow(), row(cell(p(u"h")))), row(cell(named('t', 12)))), p())),
        3, {});
    const LayoutState state = laidOut(odd);
    CHECK(state.isComplete());
    CHECK(state.pages.size() <= 6);
}

TEST_CASE("each note of a random document is there once, and layout ends") {
    std::mt19937 random(1); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    for (int round = 0; round < 400; ++round) {
        INFO("round " << round);
        std::uint64_t next = 1;
        std::vector<int> lines;
        const auto text = [&] {
            ParagraphProps look;
            look.keepWithNext = pick(5) == 0;
            look.keepLinesTogether = pick(5) == 0;
            look.widowControl = pick(2) == 0;
            look.spaceBefore = pick(4) == 0 ? pt(7) : 0;
            std::vector<Piece> pieces;
            for (std::size_t i = 0; i <= pick(9); ++i) {
                pieces.push_back(r(i == 0 ? u"t" : u"\nt"));
                for (std::size_t count = pick(3) == 0 ? pick(4) : 0; count > 0; --count) {
                    pieces.push_back(noteRef(next++));
                    lines.push_back(static_cast<int>(pick(8) == 0 ? 1 + pick(40) : 1 + pick(4)));
                }
            }
            return with(look, p(pieces));
        };
        const auto props = [&] {
            SectionProps result = columned(static_cast<std::uint32_t>(1 + pick(3)),
                                           section(100, 50 + 10. * static_cast<double>(pick(8))));
            result.start = pick(3) == 0 ? SectionStart::NextPage : SectionStart::Continuous;
            return result;
        };
        const auto rowOf = [&] {
            RowProps look;
            look.cantSplit = pick(3) == 0;
            return with(look, row(cell(text()), cell(text())));
        };
        Document document = inSection(doc(text(), ending(props(), text()), text(),
                                          fixedTable({40, 40}, with(headerRow(), rowOf()), rowOf(), rowOf()),
                                          ending(props(), text()), text(), ending(props(), text()), text()),
                                      props());
        document = withNotes(document, lines);
        const LayoutState state = laidOut(document);
        REQUIRE(state.isComplete());
        REQUIRE(NotesCheck(state).problem() == "");
    }
}
