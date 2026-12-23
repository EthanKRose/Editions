#include "layout/comparison.h"

#include "core/style/resolver.h"
#include "layout/inline_content_cache.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace de {

namespace {

class Comparison {
public:
    Comparison(const LayoutState& before, LayoutState& after, TableFlow& tables)
        : before_(before), after_(after), tables_(tables) {}

    Unchanged run() {
        const std::vector<Leaf>&a = before_.leaves->all, &b = after_.leaves->all;
        const std::size_t count = std::min(a.size(), b.size());
        Unchanged result;
        after_.columns.resize(after_.leaves->tables.size());
        if (before_.document.styles != after_.document.styles ||
            before_.document.settings->defaultTabStop != after_.document.settings->defaultTabStop)
            return result;
        while (result.front < count && isSame(a[result.front], b[result.front]))
            ++result.front;
        while (result.front + result.back < count &&
               isSame(a[a.size() - 1 - result.back], b[b.size() - 1 - result.back]))
            ++result.back;
        compareRows(result);
        result.front = wholeRowsUpTo(result.front);
        result.back = b.size() - wholeRowsFrom(b.size() - result.back);
        takeColumns(result);
        return result;
    }

private:
    static const Table& tableOf(const Leaves& leaves, const LeafRow& row) {
        return **leaves.tables[row.table].table;
    }
    static std::size_t indexOf(const Leaves& leaves, const LeafRow& row) {
        return static_cast<std::size_t>(&row - leaves.rows.data());
    }
    static std::size_t firstRowOf(const Leaves& leaves, const LeafRow& row) {
        return leaves.tables[row.table].firstRow;
    }
    static const Row& nodeOf(const Leaves& leaves, std::size_t row) {
        const LeafRow& found = leaves.rows[row];
        return *tableOf(leaves, found).rows[row - firstRowOf(leaves, found)];
    }

    // Leaves say nothing of the properties of rows and cells, nor of the grid.
    void compareRows(Unchanged& result) const {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        const auto isSameRow = [&](std::size_t i, std::size_t j) {
            return &nodeOf(a, i) == &nodeOf(b, j) && tableOf(a, a.rows[i]).grid == tableOf(b, b.rows[j]).grid;
        };
        const std::size_t count = std::min(a.rows.size(), b.rows.size());
        for (std::size_t i = 0; i < count && b.rows[i].first < result.front; ++i)
            if (a.rows[i].first != b.rows[i].first || !isSameRow(i, i)) {
                result.front = std::min(a.rows[i].first, b.rows[i].first);
                break;
            }
        for (std::size_t i = 1; i <= count && b.all.size() - b.rows[b.rows.size() - i].end < result.back;
             ++i) {
            const std::size_t inA = a.rows.size() - i, inB = b.rows.size() - i;
            const std::size_t behindA = a.all.size() - a.rows[inA].end,
                              behindB = b.all.size() - b.rows[inB].end;
            if (behindA != behindB || !isSameRow(inA, inB)) {
                result.back = std::min(behindA, behindB);
                break;
            }
        }
    }

    // Whether a table of which some rows are the same has the same columns too: a word in another row can
    // make them wider.
    bool hasSameColumns(std::size_t before, std::size_t after) {
        const Ref<std::vector<Emu>>& old = before_.columns[before];
        if (!old) // no page has it yet
            return false;
        Ref<std::vector<Emu>>& now = after_.columns[after];
        if (!now)
            now = tables_.columnsOf(after);
        return *old == *now;
    }

    // This leaf, before which all are the same, or one before it where a row begins that is not.
    std::size_t wholeRowsUpTo(std::size_t leaf) {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        const LeafRow* last = leaf > 0 ? b.rowOf(leaf - 1) : nullptr;
        const LeafRow* old = leaf > 0 ? a.rowOf(leaf - 1) : nullptr;
        if (!last || !old || (a.tables[old->table].end <= leaf && b.tables[last->table].end <= leaf))
            return leaf;
        if (!hasSameColumns(old->table, last->table))
            return b.tables[last->table].first;
        return last->end > leaf || old->end > leaf ? last->first : leaf;
    }

    // This leaf, from which on all are the same, or one behind it.
    std::size_t wholeRowsFrom(std::size_t leaf) {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        const std::size_t moved = a.all.size() - b.all.size(); // may wrap around
        const LeafRow* row = leaf < b.all.size() ? b.rowOf(leaf) : nullptr;
        if (!row || b.tables[row->table].first == leaf)
            return leaf;
        const LeafTable& table = b.tables[row->table];
        const std::size_t end = table.end;
        if (row->first < leaf) {
            leaf = row->end;
            if (leaf >= end)
                return end;
            row = b.rowOf(leaf);
        }
        const LeafRow* old = a.rowOf(leaf + moved);
        const LeafTable& oldTable = a.tables[old->table];
        const auto index = static_cast<std::uint32_t>(indexOf(b, *row) - table.firstRow);
        if (index == 0 || !hasSameColumns(old->table, row->table) || !hasSameHeader(oldTable, table, index))
            return end;
        // The border above the row is also that of the row above it, as is what is merged.
        const Row& above = nodeOf(b, table.firstRow + index - 1);
        const Row& oldAbove = nodeOf(a, oldTable.firstRow + index - 1);
        const auto isAlike = [](const Ref<Cell>& x, const Ref<Cell>& y) {
            return isEqual(x->props, y->props);
        };
        const bool isSameAbove =
            &above == &oldAbove || (isEqual(above.props, oldAbove.props) &&
                                    std::ranges::equal(above.cells, oldAbove.cells, isAlike));
        return isSameAbove ? leaf : row->end;
    }

    // Of the header rows before this row.
    bool hasSameHeader(const LeafTable& before, const LeafTable& after, std::uint32_t row) {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        const std::uint32_t count = tables_.headersOf(**after.table, row);
        if (count != tables_.headersOf(**before.table, row))
            return false;
        for (std::uint32_t i = 0; i < std::min(count, row); ++i) {
            const LeafRow &x = a.rows[before.firstRow + i], &y = b.rows[after.firstRow + i];
            if (&nodeOf(a, before.firstRow + i) != &nodeOf(b, after.firstRow + i))
                return false;
            for (std::size_t leaf = 0; leaf < x.end - x.first; ++leaf)
                if (!isSame(a.all[x.first + leaf], b.all[y.first + leaf]))
                    return false;
        }
        return true;
    }

    void takeColumns(const Unchanged& unchanged) {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        for (std::size_t i = 0; i < b.tables.size(); ++i) {
            const std::size_t fromEnd = b.tables.size() - i;
            if (after_.columns[i])
                continue;
            if (i < a.tables.size() && b.tables[i].end <= unchanged.front)
                after_.columns[i] = before_.columns[i];
            else if (fromEnd <= a.tables.size() && b.tables[i].first >= b.all.size() - unchanged.back)
                after_.columns[i] = before_.columns[a.tables.size() - fromEnd];
        }
    }

    bool isSame(const Leaf& a, const Leaf& b) {
        if (!a.paragraph != !b.paragraph || !(a.place == b.place) ||
            !isEqual(before_.leaves->sections[a.section], after_.leaves->sections[b.section]))
            return false;
        if (!a.paragraph)
            return a.opaque == b.opaque;
        return *a.paragraph == *b.paragraph && hasSameList(a) &&
               (!a.hasFields || hasSameValues(**a.paragraph));
    }

    // Whether the lists do the same to a paragraph that is the same.
    bool hasSameList(const Leaf& leaf) {
        const Paragraph& paragraph = **leaf.paragraph;
        if (before_.derived.labels != after_.derived.labels) {
            const ListLabel* a = before_.derived.label(paragraph.id);
            const ListLabel* b = after_.derived.label(paragraph.id);
            if (!a != !b || (a && !(*a == *b)))
                return false;
        }
        if (before_.document.numbering == after_.document.numbering)
            return true;
        const auto isSameIn = [&](const auto& resolve) {
            return isEqual(resolve(resolverBefore_, before_.document),
                           resolve(resolverAfter_, after_.document));
        };
        return isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.paragraph(document, paragraph.props, leaf.place);
               }) &&
               isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.label(document, paragraph.props, paragraph.mark.props, leaf.place);
               });
    }

    bool hasSameValues(const Paragraph& paragraph) const {
        for (std::uint32_t i = 0; i < paragraph.text.size(); ++i) {
            if (paragraph.text[i] != u'\uFFFC')
                continue;
            const FieldValue* a = before_.derived.value(paragraph.id, i);
            const FieldValue* b = after_.derived.value(paragraph.id, i);
            if (!a != !b || (a && *a != *b))
                return false;
        }
        return true;
    }

    const LayoutState& before_;
    LayoutState& after_;
    TableFlow& tables_;
    StyleResolver resolverBefore_, resolverAfter_;
};

} // namespace

Unchanged unchangedLeaves(const LayoutState& before, LayoutState& after, TableFlow& tables) {
    return Comparison(before, after, tables).run();
}

} // namespace de
