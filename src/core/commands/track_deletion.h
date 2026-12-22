#pragma once

#include "core/commands/revisions.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

// Internal to track_deletion.cpp and track_tables.cpp: what one deletion takes, and how far it is.
namespace de {

struct Revisions::Part {
    const Paragraph* paragraph = nullptr;
    std::uint32_t from = 0, to = 0; // what goes of its text
    bool isEndGoing = false;
};

// Rows of one table.
struct Revisions::Rows {
    std::size_t first = 0, end = 0;
};

struct Revisions::Deletion {
    std::vector<Part> parts;             // of all paragraphs, in reading order
    std::map<BlockId, Rows> rows = {};   // that go with all in them, by their table
    std::vector<Ref<Table>> tables = {}; // that hold any of these paragraphs, but are in no other such table
    std::set<BlockId> gone = {};         // the paragraphs in those of these rows that are mine
    BlockId first = {}, last = {};       // the paragraphs with the ends of a range
};

struct Revisions::Tables {
    std::map<BlockId, const Part*> parts;
    const std::map<BlockId, Rows>& rows;
    // Paragraphs with a place in them, and those of which only a part goes. No text may go here in them, and
    // none may be joined around them.
    std::set<BlockId> held;
    BlockId waiting = {};          // paragraph ends directly in this cell or container get no mark here
    std::set<BlockId> done;        // paragraphs that need no other step for their text
    std::set<BlockId> ended;       // and those that need none for their end
    std::set<BlockId> losing = {}; // tables of which my rows go in a step of their own
};

struct Revisions::Segment {
    std::uint32_t from, to;
    std::size_t object; // the index of the first one in it
    Run run;            // marked, if that is new; the end is not set
    bool isReal;        // it goes for real
    bool isChanged;     // the marks are new
};

} // namespace de
