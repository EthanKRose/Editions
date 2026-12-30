#pragma once

#include "core/model/document.h"
#include "core/style/resolver.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace de {

// A block that holds no others: a paragraph or an opaque block. The document keeps it alive.
struct Leaf {
    const Ref<Paragraph>* paragraph = nullptr; // null: an opaque block
    const OpaqueBlock* opaque = nullptr;
    TablePlace place = {};
    std::size_t section = 0; // an index in Leaves::sections
    bool hasFields = false, hasNotes = false;
    std::uint32_t cell = 0; // in its LeafRow

    BlockId id() const { return paragraph ? (*paragraph)->id : opaque->id; }
};

// A row of a table that is in no other table, and its leaves: those from `first` up to `end`.
struct LeafRow {
    std::size_t table = 0; // an index in Leaves::tables
    std::size_t first = 0, end = 0;
};
struct LeafTable {
    const Ref<Table>* table = nullptr;
    std::size_t firstRow = 0;       // an index in Leaves::rows; the others follow it, if there are any
    std::size_t first = 0, end = 0; // the leaves
};

// All leaves of the body in reading order: in a table row by row and cell by cell, also those of tables in
// cells. Immutable once shared; use it only while the document or a copy of it lives.
struct Leaves {
    std::vector<Leaf> all;
    std::vector<Ref<SectionProps>> sections;
    std::vector<LeafTable> tables; // the outermost ones
    std::vector<LeafRow> rows;     // of all these tables

    Leaves() = default;
    explicit Leaves(const Document& document);
    Leaves(const Story& story,
           const Ref<SectionProps>& section); // of a header or footer, with this one section

    const LeafRow* rowOf(std::size_t leaf) const; // null for one that is in no table
    // The first leaf of its row, or itself.
    std::size_t unitOf(std::size_t leaf) const;
    // The first leaf of the last row that its cell is in, or itself: all of the leaf is on the pages if they
    // end behind that. Its row if it is in a cell that shows nothing, as that of a row above goes on in it.
    std::size_t lastUnitOf(std::size_t leaf) const;
    // The first leaves of the first and the last row that are merged with its row, with those between: pages
    // on which something of the leaf can be do not end before the first, and only the last one ends behind
    // the second. Both are unitOf() for all others.
    std::pair<std::size_t, std::size_t> mergedUnitsOf(std::size_t leaf) const;
};

// How many leaves there are in these blocks.
std::size_t leavesIn(const BlockList& blocks);
std::size_t leavesIn(const Row& row);

} // namespace de
