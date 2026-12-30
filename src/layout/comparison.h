#pragma once

#include "layout/layout_state.h"
#include "layout/table_flow.h"

#include <cstddef>

namespace de {

// How many leaves at the front and at the back of a document are the same in both versions, for all that
// pages show of them and of the notes that they refer to. No leaf is in both counts. A row of a table counts
// as a whole. The rows at the back also have the same border above them and the same header rows, which pages
// repeat.
struct Unchanged {
    std::size_t front = 0, back = 0;
};

// Compares the leaves of two versions of a document. Only `document`, `derived`, `leaves` and `columns` of
// the states count. Puts the columns into `after` of each table that is the same, or of which some rows are;
// `tables` is for that version.
Unchanged unchangedLeaves(const LayoutState& before, LayoutState& after, TableFlow& tables);

// Whether pages show the same of all notes that are left there, which both versions have.
bool hasSameNotes(const LayoutState& before, const LayoutState& after, const NotesLeft& notes);

} // namespace de
