#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/table_flow.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace de {

// The notes that lines have references to, in the order of the text (docs/SPEC.md 7.5). Those whose story the
// document does not have are left out.
std::vector<NoteUse> notesOn(const LayoutState& state, const InlineContent& content, const Line& line);
std::vector<NoteUse> notesOn(const LayoutState& state, const Content& content);

// What of a note is in one place.
struct NotePart {
    StoryId story;
    Content content; // from its top left corner
    Emu y = 0;       // in the area
    Emu width = 0, height = 0;
    bool isBegun = false, goesOn = false; // see PlacedNote
};

// The text of the notes of one version of a document. A note is broken into lines as a cell of a table is;
// its number is a label in front of its first paragraph. The state and the cache must outlive it, and the
// document and derived data of the state must stay.
class NoteText {
public:
    // A note with fewer lines is not split.
    static constexpr std::uint32_t leastSplit = 3;

    NoteText(const LayoutState& state, FlowCache& cache) : state_(state), cache_(cache) {}

    // What fits of the first note that is left, and takes it from `left`. Nothing if that is not even its
    // first line, or not all of a note that is not split. `mustPlace`: at least a line of it.
    std::optional<NotePart> place(NotesLeft& left, Emu width, Emu room, bool mustPlace);

private:
    struct Known {
        std::optional<NoteMark> mark;
        LayoutState state; // of the note alone
    };
    const LayoutState& stateOf(const NoteUse& note, const Story& story);

    const LayoutState& state_;
    FlowCache& cache_;
    std::map<std::pair<StoryId, std::u16string>, Known> known_; // by the mark too, which is in the first line
};

// The notes at the foot of a column that is being filled, and those that found no room there. The text must
// outlive it. A copy is cheap enough to go back to it.
class NoteArea {
public:
    // Above the first note, with the line in its middle.
    static constexpr Emu separatorRoom = fromPoints(9);

    NoteArea() = default;
    // `notes` were left before; nothing is placed yet.
    NoteArea(NoteText& text, Emu width, NotesLeft notes)
        : text_(&text), width_(width), left_(std::move(notes)) {
        isContinued_ = !left_.isEmpty();
    }

    // Places those that are left while they fit in this height, all notes together. `mustPlace`: at least a
    // line, if nothing is there yet.
    void fill(Emu height, bool mustPlace);
    // Adds notes below those that are there. If one of them does not even begin there, nothing changes, and
    // the result is false; but if `isForced`, it is left, with all behind it.
    bool add(std::vector<NoteUse> notes, Emu height, bool isForced);

    bool isEmpty() const { return parts_.empty(); }
    Emu height() const { return height_; }
    const NotesLeft& left() const { return left_; }

    // To go back to what was there: notes only come behind others.
    struct Mark {
        std::size_t parts = 0;
        Emu height = 0;
        NotesLeft left;
    };
    Mark mark() const { return {parts_.size(), height_, left_}; }
    void goBack(const Mark& mark);

    // Puts them on the page with their top left corner there, as those of the column with this index.
    void putOn(PageLayout& page, Point corner, std::uint32_t column) const;

private:
    NoteText* text_ = nullptr;
    Emu width_ = 0;
    std::vector<NotePart> parts_;
    Emu height_ = 0;
    NotesLeft left_;
    bool isContinued_ = false; // the first one is from an earlier column
};

} // namespace de
