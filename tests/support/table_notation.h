#pragma once

#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/model/validate.h"
#include "support/build.h"
#include "support/notation.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// One table with merged cells as readable text, between the paragraphs `before` and `after`. Each column of
// the grid is one sign wide, but for the marks in front:
//
//     . _a- @b / . ^c- d
//
// a      a cell with this letter, * an empty one; each - after it is one more column that it spans
// _a ^c  c continues the merge that a starts; the letter c in it is hidden
// .      a column that the row leaves empty: before its first cell gridBefore, after the last gridAfter
// ()     a row without cells and columns
// /      the next row
// @      caret; [ and ] anchor and head of a selection. All are at the start of the cell they stand before.
// + & ~ %  before the letter: a cell that is inserted by Ann or Bo, or deleted by Ann or Bo; the same before
// a
//          colon at the start of a row: that row
//
// Without the table, the text is that of the paragraphs around it: before / @after.
namespace de::test::tables {

struct Case {
    Document document;
    Selection selection;
};

inline constexpr std::string_view markSigns = "+&~%";

// Switches the mark of the sign, if it is one.
inline bool toggle(notation::RevisionFlags& flags, char16_t sign) {
    const std::size_t index = sign < 0x7F ? markSigns.find(static_cast<char>(sign)) : std::string_view::npos;
    if (index == std::string_view::npos)
        return false;
    flags.at(index) = !flags.at(index);
    return true;
}
inline std::string printMarks(const Ref<RevisionMarks>& marks) {
    const notation::RevisionFlags flags = notation::flagsOf(marks);
    std::string result;
    for (std::size_t i = 0; i < markSigns.size(); ++i)
        if (flags.at(i))
            result += markSigns[i];
    return result;
}

inline Row parseRow(std::u16string_view text, std::uint64_t& nextId, Selection& selection) {
    Row result;
    result.id = {nextId++};
    RowProps props;
    std::size_t first = 0;
    if (const std::size_t colon = text.find(u':'); colon != std::u16string_view::npos) {
        notation::RevisionFlags flags{};
        for (; first < colon; ++first)
            toggle(flags, text[first]);
        result.marks = notation::marksOf(flags);
        ++first;
    }
    for (std::size_t i = first; i < text.size();) {
        if (text[i] == u' ' || text[i] == u'(' || text[i] == u')') {
            ++i;
            continue;
        }
        if (text[i] == u'.') {
            std::optional<std::uint32_t>& gap = result.cells.empty() ? props.gridBefore : props.gridAfter;
            gap = gap.value_or(0) + 1;
            ++i;
            continue;
        }
        Cell next;
        next.id = {nextId++};
        Paragraph content;
        content.id = {nextId++};
        CellProps look;
        notation::RevisionFlags flags{};
        const Position here{content.id, 0};
        for (;; ++i) {
            const char16_t sign = text.at(i);
            if (sign == u'@')
                selection = {here, here};
            else if (sign == u'[')
                selection.anchor = here;
            else if (sign == u']')
                selection.head = here;
            else if (sign == u'_')
                look.verticalMerge = VerticalMerge::Start;
            else if (sign == u'^')
                look.verticalMerge = VerticalMerge::Continue;
            else if (!toggle(flags, sign))
                break;
        }
        if (text[i] != u'*') {
            const BlockId id = content.id;
            content = p(std::u16string(1, text[i]));
            content.id = id;
        }
        std::uint32_t span = 1;
        for (++i; i < text.size() && text[i] == u'-'; ++i)
            ++span;
        if (span > 1)
            look.gridSpan = span;
        next.props = ref(look);
        next.marks = notation::marksOf(flags);
        next.children = blocks(content);
        result.cells.push_back(ref(std::move(next)));
    }
    result.props = ref(props);
    return result;
}

inline std::size_t widthOf(const Row& row) {
    std::size_t result = row.props->gridBefore.value_or(0) + row.props->gridAfter.value_or(0);
    for (const Ref<Cell>& each : row.cells)
        result += each->props->gridSpan.value_or(1);
    return result;
}

// The table is block 2. Its columns are 72 pt wide.
inline Case parse(std::u16string_view text) {
    Case result;
    Table table;
    table.id = {2};
    std::uint64_t nextId = 4;
    for (std::size_t from = 0; from <= text.size();) {
        const std::size_t to = std::min(text.find(u'/', from), text.size());
        const Row row = parseRow(text.substr(from, to - from), nextId, result.selection);
        table.grid.resize(std::max(table.grid.size(), widthOf(row)), fromPoints(72));
        table.rows.push_back(ref(row));
        from = to + 1;
    }
    Paragraph before = p(u"before");
    before.id = {1};
    Paragraph after = p(u"after");
    after.id = {3};
    result.document = notation::emptyDocument();
    Story body{{1}, StoryKind::Body, blocks(before, std::move(table), after), {}};
    result.document.stories = ref(StoryMap({ref(std::move(body))}));
    if (result.selection.head.block == BlockId{})
        result.selection = {{{1}, 0}, {{1}, 0}};
    return result;
}

inline std::string marksAt(const Paragraph& paragraph, const Selection& selection) {
    const auto isAt = [&paragraph](Position at) { return at.block == paragraph.id; };
    if (selection.anchor == selection.head)
        return isAt(selection.head) ? "@" : "";
    return std::string(isAt(selection.anchor) ? "[" : "") + (isAt(selection.head) ? "]" : "");
}

// A letter that is not ASCII as its number.
inline std::string printText(const Paragraph& paragraph) {
    std::string result;
    for (const char16_t unit : paragraph.text)
        result += unit < 0x7F ? std::string(1, static_cast<char>(unit))
                              : "\\" + std::to_string(static_cast<unsigned>(unit));
    return result.empty() ? "*" : result;
}

// The paragraph with the letter of the cell: the first one that is not in a table inside the cell.
inline const Paragraph& contentOf(const Cell& cell) {
    std::size_t at = 0;
    while (std::holds_alternative<Ref<Table>>(cell.children.at(at)))
        ++at;
    return get<Paragraph>(cell.children, at);
}

inline std::string print(const Table& table, const Selection& selection) {
    std::string result;
    for (const Ref<Row>& row : table.rows) {
        if (row != table.rows.front())
            result += " / ";
        if (row->marks)
            result += printMarks(row->marks) + ": ";
        std::vector<std::string> signs(row->props->gridBefore.value_or(0), ".");
        for (const Ref<Cell>& each : row->cells) {
            const Paragraph& content = contentOf(*each);
            std::string sign = marksAt(content, selection);
            if (each->props->verticalMerge)
                sign += each->props->verticalMerge == VerticalMerge::Start ? "_" : "^";
            sign += printMarks(each->marks);
            sign += printText(content);
            sign.append(each->props->gridSpan.value_or(1) - 1, '-');
            signs.push_back(sign);
        }
        signs.insert(signs.end(), row->props->gridAfter.value_or(0), ".");
        if (signs.empty())
            signs.emplace_back("()");
        for (std::size_t i = 0; i < signs.size(); ++i)
            result += (i > 0 ? " " : "") + signs[i];
    }
    return result;
}

// Of a document as parse() makes it, perhaps without its table.
inline std::string print(const Document& document, const Selection& selection) {
    std::string around;
    for (const Block& each : body(document)) {
        if (const auto* table = std::get_if<Ref<Table>>(&each))
            return print(**table, selection);
        const Paragraph& paragraph = *std::get<Ref<Paragraph>>(each);
        around += (around.empty() ? "" : " / ") + marksAt(paragraph, selection) + printText(paragraph);
    }
    return around;
}

inline const Table& tableOf(const Document& document) { return get<Table>(body(document), 1); }

// The case with another version of its table.
template <class Change> Case withTable(Case start, const Change& change) {
    Table table = tableOf(start.document);
    change(table);
    start.document = withBody(start.document, body(start.document).replace(1, ref(std::move(table))));
    return start;
}
template <class Change> void changeRow(Table& table, std::size_t index, const Change& change) {
    Row row = *table.rows.at(index);
    change(row);
    table.rows.at(index) = ref(std::move(row));
}
// The case with this grid, and the width that it gives on every cell and beside the cells.
inline Case withWidths(Case start, const std::vector<Emu>& grid) {
    const auto lengthOf = [](Emu value) { return TableWidth{WidthKind::Length, value}; };
    return withTable(std::move(start), [&](Table& table) {
        table.grid = grid;
        TableProps whole = *table.props;
        whole.width = lengthOf(std::accumulate(grid.begin(), grid.end(), Emu{0}));
        table.props = ref(whole);
        for (std::size_t i = 0; i < table.rows.size(); ++i) {
            auto at = grid.begin();
            const auto next = [&](std::uint32_t span) {
                const auto from = std::exchange(at, at + static_cast<std::ptrdiff_t>(span));
                return lengthOf(std::accumulate(from, at, Emu{0}));
            };
            changeRow(table, i, [&](Row& row) {
                RowProps props = *row.props;
                if (props.gridBefore)
                    props.widthBefore = next(*props.gridBefore);
                for (Ref<Cell>& each : row.cells) {
                    Cell cell = *each;
                    CellProps look = *cell.props;
                    look.width = next(look.gridSpan.value_or(1));
                    cell.props = ref(look);
                    each = ref(std::move(cell));
                }
                if (props.gridAfter)
                    props.widthAfter = next(*props.gridAfter);
                row.props = ref(props);
            });
        }
    });
}

// Whether every width is the one that withWidths() would give.
inline bool areWidthsOfGrid(const Case& each) {
    const Table& table = tableOf(each.document);
    return tableOf(withWidths(each, table.grid).document) == table;
}

} // namespace de::test::tables
