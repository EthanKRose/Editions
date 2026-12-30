#include "layout/geometry.h"

#include "core/edit/block_path.h"
#include "layout/geometry_regions.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

// Footnotes: each is made a document of its own for a question, as headers are.
namespace de {

namespace {

Emu distanceTo(Emu from, Emu length, Emu place) {
    return std::max({from - place, place - (from + length), Emu{0}});
}
// First up and down, then sideways.
std::pair<Emu, Emu> distanceTo(const Rect& rect, Point point) {
    return {distanceTo(rect.y, rect.height, point.y), distanceTo(rect.x, rect.width, point.x)};
}

} // namespace

const PlacedNote* Geometry::closestNote(const PageLayout& page, Point point) {
    const auto found = std::ranges::min_element(
        page.notes, {}, [point](const PlacedNote& note) { return distanceTo(note.rect, point); });
    return found == page.notes.end() ? nullptr : &*found;
}

const PlacedNote* Geometry::noteAt(const PageLayout& page, Point point) {
    const PlacedNote* note = closestNote(page, point);
    const bool isBody = note && std::ranges::any_of(page.columns, [&](const BodyColumn& column) {
                            return distanceTo(column.rect, point) <= distanceTo(note->rect, point);
                        });
    return isBody ? nullptr : note;
}

std::optional<Geometry::Alone> Geometry::noteAlone(StoryId id, std::size_t page) const {
    const Ref<Story> story = state_.document.stories->find(id);
    if (!story)
        return std::nullopt;
    // Its parts, from the start that is closest to the page or before it.
    struct Part {
        std::size_t page = 0;
        const PlacedNote* note = nullptr;
    };
    std::vector<Part> parts;
    for (std::size_t i = 0;
         i < state_.pages.size() && (parts.empty() || i <= page || parts.back().note->goesOn); ++i)
        for (const PlacedNote& note : state_.pages[i]->notes) {
            if (note.story != id || (!parts.empty() && i > page && !note.isBegun))
                continue;
            if (!note.isBegun)
                parts.clear();
            parts.push_back({i, &note});
        }
    if (parts.empty())
        return std::nullopt;
    Alone result;
    result.end = std::numeric_limits<Emu>::max();
    result.state.document = state_.document;
    result.state.leaves = std::make_shared<const Leaves>(*story, state_.document.finalSection);
    const Leaves& leaves = *result.state.leaves;
    std::vector<PageLayout> pages;
    for (const auto& [at, note] : parts) {
        const PageLayout& whole = *state_.pages[at];
        if (result.pages.empty() || result.pages.back() != at) {
            result.pages.push_back(at);
            PageLayout& next = pages.emplace_back();
            next.width = whole.width;
            next.height = whole.height;
            next.body.rect = note->rect;
        }
        PageLayout& only = pages.back();
        const auto column = static_cast<std::uint32_t>(only.columns.size());
        const auto firstCell = note->firstCell - static_cast<std::uint32_t>(only.cells.size());
        const std::size_t firstItem = only.items.size(), cells = only.cells.size();
        only.columns.push_back({note->rect, 0});
        for (std::uint32_t i = 0; i < note->cells; ++i)
            takeCell(only, whole.cells[note->firstCell + i], firstCell);
        for (std::uint32_t i = 0; i < note->items; ++i)
            takeFragment(only, whole.items[note->firstItem + i], firstCell);
        for (std::size_t i = cells; i < only.cells.size(); ++i)
            only.cells[i].inColumn = column;
        for (std::size_t i = firstItem; i < only.items.size(); ++i)
            only.items[i].inColumn = column;
    }
    for (std::size_t i = 0; i < pages.size(); ++i) {
        // A page ends in the leaf that the next one begins with.
        std::size_t end = leaves.all.size();
        if (i + 1 < pages.size() && !pages[i + 1].items.empty()) {
            const BlockId next = pages[i + 1].items.front().fragment->block;
            const auto leaf = std::ranges::find(leaves.all, next, &Leaf::id);
            end = leaves.unitOf(static_cast<std::size_t>(leaf - leaves.all.begin()));
            pages[i].end.block = next;
        }
        result.state.reach.push_back({end, end, true});
        result.state.pages.push_back(std::make_shared<const PageLayout>(std::move(pages[i])));
    }
    result.state.roles.resize(result.pages.size());
    return result;
}

std::optional<Caret> Geometry::acrossNote(const Position& position) const {
    const std::optional<BlockPath> path = findNode(state_.document, position.block);
    if (!path || path->levels.empty())
        return std::nullopt;
    const auto* found = std::get_if<Ref<Paragraph>>(&path->levels.front().node);
    if (!found)
        return std::nullopt;
    if (path->story->kind == StoryKind::Footnote) {
        for (const Leaf& leaf : state_.leaves->all) {
            if (!leaf.hasNotes)
                continue;
            const Paragraph& paragraph = **leaf.paragraph;
            auto object = paragraph.objects.begin();
            for (std::uint32_t i = 0; i < paragraph.text.size(); ++i) {
                if (paragraph.text[i] != u'\uFFFC')
                    continue;
                bool isIt = false;
                eachNote({*object++},
                         [&](const NoteRef& note) { isIt = isIt || note.story == path->story->id; });
                if (isIt)
                    return Caret{{paragraph.id, i + 1}, Affinity::Before};
            }
        }
        return std::nullopt;
    }
    // The one before the place goes before the one behind it.
    const Paragraph& paragraph = **found;
    for (const std::uint32_t at : {position.offset - 1, position.offset}) { // before the first is none
        if (at >= paragraph.text.size() || paragraph.text[at] != u'\uFFFC')
            continue;
        const auto index = std::count(paragraph.text.begin(), paragraph.text.begin() + at, u'\uFFFC');
        const auto* note = std::get_if<Ref<NoteRef>>(&paragraph.objects[static_cast<std::size_t>(index)]);
        const Ref<Story> story = note ? state_.document.stories->find((*note)->story) : nullptr;
        if (!story)
            continue;
        for (const Leaf& leaf : Leaves(*story, state_.document.finalSection).all)
            if (leaf.paragraph)
                return Caret{{leaf.id(), 0}, Affinity::After};
    }
    return std::nullopt;
}

} // namespace de
