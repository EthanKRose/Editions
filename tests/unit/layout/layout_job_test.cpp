#include "layout/page_builder.h"

#include "support/columns.h"
#include "support/fake_shaper.h"
#include "support/headers.h"
#include "support/notes.h"
#include "support/pages.h"
#include "support/tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// The layout of a document that is being edited.
struct Editing {
    FakeShaper shaper;
    FlowCache cache{shaper};
    LayoutState state;

    explicit Editing(const Document& document) { to(document); }

    // Goes to another version, checks the result against layout from nothing, and returns how many pages were
    // laid out for it.
    std::size_t to(const Document& document) {
        const LayoutState before = state;
        LayoutJob job(before, document, computeDerivedData(document, before.derived), cache);
        while (job.step()) {
        }
        state = job.state();
        FakeShaper fresh;
        const LayoutState full = layoutAll(document, computeDerivedData(document), fresh);
        CHECK(state.isComplete());
        CHECK(state == full);
        CHECK(state.reach == full.reach);
        return static_cast<std::size_t>(
            std::ranges::count_if(state.pages, [&before](const Ref<PageLayout>& page) {
                return std::ranges::find(before.pages, page) == before.pages.end();
            }));
    }
};

template <class Change>
Document changed(const Document& document, std::uint64_t block, const Change& change) {
    return withBody(document, withParagraph(body(document), {block}, change));
}
Document withText(const Document& document, std::uint64_t block, const std::u16string& text) {
    return changed(document, block, [&](Paragraph& each) {
        const Paragraph other = p(text);
        each.text = other.text;
        each.runs = other.runs;
    });
}
Document withProps(const Document& document, std::uint64_t block, const ParagraphProps& props) {
    return changed(document, block, [&](Paragraph& each) { each.props = ref(props); });
}
Document without(const Document& document, std::size_t index, std::size_t count = 1) {
    return withBody(document, body(document).erase(index, count));
}
Document inserted(const Document& document, std::size_t index, Paragraph added, std::uint64_t id) {
    added.id = {id};
    const std::vector<Block> one{block(std::move(added))};
    return withBody(document, body(document).insert(index, one));
}

// A document of this many pages: paragraphs of two lines each, numbered from 1.
Document longText(std::size_t count) {
    std::vector<Block> list;
    for (std::size_t i = 0; i < count * 5 / 2; ++i) {
        Paragraph each = rows(2);
        each.id = {i + 1};
        list.push_back(block(std::move(each)));
    }
    return withBody(pages(p()), BlockList(list));
}

} // namespace

TEST_CASE("typing one letter lays out no more than two pages and shapes one paragraph") {
    const Document document = longText(100);
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 100);
    for (const std::uint64_t block : {1U, 124U, 125U, 126U, 250U}) {
        INFO("block " << block);
        const std::size_t before = editing.shaper.shapings;
        const Document typed = withText(editing.state.document, block, u"xy\nx");
        CHECK(editing.to(typed) <= 2);
        CHECK(editing.shaper.shapings == before + 2); // its two lines are two pieces of text
    }
    // An edit at each end in one step: all pages between them, but only the two paragraphs are shaped. The
    // old versions are still in the cache.
    const std::size_t before = editing.shaper.shapings;
    CHECK(editing.to(document) == 100);
    CHECK(editing.shaper.shapings == before);
}

TEST_CASE("an edit that moves lines stops where the pages agree again") {
    Document document = longText(20);
    document = withProps(document, 26, only(&ParagraphProps::pageBreakBefore, true));
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 20);
    const Ref<PageLayout> last = editing.state.pages.back();
    CHECK(editing.to(withText(document, 11, u"x\nx\nx")) ==
          8); // page 4 looked at it; to the break, and one more
    CHECK(editing.state.pages.size() == 21);
    CHECK(editing.state.pages.back() == last);
    CHECK(editing.to(document) == 7);

    // Two lines more and less: they agree without a break as soon as nothing changed lies ahead.
    const Document more = withText(document, 3, u"x\nx\nx\nx");
    const Document same = withText(more, 7, u"");
    CHECK(editing.to(withText(same, 8, u"x")) == 4);
}

TEST_CASE("a job tells the first leaf that is new or changed") {
    const Document document = pages(rows(1), rows(1), rows(1));
    const Editing editing(document);
    FakeShaper shaper;
    FlowCache cache(shaper);
    const auto firstChange = [&](const LayoutState& base, const Document& next) {
        return LayoutJob(base, next, computeDerivedData(next), cache).firstChange();
    };
    CHECK(firstChange(editing.state, withText(document, 2, u"y")) == 1);
    CHECK(firstChange(editing.state, without(document, 1)) == 1);
    CHECK(firstChange(editing.state, without(document, 2)) == 2); // there is none
    CHECK(firstChange(editing.state, document) == 3);
    CHECK(firstChange({}, document) == 0);
}

TEST_CASE("text that takes the place of a page break changes the space at the top of the next page") {
    const ParagraphProps spaced = only(&ParagraphProps::spaceBefore, pt(10));
    const Document document = pages(rows(4), p({r(u"x"), obj(Break{})}), with(spaced, rows(2)));
    Editing editing(document);
    REQUIRE(editing.state.pages.at(1)->items.at(0).origin.y == pt(20));
    editing.to(changed(document, 2, [](Paragraph& each) { // fills the page without the break
        const BlockId id = each.id;
        each = p(u"x");
        each.id = id;
    }));
    CHECK(editing.state.pages.at(1)->items.at(0).origin.y == pt(10));
}

TEST_CASE("nothing is laid out for a change that no page shows") {
    Editing editing(pages(rows(12), story(StoryKind::Footnote, p(u"a"))));
    Document document = editing.state.document;
    CHECK(editing.to(document) == 0);
    document = withStory(document, {{2}, StoryKind::Footnote, blocks(p(u"b")), {}});
    LayoutJob job(editing.state, document, computeDerivedData(document), editing.cache);
    CHECK_FALSE(job.step());
    CHECK(job.state().isComplete());
    // The numbering has a new list that no paragraph is in.
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {NumberingLevel()}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    document.numbering = ref(numbering);
    CHECK(editing.to(document) == 0);
}

TEST_CASE("inserting and deleting paragraphs, also at both ends") {
    const Document document = pages(rows(3), rows(3), p({r(u"x"), obj(Break{})}), rows(5), rows(2));
    Editing editing(document);
    for (std::size_t index = 0; index <= 5; ++index) {
        INFO("index " << index);
        for (const int lines : {1, 7}) {
            editing.to(inserted(document, index, rows(lines), 100));
            editing.to(document);
        }
        for (std::size_t count = 1; index + count <= 5; ++count) {
            editing.to(without(document, index, count));
            editing.to(document);
        }
    }
    // What is before the page break goes, and the rest stays as it is.
    CHECK(editing.to(without(document, 0, 3)) == 0);
    CHECK(editing.to(withBody(document, {})) == 1);
    CHECK(editing.to(document) > 0);
}

TEST_CASE("a page is laid out again if what follows it has a say in its end") {
    const ParagraphProps next = only(&ParagraphProps::keepWithNext, true);
    // The headings went to page 2 with the paragraph, and come back when that gets shorter.
    ParagraphProps together = only(&ParagraphProps::keepLinesTogether, true);
    Document document = pages(rows(2), rows(1, next), rows(1, next), rows(4, together), rows(1));
    Editing editing(document);
    REQUIRE(editing.state.pages[0]->items.size() == 1);
    document = withText(document, 4, u"x");
    editing.to(document);
    CHECK(editing.state.pages[0]->items.size() == 4);
    // Of a paragraph that begins on the next page, its properties count.
    document = pages(rows(4), rows(2, only(&ParagraphProps::widowControl, true)));
    editing.to(document);
    editing.to(withProps(document, 2, {}));
    // The first lines of a paragraph go with the last one.
    editing.to(withText(document, 2, u"x"));
    // The page before a break does not depend on the next one, but its end names that.
    document = pages(p({r(u"x"), obj(Break{})}), rows(1));
    editing.to(document);
    editing.to(inserted(document, 1, rows(1), 100));
    editing.to(without(document, 1));
}

TEST_CASE("paragraphs that hide and show again") {
    const Document document =
        pages(rows(3), rows(2), hidden(p(u"a")), rows(2), rows(2), opaque(), rows(1), rows(3));
    Editing editing(document);
    const auto toggled = [](const Document& from, std::uint64_t block) {
        return changed(from, block, [](Paragraph& each) {
            each = each.mark.props->hidden ? [&] {
                Paragraph shown = p(u"x\nx");
                shown.id = each.id;
                return shown;
            }()
                                           : hidden(each);
        });
    };
    for (const std::uint64_t block : {1U, 2U, 3U, 4U, 5U, 7U, 8U}) {
        INFO("block " << block);
        editing.to(toggled(document, block));
        editing.to(document);
    }
    // One after the other, until only the box and an empty line are left, and back again.
    std::vector<Document> versions{document};
    for (const std::uint64_t block : {8U, 1U, 5U, 2U, 7U, 4U})
        versions.push_back(toggled(versions.back(), block));
    for (const Document& each : versions)
        editing.to(each);
    CHECK(editing.state.pages.at(0)->items.back().fragment->block == BlockId{8});
    editing.to(inserted(versions.back(), 0, rows(1), 100)); // before the box: the empty line goes
    CHECK(editing.state.pages.at(0)->items.back().fragment->block == BlockId{6});
    for (auto each = versions.rbegin(); each != versions.rend(); ++each)
        editing.to(*each);
    // The box alone on a page, so that the pages behind the change could be kept.
    Document full = pages(opaque(), opaque(), hidden(p()));
    full.finalSection = ref(section(100, 30));
    editing.to(full);
    REQUIRE(editing.state.pages.size() == 3);
    editing.to(inserted(full, 0, rows(1), 100));
    CHECK(editing.state.pages.size() == 3);
}

TEST_CASE("a change of borders reaches the neighbours, also on other pages") {
    // Each paragraph fills most of a page, so that neighbours are on two pages.
    const Document document = pages(with(boxed(), rows(1)), with(boxed(), rows(1)), with(boxed(), rows(4)),
                                    with(boxed(), rows(4)), hidden(p()), with(boxed(), rows(2)), rows(1));
    Editing editing(document);
    ParagraphProps shaded = boxed(), indented = boxed();
    shaded.shading = filled();
    indented.indentStart = pt(5);
    for (const std::uint64_t block : {1U, 2U, 3U, 4U, 6U, 7U})
        for (const ParagraphProps& props : {ParagraphProps(), shaded, indented, boxed()}) {
            INFO("block " << block);
            editing.to(withProps(document, block, props));
            editing.to(document);
        }
    // The page before is made again, as its last paragraph gets its own border below.
    ParagraphProps spaced = boxed();
    spaced.spaceBefore = pt(2);
    const Document full = pages(with(spaced, rows(4)), with(spaced, rows(4)), with(spaced, rows(4)), rows(1));
    editing.to(full);
    REQUIRE(editing.state.pages.size() == 4);
    CHECK(editing.to(withProps(full, 3, {})) >= 2);
    CHECK(editing.state.pages.at(1)->items.at(0).fragment->box.value_or(ParagraphBox()).bottom == line());
}

TEST_CASE("a paragraph that only made room for a border has a say in where the page before it ends") {
    ParagraphProps props = boxed();
    props.spaceBefore = pt(5);
    const Document open = pages(with(props, rows(4)), with(props, rows(1)));
    const Document closed = withProps(open, 2, {});
    Editing editing(closed);
    CHECK(editing.state.pages.at(0)->items.at(0).fragment->lines.size() == 3); // the border has no room
    editing.to(open);
    CHECK(editing.state.pages.at(0)->items.at(0).fragment->lines.size() == 4);
    editing.to(closed);
}

TEST_CASE("typing in a box of many paragraphs lays out no more than two pages") {
    std::vector<Block> list;
    for (std::uint64_t id = 1; id <= 100; ++id) {
        Paragraph each = with(boxed(), rows(2));
        each.id = {id};
        list.push_back(block(std::move(each)));
    }
    const Document document = withBody(pages(p()), BlockList(list));
    Editing editing(document);
    REQUIRE(editing.state.pages.size() > 30);
    for (const std::uint64_t block : {2U, 50U, 99U}) {
        const std::size_t before = editing.shaper.shapings;
        CHECK(editing.to(withText(editing.state.document, block, u"xy\nx")) <= 2);
        CHECK(editing.shaper.shapings == before + 2);
    }
}

TEST_CASE("sections") {
    const auto ending = [](Paragraph paragraph, const SectionProps& props) {
        paragraph.mark.sectionBreak = ref(props);
        return paragraph;
    };
    const Document document =
        pages(ending(rows(7), section()), ending(rows(7), section(50)), rows(7), rows(7));
    Editing editing(document);
    const auto withBreak = [&](std::uint64_t block, const Ref<SectionProps>& props) {
        return changed(document, block, [&](Paragraph& each) { each.mark.sectionBreak = props; });
    };
    editing.to(withBreak(1, nullptr));
    editing.to(document);
    editing.to(withBreak(3, ref(section()))); // the same page, but another section
    editing.to(document);
    editing.to(withBreak(2, ref(section(60))));
    CHECK(editing.to(withBreak(2, ref(section(60)))) == 3); // equal, but the paragraph is a new one
    editing.to(document);
    Document last = document;
    last.finalSection = ref(section(100, 40));
    CHECK(editing.to(last) == 5); // and the one before, whose end names the section
    CHECK(editing.state.pages.size() == 8);
}

TEST_CASE("labels, field values, notes and styles that change without an edit there") {
    const ParagraphProps listed = only(&ParagraphProps::numbering, NumId{1});
    const auto field = [] { return p({r(u"see "), refTo(u"mark")}); };
    const auto note = [] { return p({obj(NoteRef{{2}, false})}); };
    const bool isInTable = GENERATE(false, true); // where only rows with one of them may change
    INFO("in a table " << isInTable);
    Document document =
        isInTable
            ? pages(rows(1, listed),
                    fixedTable({100}, row(cell(rows(12))), row(cell(rows(1, listed))), row(cell(rows(12))),
                               row(cell(field())), row(cell(rows(12))), row(cell(note()))),
                    p())
            : pages(rows(1, listed), rows(12), rows(1, listed), rows(12), field(), rows(12), note());
    const std::uint64_t second = isInTable ? 5 : 2; // behind the numbers of a table, a row and a cell
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    document.numbering = ref(numbering);
    document = withBookmark(document, u"mark", 1);
    Editing editing(document);
    CHECK(editing.to(withText(document, 1, u"other")) > 0);
    editing.to(document);
    editing.to(withProps(document, 1, {}));
    editing.to(document);
    editing.to(changed(document, 1, [](Paragraph& each) {
        each = p({obj(NoteRef{{2}, false})});
        each.id = {1};
    }));
    editing.to(document);

    // The list gets another number format and indent: only its paragraphs are laid out.
    Document other = document;
    numbering.abstracts[0].levels[0].format = NumberFormat::UpperRoman;
    numbering.abstracts[0].levels[0].paragraph = ref(only(&ParagraphProps::indentStart, pt(20)));
    other.numbering = ref(numbering);
    const std::size_t before = editing.shaper.shapings;
    editing.to(other);
    CHECK(editing.shaper.shapings <= before + 4); // text and label of two

    StyleSheet sheet;
    sheet.defaultRun = ref(only(&RunProps::size, pt(20)));
    other.styles = ref(sheet);
    editing.to(other);
    DocSettings settings;
    settings.defaultTabStop = pt(10);
    other.settings = ref(settings);
    editing.to(withText(other, second, u"a\tb"));
    editing.to(withText(document, second, u"a\tb"));
}

TEST_CASE("a key in a cell shapes its paragraph and lays out its row") {
    // 100 rows of three cells, four rows on a page; the blocks count from the table, 1, on.
    for (const bool isFixed : {true, false}) {
        INFO("fixed " << isFixed);
        TableProps props = bare();
        props.fixedLayout = isFixed;
        props.borderInsideH = thick(1);
        Table table = tableOf(props, {30, 30, 30});
        for (int i = 0; i < 100; ++i)
            table.rows.push_back(
                ref(row(cell(p(u"aaaa")), cell(p(u"b\nb")), cell(p(i == 7 ? u"cccc" : u"c")))));
        const Document document = pages(table, p());
        Editing editing(document);
        REQUIRE(editing.state.pages.size() > 20);
        const auto fragments = [&editing] {
            std::set<const Fragment*> result;
            for (const Ref<PageLayout>& page : editing.state.pages)
                for (const PlacedFragment& item : page->items)
                    result.insert(item.fragment.get());
            return result;
        };
        const auto newOnes = [&](const Document& next, std::size_t mostPages) {
            const LayoutState held = editing.state; // so that no address is used again
            const std::set<const Fragment*> before = fragments();
            const std::size_t shapings = editing.shaper.shapings;
            CHECK(editing.to(next) <= mostPages);
            const std::set<const Fragment*> after = fragments();
            std::vector<const Fragment*> added;
            std::ranges::set_difference(after, before, std::back_inserter(added));
            return std::pair{added.size(), editing.shaper.shapings - shapings};
        };
        for (const std::size_t row : {0U, 1U, 50U, 99U}) {
            INFO("row " << row);
            const Block& child = body(editing.state.document).at(0);
            const Table& now = *std::get<Ref<Table>>(child);
            const auto typed = std::get<Ref<Paragraph>>(now.rows[row]->cells[2]->children.at(0))->id;
            // Another word in each row, since known ones are not shaped again.
            const std::u16string word(2, static_cast<char16_t>(u'c' + row % 8));
            // The three cells of its row and the paragraph behind the table, if the last page has it.
            const auto [added, shaped] = newOnes(withText(editing.state.document, typed.value, word), 2);
            CHECK(added >= 3);
            CHECK(added <= 4);
            CHECK(shaped == 1);
        }
        // A wider column is one for all rows, but the lines of the others stay the same.
        const Table& now = *std::get<Ref<Table>>(body(editing.state.document).at(0));
        const auto typed = std::get<Ref<Paragraph>>(now.rows[50]->cells[2]->children.at(0))->id;
        const auto [added, shaped] = newOnes(withText(editing.state.document, typed.value, u"ccccc"),
                                             isFixed ? 2 : editing.state.pages.size());
        CHECK(added <= 4);
        CHECK(shaped == 1);
    }
}

TEST_CASE("an edit in a header, or of a border at the end of a page, reaches the pages behind it") {
    // Blocks: the table is 1, and a row, its cell and the paragraph in it follow one another. The header and
    // four rows are on each page.
    Table table = fixedTable({40}, with(headerRow(), row(cell(p(u"h")))));
    for (int i = 0; i < 20; ++i)
        table.rows.push_back(ref(row(cell(p(u"a")))));
    const Document document = pages(table, p());
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 6);
    CHECK(editing.to(withText(document, 4, u"k")) == 5);
    CHECK(editing.state.pages[4]->items.at(0).fragment->content->text == u"k");
    editing.to(document);

    const auto withBorder = [&](std::size_t index) {
        Table other = get<Table>(body(document), 0);
        Row row = *other.rows[index];
        Cell changed = *row.cells[0];
        changed.props = ref(only(&CellProps::borderBottom, thick(1)));
        row.cells = {ref(changed)};
        other.rows[index] = ref(row);
        return withBody(document, body(document).replace(0, ref(other)));
    };
    for (const std::size_t row : {3U, 4U, 5U, 8U}) {
        INFO("row " << row);
        editing.to(withBorder(row));
        editing.to(document);
    }
}

TEST_CASE("a header that repeats also depends on the row behind it") {
    // The first cell of the header is merged with the next row, which is no header. Its height decides
    // whether the header fits into half of a page.
    const auto merged = [](VerticalMerge merge) { return only(&CellProps::verticalMerge, merge); };
    Table table = fixedTable(
        {40, 40}, with(headerRow(), row(with(merged(VerticalMerge::Start), cell(p(u"h"))), cell(p(u"i")))),
        row(with(merged(VerticalMerge::Continue), cell(p())), cell(p(u"b"))));
    for (int i = 0; i < 40; ++i)
        table.rows.push_back(ref(row(cell(p(u"a")), cell(p(u"a")))));
    const Document document = pages(table, p());
    const auto second =
        std::get<Ref<Paragraph>>(get<Table>(body(document), 0).rows[1]->cells[1]->children.at(0));
    Editing editing(document);
    for (const char16_t* text : {u"b\nb", u"b", u"b\nb\nb", u"b"}) {
        editing.to(withText(document, second->id.value, text));
        editing.to(document);
    }

    // The border below the header is that of the first body row too, but not its text.
    Table plain = fixedTable({40}, with(headerRow(), row(cell(p(u"h")))));
    for (int i = 0; i < 40; ++i)
        plain.rows.push_back(ref(row(cell(p(u"a")))));
    const Document other = pages(plain, p());
    const auto withBorder = [&other](std::uint32_t rgb) {
        Table changed = get<Table>(body(other), 0);
        Row row = *changed.rows[1];
        row.cells = {
            ref(with(only(&CellProps::borderTop, thick(1, BorderStyle::Single, rgb)), *row.cells[0]))};
        changed.rows[1] = ref(row);
        return withBody(other, body(other).replace(0, ref(changed)));
    };
    Editing bordered(withBorder(0xFF0000));
    CHECK(bordered.to(withBorder(0x00FF00)) > 2); // the header of each page shows it
    const auto first = std::get<Ref<Paragraph>>(get<Table>(body(other), 0).rows[1]->cells[0]->children.at(0));
    CHECK(bordered.to(withText(withBorder(0x00FF00), first->id.value, u"k")) <= 2);

    // The look of a row counts for it and those beside it, although no paragraph changed.
    CHECK(Editing(other).to(other) == 0);
    Table shaded = get<Table>(body(other), 0);
    Row middle = *shaded.rows[19];
    middle.cells = {
        ref(with(only(&CellProps::shading, Shading{ShadingPattern::Clear, 0, {}, {false, 0x00FF00}}),
                 *middle.cells[0]))};
    shaded.rows[19] = ref(middle);
    Editing look(other);
    CHECK(look.to(withBody(other, body(other).replace(0, ref(shaded)))) == 1);
}

TEST_CASE("merged rows at the end of a table move up together when the last one gets lower") {
    const auto merged = [](VerticalMerge merge) {
        return with(only(&CellProps::verticalMerge, merge), cell(p()));
    };
    Cell start = merged(VerticalMerge::Start);
    start.children = blocks(rows(4));
    const Document document = pages(p(u"x"), fixedTable({40, 40}, row(start, cell(p(u"b"))),
                                                        row(merged(VerticalMerge::Continue), cell(p(u"b"))),
                                                        row(merged(VerticalMerge::Continue), cell(p(u"b"))),
                                                        row(merged(VerticalMerge::Continue), cell(rows(3)))));
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 2); // the first row is alone on the first one
    const auto last =
        std::get<Ref<Paragraph>>(get<Table>(body(document), 1).rows[3]->cells[1]->children.at(0));
    editing.to(withText(document, last->id.value, u"b"));
    CHECK(editing.state.pages.size() == 1);
}

TEST_CASE("a page with the rest of a merged cell is laid out again when its text changes, which is in an "
          "earlier row") {
    const auto merged = [](VerticalMerge merge, Cell cell) {
        return with(only(&CellProps::verticalMerge, merge), std::move(cell));
    };
    const Cell rest = merged(VerticalMerge::Continue, cell(p()));
    const Document document = pages(fixedTable(
        {40, 40}, row(merged(VerticalMerge::Start, cell(p(u"a\na\na\na\na\na\na"))), cell(rows(3))),
        row(rest, cell(rows(2))), row(rest, cell(rows(2)))));
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 2);
    REQUIRE(editing.state.pages[1]->start.inside);
    const auto& first =
        std::get<Ref<Paragraph>>(get<Table>(body(document), 0).rows[0]->cells[0]->children.at(0));
    editing.to(withText(document, first->id.value, u"a\na\na\na\na\na\naa"));
    CHECK(editing.state.pages[1]->items.at(0).fragment->lines.back().line->end == 14);
}

TEST_CASE("the place of a paragraph in a table counts") {
    Table two = table(row(cell(rows(12))), row(cell(rows(1)))); // the first page sees only the first row
    TableProps props = only(&TableProps::style, "T");
    props.look = TableLook{.lastRow = true};
    two.props = ref(props);
    Document document = pages(two, p());
    Style style;
    style.id = "T";
    style.kind = StyleKind::Table;
    TablePartStyle last;
    last.part = TablePart::LastRow;
    last.run = ref(only(&RunProps::size, pt(20)));
    style.parts = {last};
    StyleSheet sheet;
    sheet.styles = {ref(style)};
    document.styles = ref(sheet);
    Editing editing(document);
    Table one = get<Table>(body(document), 0);
    one.rows.pop_back();
    editing.to(withBody(document, body(document).replace(0, ref(one))));
    CHECK(editing.state.pages[0]->items[0].fragment->lines[0].line->height == pt(20));
}

TEST_CASE("a job may stop after each step and be the base of the next one") {
    const Document document = withProps(longText(8), 14, only(&ParagraphProps::pageBreakBefore, true));
    const DerivedData derived = computeDerivedData(document);
    FakeShaper shaper;
    FlowCache cache(shaper);
    const LayoutState full = layoutAll(document, derived, shaper);
    const std::vector<Document> later = {document, withText(document, 1, u"x"),
                                         withText(document, 9, u"x\nx\nx"), without(document, 19),
                                         without(document, 0, 13)};
    for (std::size_t steps = 0;; ++steps) {
        INFO("steps " << steps);
        LayoutJob job(LayoutState(), document, derived, cache);
        bool isGoingOn = true;
        for (std::size_t i = 0; i < steps && isGoingOn; ++i)
            isGoingOn = job.step();
        const LayoutState part = job.state();
        CHECK(part.isComplete() == !isGoingOn);
        CHECK(std::ranges::equal(
            part.pages,
            std::vector(full.pages.begin(),
                        full.pages.begin() + static_cast<std::ptrdiff_t>(part.pages.size())),
            isEqual<PageLayout>));
        for (const Document& next : later) {
            LayoutJob second(part, next, computeDerivedData(next), cache);
            while (second.step()) {
            }
            CHECK(second.state() == layoutAll(next, computeDerivedData(next), shaper));
        }
        if (!isGoingOn)
            break;
    }
}

TEST_CASE("a base that is not complete gives pages behind the edit too") {
    const Document document = withProps(longText(20), 6, only(&ParagraphProps::pageBreakBefore, true));
    FakeShaper shaper;
    FlowCache cache(shaper);
    LayoutJob job(LayoutState(), document, computeDerivedData(document), cache);
    while (job.state().pages.size() < 10)
        job.step();
    const LayoutState part = job.state();
    const Document edited = withText(document, 1, u"x");
    LayoutJob next(part, edited, computeDerivedData(edited), cache);
    while (next.state().pages.size() < 3)
        next.step();
    CHECK(next.state().pages.size() == 10);
    CHECK(next.state().pages[9] == part.pages[9]);
    CHECK_FALSE(next.state().isComplete());
}

TEST_CASE("one paragraph over many pages") {
    const Document document = pages(rows(1), rows(40), rows(1));
    Editing editing(document);
    std::u16string text = get<Paragraph>(body(document), 1).text;
    text[60] = u'y';
    editing.to(withText(document, 2, text));
    CHECK(editing.to(withText(editing.state.document, 3, u"y")) <= 2);
    editing.to(withText(editing.state.document, 1, u"x\nx\nx\nx\nx\nx"));
    editing.to(document);
}

TEST_CASE("an edit takes the pages whose headers show the same, and of the others all but the header") {
    const auto withHeader = [text = longText(100)](Paragraph header) { // the body has the ID 1
        header.id = {1'000'000};
        SectionProps props = *text.finalSection;
        props.marginHeader = 0;
        props.headerDefault = StoryId{2};
        return inSection(withStory(text, Story{{2}, StoryKind::Header, blocks(std::move(header)), {}}),
                         props);
    };
    const auto numbered = [] { return p({r(u"Page "), field(FieldKind::Page, u" PAGE ", {}, u"1")}); };
    const Document document = withHeader(numbered());
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 100);
    CHECK(shown::header(editing.state, 41) == "Page 42@0");
    CHECK(editing.to(withText(document, 124, u"y\nx")) == 1);

    // One page more: those behind it keep their text.
    CHECK(editing.to(document) == 1);
    std::size_t before = editing.shaper.shapings;
    CHECK(editing.to(inserted(document, 125, rows(5), 5000)) == 52); // one looked at it
    CHECK(editing.shaper.shapings == before + 5 + 50); // the page with the number 51 has its old header

    // Another header is laid out once, and on each page there is something new.
    before = editing.shaper.shapings;
    CHECK(editing.to(withHeader(p(u"same"))) == 100);
    CHECK(editing.shaper.shapings == before + 1);
    // One that looks the same is not, and one that is higher moves the lines but shapes only itself.
    CHECK(editing.to(withHeader(p(u"same"))) == 0);
    before = editing.shaper.shapings;
    CHECK(editing.to(withHeader(rows(3))) > 100);
    CHECK(editing.state.pages[0]->body.rect.y == pt(30));
    CHECK(editing.shaper.shapings == before + 3);
}

TEST_CASE("a header that gets higher lays out only the pages that show it") {
    // Two sections of 20 pages, each with its own header.
    Document document = longText(40);
    const auto props = [](std::uint64_t id) {
        SectionProps result = section();
        result.marginHeader = 0;
        result.headerDefault = StoryId{id};
        return result;
    };
    const auto header = [](Document to, std::uint64_t id, int lines) {
        Paragraph text = rows(lines);
        text.id = {id * 1'000'000};
        return withStory(std::move(to), Story{{id}, StoryKind::Header, blocks(std::move(text)), {}});
    };
    document = changed(document, 50, [&](Paragraph& each) { each.mark.sectionBreak = ref(props(2)); });
    document = header(header(inSection(document, props(3)), 2, 1), 3, 1);
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 40);
    CHECK(editing.to(header(document, 2, 2)) == 25); // four lines on a page instead of five
    CHECK(editing.state.pages.size() == 45);
    CHECK(editing.to(document) == 20);
    CHECK(editing.to(header(document, 3, 2)) == 25);
}

TEST_CASE("an edit in balanced columns reaches as far as their end moves") {
    // Pages of 10 lines in two columns; the first section ends on page 3, and the second one fills up to 6.
    const Document document =
        inSection(doc(named('a', 10), named('b', 10), ending(columned(2), named('c', 4)), named('d', 16),
                      named('e', 20), p()),
                  continuous(columned(2)));
    Editing editing(document);
    REQUIRE(editing.state.pages.size() == 7);
    REQUIRE(shown::columns(*editing.state.pages[2]) == "c1 c2 | c3 c4 / d1 d2 d3 | d4 d5 d6");
    // Another text of as many lines, in the columns that are balanced and before them. The page before ends
    // where the first line does not fit, so it is laid out too, as with one column.
    CHECK(editing.to(withText(document, 3, u"x\ny\nz\nz")) == 2);
    editing.to(document);
    CHECK(editing.to(withText(document, 1, u"1\n2\n3\n4\n5\n6\n7\n8\n9\n0")) == 1);
    editing.to(document);
    // One line less leaves their height as it is, and two less do not: all behind them move.
    CHECK(editing.to(withText(document, 3, u"x\ny\nz")) == 2);
    editing.to(document);
    CHECK(editing.to(withText(document, 3, u"x\ny")) == 5);
    // The next section begins on a page of its own now, and then not.
    CHECK(editing.to(inSection(document, columned(2))) > 1);
    CHECK(editing.to(document) > 1);

    const Document one = pages(named('a', 5), named('b', 5), named('c', 5));
    Editing plain(one);
    CHECK(plain.to(withText(one, 3, u"1\n2\n3\n4\n5")) == 2);
}

TEST_CASE("a note that only another note refers to shows nowhere, and its edits lay out no page") {
    const Document document =
        withNote(withNote(pages(p({r(u"a"), noteRef(1)}), p(u"b")), 1, blocks(p({r(u"A"), noteRef(2)}))), 2,
                 blocks(p(u"B")));
    Editing editing(document);
    CHECK(editing.to(withNote(document, 2, blocks(p(u"other")))) == 0);
}

TEST_CASE("an edit in a note lays out only the pages with that note") {
    Document document = longText(30);
    std::uint64_t note = 1;
    for (const std::uint64_t block : {3U, 30U, 60U})
        document = changed(document, block, [&](Paragraph& each) {
            const BlockId id = each.id;
            each = p({r(u"x"), noteRef(note++), r(u"\nx")});
            each.id = id;
        });
    document = withNotes(document, {2, 2, 2});
    Editing editing(document);
    const auto edited = [&](const std::u16string& text) {
        return withStory(document, Story{{200},
                                         StoryKind::Footnote,
                                         blocks([&] {
                                             Paragraph each = p(text);
                                             each.id = {200};
                                             return each;
                                         }()),
                                         {},
                                         {},
                                         true});
    };
    CHECK(editing.to(edited(u"B1\nB3")) <= 2);
    CHECK(editing.to(document) <= 2);
    // One more line moves the text behind it, up to the end; the pages before stay.
    CHECK(editing.to(edited(u"B1\nB2\nB3")) < 25);
    CHECK(editing.to(document) < 25);
    // A letter beside a reference.
    CHECK(editing.to(changed(document, 29, [](Paragraph& each) {
        const BlockId id = each.id;
        each = p(u"y\nx");
        each.id = id;
    })) <= 2);
    // A note that no reference shows.
    editing.to(document);
    CHECK(editing.to(withNote(document, 9, blocks(p(u"z")))) == 0);
}

TEST_CASE("a note that is taken away or gets longer changes the numbers and pages behind it") {
    Document document = longText(12);
    for (const std::uint64_t block : {2U, 7U, 14U, 25U})
        document = changed(document, block, [&](Paragraph& each) {
            const BlockId id = each.id;
            each = p({r(u"x"), noteRef(block), r(u"\nx")});
            each.id = id;
        });
    for (const std::uint64_t block : {2U, 7U, 14U, 25U})
        document = withNote(document, block, blocks(named('n', 5)));
    Editing editing(document);
    for (const std::uint64_t block : {2U, 7U, 14U, 25U}) {
        INFO("block " << block);
        editing.to(changed(document, block, [](Paragraph& each) { // without its reference
            const BlockId id = each.id;
            each = p(u"x\nx");
            each.id = id;
        }));
        editing.to(document);
        editing.to(withNote(document, block, blocks(named('n', 20))));
        editing.to(withNote(document, block, blocks(p())));
        editing.to(document);
    }
    DocSettings settings = *document.settings;
    settings.footnotes.format = NumberFormat::UpperRoman;
    Document roman = document;
    roman.settings = ref(settings);
    editing.to(roman);
    editing.to(document);
}
