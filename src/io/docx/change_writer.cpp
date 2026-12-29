#include "io/docx/story_writer.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <iterator>

namespace de {

std::optional<MoveId> StoryWriter::moveOf(const std::optional<ChangeMark>& mark) const {
    return mark && mark->move && document_.isWhole(*mark->move) ? mark->move : std::nullopt;
}

void StoryWriter::closeMarks() {
    closeRun();
    if (deleted_)
        out_.end();
    if (inserted_)
        out_.end();
    deleted_.reset();
    inserted_.reset();
}

// Runs one behind the other with the same changes share the elements around them.
void StoryWriter::setMarks(const std::optional<ChangeMark>& inserted,
                           const std::optional<ChangeMark>& deleted) {
    if (inserted == inserted_ && deleted == deleted_ && (inserted || deleted || (!moves_[0] && !moves_[1])))
        return;
    closeMarks();
    setMove(false, inserted);
    setMove(true, deleted);
    const auto open = [&](const std::optional<ChangeMark>& mark, std::string_view name) {
        if (!mark)
            return;
        out_.start(name);
        part_.writeInfo(*mark->info);
    };
    open(inserted, moveOf(inserted) ? "w:moveTo" : "w:ins");
    open(deleted, moveOf(deleted) ? "w:moveFrom" : "w:del");
    inserted_ = inserted;
    deleted_ = deleted;
}

// The range that names a move is around each of its halves, as far as that goes on.
void StoryWriter::setMove(bool isFrom, const std::optional<ChangeMark>& mark) {
    std::optional<OpenMove>& open = moves_.at(isFrom ? 1 : 0);
    const std::optional<MoveId> wanted = moveOf(mark);
    if (open && open->move == wanted)
        return;
    const std::string name = isFrom ? "w:moveFromRange" : "w:moveToRange";
    if (open) {
        out_.start(name + "End");
        out_.attribute("w:id", open->id);
        out_.end();
        open.reset();
    }
    if (!wanted || !mark)
        return;
    open = OpenMove{*wanted, document_.newId()};
    out_.start(name + "Start");
    UnknownProps localTime;
    std::ranges::copy_if(mark->info->unknown.attributes, std::back_inserter(localTime.attributes),
                         [](const UnknownAttribute& each) {
                             return each.element.empty() && each.namespaceUri == wordUri &&
                                    each.name.ends_with(":date");
                         });
    part_.writeInfo(open->id, mark->info->author, mark->info->dateText, localTime);
    if (mark->info->dateText.empty() &&
        localTime.attributes.empty()) // required here, unlike at the change, which says that nobody knows
        out_.attribute("w:date", "1970-01-01T00:00:00Z");
    out_.attribute("w:name", "move" + std::to_string(wanted->value));
    out_.end();
}

// Behind a paragraph whose end was moved, unless the next one goes on with that.
void StoryWriter::endMoves(const Block* next) {
    const auto* const paragraph = next != nullptr ? std::get_if<Ref<Paragraph>>(next) : nullptr;
    const RevisionMarks* marks = nullptr;
    if (paragraph)
        marks = (*paragraph)->runs.empty() ? (*paragraph)->mark.marks.get()
                                           : (*paragraph)->runs.front().marks.get();
    for (const bool isFrom : {false, true}) {
        const std::optional<ChangeMark> goesOn = marks == nullptr ? std::nullopt
                                                 : isFrom         ? marks->deleted
                                                                  : marks->inserted;
        const std::optional<OpenMove>& open = moves_.at(isFrom ? 1 : 0);
        if (open && moveOf(goesOn) != open->move)
            setMove(isFrom, {});
    }
}

// Of a paragraph mark, a row or a cell: elements that are empty.
void StoryWriter::writeMarks(const Ref<RevisionMarks>& marks, std::string_view inserted,
                             std::string_view deleted) {
    const auto write = [&](const std::optional<ChangeMark>& mark, std::string_view name) {
        if (!mark)
            return;
        out_.start(name);
        part_.writeInfo(*mark->info);
        out_.end();
    };
    if (!marks)
        return;
    write(marks->inserted, inserted);
    write(marks->deleted, deleted);
}

} // namespace de
