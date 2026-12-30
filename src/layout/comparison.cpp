#include "layout/comparison.h"

#include "core/style/resolver.h"
#include "layout/inline_content_cache.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <variant>
#include <vector>

namespace de {

namespace {

// Whether leaves of two versions look the same.
class Looks {
public:
    Looks(const LayoutState& before, const LayoutState& after) : before_(before), after_(after) {}

    // But for the numbers of their notes and for their sections.
    bool isSame(const Leaf& a, const Leaf& b) {
        return isSameInNote(a, b) && (!a.hasNotes || hasSameNotes(**a.paragraph));
    }

    bool isSameNote(StoryId id) {
        const auto [found, isNew] = notes_.try_emplace(id, false);
        if (isNew)
            found->second = looksSame(before_.document.stories->find(id), after_.document.stories->find(id));
        return found->second;
    }

private:
    bool hasSameNotes(const Paragraph& paragraph) {
        bool result = true;
        eachNote(paragraph.objects, [&](const NoteRef& note) { result = result && isSameNote(note.story); });
        return result;
    }

    // A reference in a note shows only its number, and what it refers to is on no page.
    bool isSameInNote(const Leaf& a, const Leaf& b) {
        if (!a.paragraph != !b.paragraph || !(a.place == b.place))
            return false;
        if (!a.paragraph)
            return a.opaque == b.opaque;
        return *a.paragraph == *b.paragraph && hasSameList(a) &&
               (!a.hasFields || hasSameValues(**a.paragraph));
    }

    bool looksSame(const Ref<Story>& a, const Ref<Story>& b) {
        if (!a || !b)
            return a == b;
        if (a->hasNumber != b->hasNumber || !isEqual(a->numberLook, b->numberLook))
            return false;
        const Leaves before(*a, before_.document.finalSection), after(*b, after_.document.finalSection);
        return std::ranges::equal(before.all, after.all,
                                  [this](const Leaf& x, const Leaf& y) { return isSameInNote(x, y); }) &&
               (a == b || !hasTables(*a, *b));
    }
    // Leaves do not say what rows look like.
    static bool hasTables(const Story& a, const Story& b) {
        const auto isIn = [](const Story& story) {
            return std::ranges::any_of(story.blocks, [](const Block& each) {
                return !std::holds_alternative<Ref<Paragraph>>(each);
            });
        };
        return isIn(a) || isIn(b);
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
            if (!a != !b || (a && *a != *b) ||
                before_.derived.extraWidth(paragraph.id, i) != after_.derived.extraWidth(paragraph.id, i))
                return false;
        }
        return true;
    }

    const LayoutState &before_, &after_;
    StyleResolver resolverBefore_, resolverAfter_;
    std::map<StoryId, bool> notes_; // those that were looked at
};

class Comparison {
public:
    Comparison(const LayoutState& before, LayoutState& after, TableFlow& tables)
        : before_(before), after_(after), tables_(tables), looks_(before, after) {}

    Unchanged run() {
        const std::vector<Leaf>&a = before_.leaves->all, &b = after_.leaves->all;
        const std::size_t count = std::min(a.size(), b.size());
        Unchanged result;
        after_.columns.resize(after_.leaves->tables.size());
        if (before_.document.styles != after_.document.styles ||
            before_.document.settings->defaultTabStop != after_.document.settings->defaultTabStop ||
            before_.document.settings->footnotes != after_.document.settings->footnotes)
            return result;
        while (result.front < count && isSame(a[result.front], b[result.front]))
            ++result.front;
        while (result.front + result.back < count &&
               isSame(a[a.size() - 1 - result.back], b[b.size() - 1 - result.back]))
            ++result.back;
        if (result.front == count && a.size() == b.size()) // only rows can differ
            result.back = count;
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
        if (index == 0 || !hasSameColumns(old->table, row->table) ||
            !hasSameHeader(oldTable, table, index,
                           static_cast<std::uint32_t>(indexOf(a, *old) - oldTable.firstRow)))
            return end;
        // The border above the row is also that of the row above it, as is what is merged.
        const Row& above = nodeOf(b, table.firstRow + index - 1);
        const Row& oldAbove = nodeOf(a, oldTable.firstRow + index - 1);
        return looksAlike(above, oldAbove) ? leaf : row->end;
    }

    // Whether two rows do the same to those beside them.
    static bool looksAlike(const Row& a, const Row& b) {
        return &a == &b || (isEqual(a.props, b.props) &&
                            std::ranges::equal(a.cells, b.cells, [](const Ref<Cell>& x, const Ref<Cell>& y) {
                                return isEqual(x->props, y->props);
                            }));
    }

    // Whether the header rows of a table are the same on pages from this row on, with all that decides how
    // they are laid out: the rows merged with them, and the borders of the row behind these.
    bool hasSameHeader(const LeafTable& before, const LeafTable& after, std::uint32_t row,
                       std::uint32_t oldRow) {
        const Leaves &a = *before_.leaves, &b = *after_.leaves;
        const Table &old = **before.table, &now = **after.table;
        const std::uint32_t count = tables_.headersOf(now, row);
        if (count != tables_.headersOf(old, oldRow) || (count > row && row != oldRow))
            return false;
        if (count == 0)
            return true;
        std::uint32_t end = count;
        while (tables_.isMergedUp(now, end))
            ++end;
        if (old.rows.size() < end || (old.rows.size() == end) != (now.rows.size() == end))
            return false;
        for (std::uint32_t i = 0; i < end; ++i) {
            const LeafRow &x = a.rows[before.firstRow + i], &y = b.rows[after.firstRow + i];
            if (old.rows[i] != now.rows[i])
                return false;
            for (std::size_t leaf = 0; leaf < x.end - x.first; ++leaf)
                if (!isSame(a.all[x.first + leaf], b.all[y.first + leaf]))
                    return false;
        }
        return end == now.rows.size() || looksAlike(*old.rows[end], *now.rows[end]);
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
        return isEqual(before_.leaves->sections[a.section], after_.leaves->sections[b.section]) &&
               looks_.isSame(a, b);
    }

    const LayoutState& before_;
    LayoutState& after_;
    TableFlow& tables_;
    Looks looks_;
};

} // namespace

Unchanged unchangedLeaves(const LayoutState& before, LayoutState& after, TableFlow& tables) {
    return Comparison(before, after, tables).run();
}

bool hasSameNotes(const LayoutState& before, const LayoutState& after, const NotesLeft& notes) {
    if (notes.isEmpty())
        return true;
    Looks looks(before, after);
    return std::all_of(notes.all->begin() + static_cast<std::ptrdiff_t>(notes.next), notes.all->end(),
                       [&looks](const NoteUse& each) { return looks.isSameNote(each.story); });
}

} // namespace de
