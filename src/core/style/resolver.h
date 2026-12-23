#pragma once

#include "core/model/document.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>

namespace de {

// Where a paragraph, row or cell sits in the innermost table around it (SPEC 4.4). A plain value.
struct TablePlace {
    Ref<TableProps> table;                 // the table's direct properties; null: not in a table
    std::uint32_t row = 0, rows = 1;       // from 0
    std::uint32_t column = 0, columns = 1; // the cell's index in its row, and the row's number of cells
};

// Effective formatting (SPEC 4.4): document defaults, table style, paragraph style chain, numbering level,
// character style chain, direct formatting. Every field of a result has a value, from a built-in fallback if
// nothing else gives one, except these, where empty says something: the verticalMerge of a cell (not merged)
// and its borders (the table's apply). `unknown` is always empty.
//
// The results of paragraph() and run(), and what each table's properties say about its style, are cached by
// the identity of the style sheet, the numbering and the property objects, all of which the cache keeps
// alive. It is emptied when the sheet or numbering changes and when it is full. A resolver is used by one
// thread at a time.
class StyleResolver {
public:
    static constexpr std::size_t maxCached = 4096;

    StyleResolver();
    ~StyleResolver();
    StyleResolver(const StyleResolver&) = delete;
    StyleResolver& operator=(const StyleResolver&) = delete;
    StyleResolver(StyleResolver&&) noexcept;
    StyleResolver& operator=(StyleResolver&&) noexcept;

    // A paragraph with these direct properties. `numbering` is NumId 0 if it is in no list, `style` is the ID
    // of the style that applies, empty if the sheet has none.
    Ref<ParagraphProps> paragraph(const Document& document, const Ref<ParagraphProps>& direct,
                                  const TablePlace& place = {});
    // A run with the direct properties `direct` in such a paragraph.
    Ref<RunProps> run(const Document& document, const Ref<ParagraphProps>& paragraph,
                      const Ref<RunProps>& direct, const TablePlace& place = {});
    // The label of a list item: its paragraph mark's formatting under that of the list level.
    Ref<RunProps> label(const Document& document, const Ref<ParagraphProps>& paragraph,
                        const Ref<RunProps>& mark, const TablePlace& place = {});

    TableProps table(const Document& document, const Ref<TableProps>& direct);
    RowProps row(const Document& document, const Ref<RowProps>& direct, const TablePlace& place);
    CellProps cell(const Document& document, const Ref<CellProps>& direct, const TablePlace& place);

    std::size_t cached() const; // entries of both kinds, at most maxCached

private:
    struct Key {
        std::array<std::uintptr_t, 3> props; // addresses
        std::uint32_t parts;                 // which parts of the table style apply

        friend auto operator<=>(const Key&, const Key&) = default;
    };
    struct Entry {
        std::array<std::shared_ptr<const void>, 3> held; // the objects behind the key
        std::shared_ptr<const void> result;
    };
    struct Remembered; // indexes of the sheet and numbering, and the tables seen
    void use(const Document& document);

    Ref<StyleSheet> styles_;
    Ref<Numbering> numbering_;
    std::map<Key, Entry> cache_;
    std::unique_ptr<Remembered> remembered_;
};

} // namespace de
