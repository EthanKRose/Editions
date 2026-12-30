#include "layout/notes.h"

#include "layout/body_text.h"
#include "layout/story_state.h"

#include <algorithm>
#include <iterator>
#include <memory>

namespace de {

namespace {

// Between the text and the notes; wider if the first note goes on from an earlier column.
constexpr Border separator{BorderStyle::Single, 4, 0, {}};
constexpr Emu separatorWidth = fromPoints(144);

// That of a new note, as the .docx writer has it: the style is found by its name, which is the same in every
// language.
Ref<RunProps> lookOfNewNumbers(const StyleSheet& styles) {
    RunProps look;
    const auto style = std::ranges::find_if(styles.styles, [](const Ref<Style>& each) {
        return each->kind == StyleKind::Character && each->name == u"footnote reference";
    });
    if (style != styles.styles.end())
        look.style = (*style)->id;
    else
        look.verticalPosition = VerticalPosition::Superscript;
    return std::make_shared<const RunProps>(std::move(look));
}

} // namespace

// ---- Which ones ----

std::vector<NoteUse> notesOn(const LayoutState& state, const InlineContent& content, const Line& line) {
    std::vector<std::pair<std::uint32_t, NoteUse>> found;
    for (const LinePart& part : line.parts) {
        if (part.kind != LinePart::Kind::Object)
            continue;
        const auto item = std::ranges::lower_bound(content.items, part.begin, {}, &InlineItem::offset);
        if (item == content.items.end() || item->kind != InlineItem::Kind::Note)
            continue;
        if (const StoryId story = std::get<Ref<NoteRef>>(item->object)->story;
            state.document.stories->find(story))
            found.push_back({part.begin, {story, part.shown}});
    }
    std::ranges::sort(found, {}, [](const auto& each) { return each.first; }); // the parts are as they show
    std::vector<NoteUse> result;
    result.reserve(found.size());
    for (auto& each : found)
        result.push_back(std::move(each.second));
    return result;
}

std::vector<NoteUse> notesOn(const LayoutState& state, const Content& content) {
    std::vector<NoteUse> result;
    for (const PlacedFragment& item : content.items)
        if (const Ref<InlineContent>& text = item.fragment->content; text && !text->items.empty())
            for (const PlacedLine& line : item.fragment->lines)
                std::ranges::move(notesOn(state, *text, *line.line), std::back_inserter(result));
    return result;
}

// ---- Their text ----

const LayoutState& NoteText::stateOf(const NoteUse& note, const Story& story) {
    const auto [found, isNew] = known_.try_emplace({note.story, note.mark});
    Known& known = found->second;
    if (!isNew)
        return known.state;
    Leaves leaves(story, state_.document.finalSection);
    const auto first = std::ranges::find_if(leaves.all, [this](const Leaf& leaf) {
        return leaf.paragraph && !cache_.isHidden(state_.document, state_.derived, leaf);
    });
    // shortcut: a note that begins with a table shows no number; give the row store the number if they turn
    // up.
    if (story.hasNumber && !note.mark.empty() && first != leaves.all.end() && !first->place.table) {
        known.mark = NoteMark{note.mark, story.numberLook ? story.numberLook
                                                          : lookOfNewNumbers(*state_.document.styles)};
        first->mark = &*known.mark;
    }
    known.state = storyState(state_, std::make_shared<const Leaves>(std::move(leaves)));
    return known.state;
}

std::optional<NotePart> NoteText::place(NotesLeft& left, Emu width, Emu room, bool mustPlace) {
    const NoteUse& note = (*left.all)[left.next];
    const Ref<Story> story = state_.document.stories->find(note.story);
    const BlockList& blocks = story->blocks;
    const LayoutState& state = stateOf(note, *story);
    TableFlow flow(state, cache_);
    const bool isBegun = left.width != 0;
    BreakState from = left.at;
    if (isBegun && left.width != width) { // the lines that are left are broken again, but not the cells of a
                                          // row, nor so much text that it would take long
        const std::optional<std::size_t> leaf = flow.paragraphAt(blocks, from);
        if (leaf && (from.line > 0 || from.from > 0)) {
            const Flow old =
                cache_.get(state.document, state.derived, state.leaves->all[*leaf], left.width, 0, from.from);
            if (old.content->text.size() > BodyText::mostRebroken) {
                width = left.width;
            } else {
                from.from = old.layout->lines[from.line]->begin;
                from.line = 0;
            }
        } else if (!from.cells.empty()) {
            width = left.width;
        }
    }
    PlacedRows placed = flow.story(blocks, width, from, room, mustPlace);
    if (!mustPlace && placed.next) {
        if (placed.lines == 0)
            return {};
        if (!isBegun && placed.lines < leastSplit &&
            placed.lines + flow.story(blocks, width, *placed.next, TableFlow::anyRoom, false).lines <
                leastSplit)
            return {};
    }
    NotePart result{note.story, std::move(placed.content), 0, width, placed.height, isBegun, false};
    if (!mustPlace) // the space behind the last paragraph may reach out of the page
        result.height = std::min(result.height, std::max<Emu>(room, 0));
    if (placed.next) {
        result.goesOn = true;
        left.at = std::move(*placed.next);
        left.width = width;
    } else if (left.next + 1 < left.all->size()) {
        left = {left.all, left.next + 1};
    } else {
        left = {};
    }
    return result;
}

// ---- At the foot of a column ----

void NoteArea::fill(Emu height, bool mustPlace) {
    while (!left_.isEmpty()) {
        const Emu y = height_ + (parts_.empty() ? separatorRoom : 0);
        std::optional<NotePart> part = text_->place(left_, width_, height - y, mustPlace && parts_.empty());
        if (!part)
            return;
        part->y = y;
        height_ = y + part->height;
        const bool isFull = part->goesOn;
        parts_.push_back(std::move(*part));
        if (isFull)
            return;
    }
}

bool NoteArea::add(std::vector<NoteUse> notes, Emu height, bool isForced) {
    if (notes.empty())
        return true;
    if (!left_.isEmpty())
        return false;
    const Mark before = mark();
    const std::size_t last = notes.size() - 1;
    left_.all = std::make_shared<const std::vector<NoteUse>>(std::move(notes));
    fill(height, false);
    if (isForced || left_.isEmpty() || (left_.next == last && left_.width != 0))
        return true;
    goBack(before);
    return false;
}

void NoteArea::goBack(const Mark& mark) {
    parts_.resize(mark.parts);
    height_ = mark.height;
    left_ = mark.left;
}

void NoteArea::putOn(PageLayout& page, Point corner, std::uint32_t column) const {
    if (parts_.empty())
        return;
    const Emu thickness = thicknessOf(separator);
    page.lines.push_back({{corner.x, corner.y + (separatorRoom - thickness) / 2,
                           isContinued_ ? width_ : std::min(width_, separatorWidth), thickness},
                          true,
                          separator,
                          {},
                          RegionKind::Note});
    for (const NotePart& part : parts_) {
        const std::size_t item = page.items.size(), cell = page.cells.size(), line = page.lines.size(),
                          firstFloat = page.floats.size();
        const Point at{corner.x, corner.y + part.y};
        append(page, part.content, at);
        for (std::size_t i = item; i < page.items.size(); ++i) {
            page.items[i].region = RegionKind::Note;
            page.items[i].inColumn = column;
        }
        for (std::size_t i = cell; i < page.cells.size(); ++i) {
            page.cells[i].region = RegionKind::Note;
            page.cells[i].inColumn = column;
        }
        for (std::size_t i = line; i < page.lines.size(); ++i)
            page.lines[i].region = RegionKind::Note;
        for (std::size_t i = firstFloat; i < page.floats.size(); ++i) {
            page.floats[i].region = RegionKind::Note;
            page.floats[i].inColumn = column;
        }
        page.notes.push_back({part.story,
                              {at.x, at.y, part.width, part.height},
                              column,
                              part.isBegun,
                              part.goesOn,
                              static_cast<std::uint32_t>(item),
                              static_cast<std::uint32_t>(page.items.size() - item),
                              static_cast<std::uint32_t>(cell),
                              static_cast<std::uint32_t>(page.cells.size() - cell)});
    }
}

} // namespace de
