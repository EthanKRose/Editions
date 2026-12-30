#include "layout/page_builder.h"

#include "core/commands/table_grid.h"
#include "layout/placed_floats.h"
#include "property/start_document.h"
#include "support/columns.h"
#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/notes.h"
#include "support/pages.h"
#include "support/random_tables.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Checks the pages of random documents against the rules, worked out again from the document.

using namespace de;
using namespace de::test;

namespace {

// Whether it has a float that can leave the text no room.
bool hasFloatForText(const PageLayout& page) {
    return std::ranges::any_of(page.floats, [](const PlacedFloat& each) {
        return each.region == RegionKind::Body && takesRoom(*each.image);
    });
}

// What must be on the pages: every paragraph and opaque block of the body, in order, but no paragraph that is
// all hidden, unless a cell, or the body, has no other: then the last one. Nor what is in a cell that goes on
// from the one above it.
struct ExpectedLeaf {
    BlockId block;
    Ref<Paragraph> paragraph; // null: an opaque block
    Ref<ParagraphProps> props;
    bool startsSection = false;
    bool startsPage = false; // with a break before
    bool isInTable = false;
    bool isInMerged = false; // a cell around it goes on in the next row
};
class ExpectedLeaves {
public:
    explicit ExpectedLeaves(const Document& document)
        : document_(document), derived_(computeDerivedData(document)) {
        add(body(document), false);
    }
    std::vector<ExpectedLeaf> all;

private:
    void add(const BlockList& blocks, bool isInTable) {
        hasText_.push_back(false);
        lastHidden_.emplace_back();
        const bool isNewSection = isNewSection_;
        addAll(blocks, isInTable);
        if (isInTable) // no cell has sections, but hidden paragraphs and text pass this on
            isNewSection_ = isNewSection;
        if (const std::optional<ExpectedLeaf>& last = lastHidden_.back(); last && !hasText_.back())
            all.push_back(*last);
        hasText_.pop_back();
        lastHidden_.pop_back();
    }
    void addAll(const BlockList& blocks, bool isInTable) {
        for (const Block& child : blocks)
            std::visit([&](const auto& node) { addNode(node, isInTable); }, child);
    }
    void addNode(const Ref<Paragraph>& node, bool isInTable) {
        // The styles of tables hold nothing for paragraphs that counts here.
        const Ref<ParagraphProps> props = resolver_.paragraph(document_, node->props);
        const bool isBroken = props->pageBreakBefore.value_or(false);
        const ExpectedLeaf leaf{
            node->id,  node,       props, !isInTable && isNewSection_, !isInTable && isBroken,
            isInTable, isInMerged_};
        if (resolver_.run(document_, node->props, node->mark.props)->hidden.value_or(false) &&
            inlineContent(document_, *node, derived_, RevisionView::AllMarkup, resolver_).text.empty()) {
            lastHidden_.back() = leaf;
            isNewSection_ = isNewSection_ || node->mark.sectionBreak;
            return;
        }
        all.push_back(leaf);
        hasText_.back() = true;
        isNewSection_ = node->mark.sectionBreak != nullptr;
    }
    void addNode(const Ref<OpaqueBlock>& node, bool isInTable) {
        all.push_back(
            {node->id, nullptr, nullptr, !isInTable && isNewSection_, false, isInTable, isInMerged_});
        isNewSection_ = isNewSection_ && isInTable;
    }
    void addNode(const Ref<Wrapper>& node, bool isInTable) { addAll(node->children, isInTable); }
    void addNode(const Ref<FieldBlock>& node, bool isInTable) { addAll(node->children, isInTable); }
    void addNode(const Ref<Table>& node, bool isInTable) {
        const std::size_t first = all.size();
        const bool wasInMerged = isInMerged_;
        for (std::size_t row = 0; row < node->rows.size(); ++row)
            for (std::size_t i = 0; i < node->rows[row]->cells.size(); ++i) {
                const Cell& cell = *node->rows[row]->cells[i];
                if (row > 0 && continues(cell))
                    continue;
                isInMerged_ = wasInMerged || mergedRows(node->rows, row, i).second > row + 1;
                add(cell.children, true);
            }
        isInMerged_ = wasInMerged;
        if (all.size() == first)
            return;
        all[first].startsSection = !isInTable && isNewSection_;
        isNewSection_ = isNewSection_ && isInTable;
        hasText_.back() = true;
    }

    const Document& document_;
    DerivedData derived_;
    StyleResolver resolver_;
    bool isNewSection_ = false, isInMerged_ = false;
    std::vector<bool> hasText_; // of the body and the cells around
    std::vector<std::optional<ExpectedLeaf>> lastHidden_;
};
std::vector<ExpectedLeaf> leavesOf(const Document& document) { return ExpectedLeaves(document).all; }

// A line with what it belongs to. A place is a column of a page: they are counted through the document.
struct Shown {
    std::size_t page = 0, place = 0, leaf = 0, index = 0, count = 0; // of the lines of the leaf
    const Line* line = nullptr;
    Emu top = 0;
    bool isClipped = false; // by a row of an exact height
    Emu least = 0;          // the height it needs with only the borders above it and those of its cells
    Rect column = {};
    const CellBox* cell = nullptr;
};

// At most this much of what is above a line on a page is borders: its own, and one for each cell around it.
Emu bordersAbove(const PageLayout& page, const PlacedFragment& item) {
    Emu thickest = 0;
    for (const TableLine& line : page.lines)
        if (line.isAcross)
            thickest = std::max(thickest, line.rect.height);
    Emu result = item.fragment->box ? roomOf(item.fragment->box->top) : 0;
    for (std::uint32_t cell = item.cell; cell != noCell; cell = page.cells[cell].around)
        result += 2 * thickest; // above it, and below it
    return result;
}

// In the order of the text. In a column they are in that order too, but a row goes on in the next one cell by
// cell.
std::vector<Shown> linesOf(const LayoutState& state, const std::vector<ExpectedLeaf>& leaves) {
    std::map<BlockId, std::size_t> indexes;
    for (std::size_t i = 0; i < leaves.size(); ++i)
        indexes[leaves[i].block] = i;
    std::vector<std::vector<Shown>> found(leaves.size());
    std::size_t place = 0;
    for (std::size_t page = 0; page < state.pages.size(); ++page) {
        std::optional<std::size_t> last;
        std::uint32_t column = 0;
        for (const PlacedFragment& item : state.pages[page]->items) {
            if (item.region == RegionKind::Note) // tests/support/notes.h has their rules
                continue;
            REQUIRE(item.inColumn >= column);
            REQUIRE(item.inColumn < state.pages[page]->columns.size());
            if (item.inColumn != column)
                last.reset();
            column = item.inColumn;
            const Rect& rect = state.pages[page]->columns[column].rect;
            if (item.cell == noCell)
                REQUIRE((item.origin.x == rect.x && item.width == rect.width));
            else
                REQUIRE(state.pages[page]->cells[item.cell].inColumn == column);
            REQUIRE_FALSE(item.fragment->lines.empty());
            if (item.isRepeated)
                continue;
            REQUIRE(indexes.contains(item.fragment->block));
            const std::size_t leaf = indexes[item.fragment->block];
            REQUIRE((!last || leaf > *last));
            REQUIRE((item.cell != noCell) == leaves[leaf].isInTable);
            last = leaf;
            for (const PlacedLine& line : item.fragment->lines)
                found[leaf].push_back({page, place + column, leaf, found[leaf].size(), 0, line.line.get(),
                                       item.origin.y + line.y,
                                       item.cell != noCell && state.pages[page]->cells[item.cell].isClipped,
                                       line.line->height + bordersAbove(*state.pages[page], item), rect,
                                       item.cell == noCell ? nullptr : &state.pages[page]->cells[item.cell]});
        }
        place += state.pages[page]->columns.size();
    }
    std::vector<Shown> result;
    for (std::vector<Shown>& lines : found) {
        REQUIRE_FALSE(lines.empty()); // none left out
        for (Shown& line : lines) {
            line.count = lines.size();
            result.push_back(line);
        }
    }
    return result;
}

// The cells of one table, or of the page, do not lie over one another, and hold their lines.
void checkCells(const PageLayout& page) {
    const auto end = [](const Rect& rect) { return rect.y + rect.height; };
    for (std::size_t i = 0; i < page.cells.size(); ++i) {
        const CellBox& a = page.cells[i];
        REQUIRE((a.around == noCell || a.around < i));
        REQUIRE((a.rect.width >= 0 && a.rect.height >= 0));
        for (std::size_t j = 0; j < i; ++j) {
            const CellBox& b = page.cells[j];
            // A table that is wider than its column reaches over the next one, where it can go on.
            if (a.around == b.around && a.table == b.table && a.inColumn == b.inColumn)
                REQUIRE((end(b.rect) <= a.rect.y || b.rect.x + b.rect.width <= a.rect.x ||
                         a.rect.x + a.rect.width <= b.rect.x));
        }
    }
    for (const PlacedFragment& item : page.items) {
        if (item.cell == noCell || page.cells[item.cell].isClipped)
            continue;
        const Rect& rect = page.cells[item.cell].rect;
        REQUIRE(item.origin.y >= rect.y);
        REQUIRE(item.width <= rect.width);
        const PlacedLine& last = item.fragment->lines.back();
        // One that is higher than the page reaches out of everything.
        REQUIRE((item.origin.y + last.y + last.line->height <= end(rect) || last.y == 0));
    }
}

// Each character is on exactly one line, and in one part of it unless it is a break.
void checkText(const std::vector<Shown>& lines, const std::vector<ExpectedLeaf>& leaves,
               const Document& document) {
    const DerivedData derived = computeDerivedData(document);
    StyleResolver resolver;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Line& line = *lines[i].line;
        const ExpectedLeaf& leaf = leaves[lines[i].leaf];
        if (!leaf.paragraph) {
            REQUIRE(lines[i].count == 1);
            continue;
        }
        REQUIRE(line.begin == (lines[i].index == 0 ? 0 : lines[i - 1].line->end));
        const InlineContent content =
            inlineContent(document, *leaf.paragraph, derived, RevisionView::AllMarkup, resolver);
        if (lines[i].index + 1 == lines[i].count)
            REQUIRE(line.end == content.text.size());
        std::vector<LinePart> parts;
        std::ranges::copy_if(line.parts, std::back_inserter(parts),
                             [](const LinePart& part) { return part.kind != LinePart::Kind::Label; });
        std::ranges::sort(parts, {}, &LinePart::begin);
        std::uint32_t at = line.begin;
        for (const LinePart& part : parts) {
            REQUIRE(part.begin == at);
            at = part.end;
        }
        const bool endsWithBreak = at < line.end && (content.text[at] == u'\n' || line.endsPage);
        REQUIRE(at + (endsWithBreak ? 1 : 0) == line.end);
        REQUIRE((line.end > line.begin || content.text.empty() || line.begin == content.text.size()));
    }
}

// Whether the rules let a column end before this line. It is not the first one of all.
bool mayBreak(const std::vector<Shown>& lines, std::size_t at, const std::vector<ExpectedLeaf>& leaves) {
    const Shown& line = lines[at];
    if (leaves[line.leaf].isInTable) // a row can be split or moved
        return line.index != 0 || !leaves[lines[at - 1].leaf].props || leaves[lines[at - 1].leaf].isInTable ||
               !leaves[lines[at - 1].leaf].props->keepWithNext.value_or(false);
    if (line.index == 0) {
        const Ref<ParagraphProps>& above = leaves[line.leaf - 1].props;
        return !above || leaves[line.leaf - 1].isInTable || !above->keepWithNext.value_or(false);
    }
    const ParagraphProps& props = *leaves[line.leaf].props;
    return !props.keepLinesTogether.value_or(false) &&
           (!props.widowControl.value_or(false) || (line.index != 1 && line.index + 1 != line.count));
}

void checkColumnEnds(const LayoutState& state, const std::vector<Shown>& lines,
                     const std::vector<ExpectedLeaf>& leaves) {
    const auto startOf = [&](const ExpectedLeaf& leaf) {
        const auto found = std::ranges::find(state.leaves->all, leaf.block, &Leaf::id);
        return state.leaves->sections.at(found->section)->start.value_or(SectionStart::NextPage);
    };
    const bool hasNotes =
        std::ranges::any_of(state.pages, [](const Ref<PageLayout>& page) { return !page->notes.empty(); });
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const Shown &above = lines[i - 1], &line = lines[i];
        const bool isSection = line.index == 0 && leaves[line.leaf].startsSection;
        const bool isBroken = above.line->endsPage && !leaves[above.leaf].isInTable;
        const bool mustBreak = isBroken || isSection || (line.index == 0 && leaves[line.leaf].startsPage);
        const bool mustEndPage = (isBroken && !above.line->endsColumn) ||
                                 (line.index == 0 && leaves[line.leaf].startsPage) ||
                                 (isSection && startOf(leaves[line.leaf]) != SectionStart::Continuous);
        INFO("line " << i << " on page " << line.page);
        REQUIRE((!mustEndPage || line.page > above.page));
        // The parts of a row are on one page after the other, but for pages with only notes.
        if (leaves[line.leaf].isInTable && leaves[above.leaf].isInTable) {
            if (above.leaf != line.leaf || line.page <= above.page + 1)
                continue; // cells beside each other, on one page or several
            // A line can wait for a page with room for its note, and what is beside it goes on. NotesCheck
            // and checkText() see to these.
            if (hasNotes)
                continue;
            // Else a page has nothing of a cell only if the box there is too low for the next line. A merged
            // one may have no box: a row ends there that need not wait for it.
            const Emu needed = line.top + line.line->height - line.cell->rect.y;
            for (std::size_t page = above.page + 1; page < line.page; ++page) {
                bool hasBox = false;
                for (const CellBox& cell : state.pages[page]->cells)
                    if (!cell.isRepeated && cell.table == line.cell->table &&
                        cell.column == line.cell->column) {
                        REQUIRE(std::min(cell.rect.height, state.pages[page]->body.rect.height) < needed);
                        hasBox = true;
                    }
                REQUIRE((hasBox || leaves[line.leaf].isInMerged));
            }
            continue;
        }
        if (leaves[line.leaf].isInTable || leaves[above.leaf].isInTable) {
            // The last cell of a table need not be the longest.
            REQUIRE(line.place >= above.place);
            REQUIRE((!mustBreak || line.place > above.place));
            continue;
        }
        if (line.place == above.place) {
            REQUIRE_FALSE(mustBreak);
            REQUIRE(line.top >= above.top + above.line->height);
            continue;
        }
        // There can be an empty page before a section, pages with only notes or floats, and pages end with
        // columns that have no text.
        std::size_t blanks = 0;
        for (std::size_t page = above.page + 1; page < line.page; ++page) {
            blanks += state.pages[page]->isBlank() ? 1U : 0U;
            REQUIRE((state.pages[page]->isBlank() || !state.pages[page]->notes.empty() ||
                     hasFloatForText(*state.pages[page])));
        }
        REQUIRE(blanks <= 1);
        REQUIRE((line.page == above.page || state.pages[line.page]->start.isAfterBreak == mustBreak));
        if (mustBreak || mayBreak(lines, i, leaves))
            continue;
        // Broken where it is not allowed: then it was allowed nowhere in that column.
        for (std::size_t j = i - 1; j > 0 && lines[j - 1].place == above.place; --j)
            REQUIRE_FALSE(mayBreak(lines, j, leaves));
    }
}

struct Joined {
    std::size_t all = 0, overHidden = 0; // those with a hidden paragraph between them
};

// Each part of a box goes around its lines, and meets the parts above and below of the same box.
Joined checkBoxes(const LayoutState& state) {
    Joined joined;
    const auto leafOf = [&state](const PlacedFragment& item) {
        return std::ranges::find(state.leaves->all, item.fragment->block, &Leaf::id);
    };
    struct Above { // the fragment before in the same cell, or in the column outside of tables
        std::optional<ParagraphBox> box;
        Emu end = 0;
        Border bottom;
        const PlacedFragment* item = nullptr;
    };
    for (const Ref<PageLayout>& page : state.pages) {
        std::map<std::uint32_t, Above> regions; // by cell
        std::uint32_t column = 0;
        for (const PlacedFragment& item : page->items) {
            if (item.region == RegionKind::Note)
                continue;
            if (std::exchange(column, item.inColumn) != item.inColumn)
                regions.clear();
            const Fragment& shown = *item.fragment;
            for (std::uint32_t cell = item.cell; cell != noCell;) { // the table comes between those around it
                cell = page->cells[cell].around;
                regions[cell] = {};
            }
            const bool isFirst = !regions.contains(item.cell);
            const Above above = std::exchange(regions[item.cell], {});
            REQUIRE(shown.box.has_value() == (shown.props && hasBox(*shown.props)));
            if (!shown.box)
                continue;
            const ParagraphBox box = shown.box.value_or(ParagraphBox());
            const Emu top = item.origin.y + box.rect.y, end = top + box.rect.height;
            const PlacedLine& last = shown.lines.back();
            REQUIRE(top <= item.origin.y);
            REQUIRE(end >= item.origin.y + last.y + last.line->height);
            if (isFirst && item.cell != noCell) {
                REQUIRE((!box.goesOn || page->start.inside || item.inColumn > 0));
            } else if (isFirst && item.inColumn > 0) {
                REQUIRE((!box.goesOn || top == page->columns[item.inColumn].rect.y));
            } else if (isFirst) {
                REQUIRE(box.goesOn == (page->start.isInBox || page->start.offset > 0));
                REQUIRE((!box.goesOn || top == page->body.rect.y));
            } else if (!above.box) {
                REQUIRE_FALSE(box.goesOn);
            } else if (box.goesOn) {
                REQUIRE(above.end == top);
                REQUIRE(above.box->bottom == Border{});
                REQUIRE((above.box->rect.x == box.rect.x && above.box->rect.width == box.rect.width));
                REQUIRE((above.box->left == box.left && above.box->right == box.right));
                ++joined.all;
                joined.overHidden += leafOf(item) - leafOf(*above.item) > 1 ? 1U : 0U;
            } else {
                REQUIRE(above.end <= top);
                REQUIRE(above.box->bottom == above.bottom);
            }
            regions[item.cell] = {box, end, shown.props->borderBottom.value_or(Border()), &item};
        }
    }
    return joined;
}

// What was on the pages that were checked.
struct Counts {
    std::size_t bands = 0, blanks = 0, noted = 0; // below others, empty pages, and notes on pages
    std::size_t onlyFloats = 0;
    std::size_t pages = 0, unbroken = 0, hidden = 0, inTables = 0, split = 0, repeated = 0;
    Joined joined;
};

void check(const Document& document, Counts& counts) {
    FakeShaper shaper;
    const LayoutState state = layoutAll(document, computeDerivedData(document), shaper);
    const std::vector<ExpectedLeaf> leaves = leavesOf(document);
    const std::vector<Shown> lines = linesOf(state, leaves);
    checkText(lines, leaves, document);
    checkColumnEnds(state, lines, leaves);
    REQUIRE(NotesCheck(state).problem() == "");
    const Joined here = checkBoxes(state);
    counts.joined.all += here.all;
    counts.joined.overHidden += here.overHidden;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Rect &page = state.pages[lines[i].page]->body.rect, &place = lines[i].column;
        const bool isAlone = (i == 0 || lines[i - 1].place != lines[i].place) &&
                             (i + 1 == lines.size() || lines[i + 1].place != lines[i].place);
        const bool isExcused =
            leaves[lines[i].leaf].isInTable ? lines[i].isClipped || lines[i].least > page.height : isAlone;
        REQUIRE((isExcused || lines[i].top + lines[i].line->height <= place.y + place.height));
    }
    for (std::size_t i = 0; i < state.pages.size(); ++i) {
        const PageLayout& page = *state.pages[i];
        if (i > 0)
            REQUIRE(state.pages[i - 1]->end == page.start);
        if (page.isBlank()) {
            REQUIRE(page.start == page.end);
            ++counts.blanks;
            continue;
        }
        checkCells(page);
        for (std::size_t j = 1; j < page.columns.size(); ++j) {
            const BodyColumn &left = page.columns[j - 1], &right = page.columns[j];
            const bool isBelow = right.band == left.band + 1;
            REQUIRE((isBelow ? right.rect.y >= left.rect.y + left.rect.height
                             : right.band == left.band && right.rect.y == left.rect.y &&
                                   right.rect.x >= left.rect.x + left.rect.width));
            counts.bands += isBelow ? 1U : 0U;
        }
        counts.noted += page.notes.size();
        const auto first = std::ranges::find_if(page.items, [](const PlacedFragment& item) {
            return !item.isRepeated && item.region == RegionKind::Body;
        });
        const bool hasCells = std::ranges::any_of(
            page.cells, [](const CellBox& cell) { return cell.region == RegionKind::Body; });
        // Only the rest of notes, or floats that leave no room.
        if (first == page.items.end() && !hasCells && (!page.notes.empty() || hasFloatForText(page))) {
            REQUIRE(page.start.block == page.end.block);
            counts.onlyFloats += hasFloatForText(page) ? 1U : 0U;
            continue;
        }
        REQUIRE((first != page.items.end() || !page.cells.empty()));
        const auto start = std::ranges::find(state.leaves->all, page.start.block, &Leaf::id);
        REQUIRE(start != state.leaves->all.end());
        if (!start->place.table) { // a row can begin with cells that show nothing here
            REQUIRE(first != page.items.end());
            REQUIRE(page.start.block == first->fragment->block);
            REQUIRE(page.start.offset == first->fragment->lines[0].line->begin);
        }
        counts.inTables += page.cells.size();
        counts.split += page.start.inside ? 1U : 0U;
        counts.repeated +=
            static_cast<std::size_t>(std::ranges::count(page.cells, true, &CellBox::isRepeated));
    }
    counts.pages += state.pages.size();
    counts.unbroken += leaves.size();
    counts.hidden += Leaves(document).all.size() - leaves.size();
}

} // namespace

TEMPLATE_TEST_CASE_SIG("the pages of random documents have all text in order and keep to the rules", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3) {
    const bool hasColumns = part > 1;
    Counts counts;
    for (std::uint32_t seed = part * 150 + 1; seed <= (part + 1) * 150; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        Document document = withTableLooks(withLayout(property::startDocument(seed), random), random,
                                           seed % 8, seed % 2 == 0);
        if (hasColumns)
            document = withRandomColumns(document, random);
        check(document, counts);
    }
    CAPTURE(counts.bands, counts.blanks, counts.noted, counts.onlyFloats);
    CHECK(counts.noted > 20);
    CHECK((!hasColumns || counts.bands > 20));
    CHECK((!hasColumns || counts.blanks > 5));
    CHECK(counts.pages > 1500);
    CHECK(counts.unbroken > 500);
    CHECK(counts.hidden > 100);
    CHECK(counts.inTables > 500);
    CHECK(counts.split > 50);
    CHECK(counts.repeated > (hasColumns ? 25U : 50U));
    CHECK(counts.joined.all > (hasColumns ? 50U : 100U)); // sections part them
    CHECK(counts.joined.overHidden > (hasColumns ? 10U : 30U));
}

TEMPLATE_TEST_CASE_SIG(
    "the pages of random tables of merged cells have all text in order and keep to the rules", "",
    ((std::uint32_t part), part), 0, 1, 2, 3) {
    const bool hasNotes = part > 1;
    Counts counts;
    for (std::uint32_t seed = part * 150 + 1; seed <= (part + 1) * 150; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        Document document = withMergedTables(withLayout(doc(p(u"end")), random), random);
        if (part == 3)
            document = withRandomColumns(document, random);
        if (hasNotes)
            document = withRandomNotes(document, random);
        check(document, counts);
    }
    CAPTURE(counts.noted);
    CHECK((!hasNotes || counts.noted > 1000));
    CHECK(counts.pages > 1000);
    CHECK(counts.split > 500);
    CHECK(counts.repeated > 50);
}
