#include "layout/running_stories.h"

#include "layout/comparison.h"
#include "layout/empty_page.h"
#include "layout/page_numbers.h"
#include "layout/table_flow.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

namespace {

// The story as a document of its own, with the lists and fields of the whole one. Of the page numbers it
// takes only its own: there can be as many as pages.
LayoutState stateOf(const LayoutState& whole, const Ref<Leaves>& leaves) {
    LayoutState result;
    result.document = whole.document;
    result.derived.labels = whole.derived.labels;
    result.derived.fields = whole.derived.fields;
    const auto takeOf = [](BlockId id, auto& to, const auto& all) {
        for (auto each = all.lower_bound({id, 0}); each != all.end() && each->first.first == id; ++each)
            to.insert(*each);
    };
    for (const Leaf& leaf : leaves->all)
        if (leaf.hasFields) {
            takeOf(leaf.id(), result.derived.pageValues, whole.derived.pageValues);
            takeOf(leaf.id(), result.derived.extraWidths, whole.derived.extraWidths);
        }
    result.leaves = leaves;
    result.columns.resize(leaves->tables.size());
    return result;
}

} // namespace

RunningStories::RunningStories(const LayoutState& before, const LayoutState& after, FlowCache& cache)
    : before_(before), after_(after), cache_(cache) {
    for (const Ref<SectionProps>& section : after.leaves->sections) {
        auto& now = stories_.emplace_back();
        if (stories_.size() > 1) // SPEC 4.2: what a section does not say is as in the one before
            now = stories_[stories_.size() - 2];
        const auto take = [](std::optional<StoryId>& to, const std::optional<StoryId>& own) {
            if (own)
                to = own;
        };
        take(now[0][static_cast<std::size_t>(PagePart::Default)], section->headerDefault);
        take(now[0][static_cast<std::size_t>(PagePart::First)], section->headerFirst);
        take(now[0][static_cast<std::size_t>(PagePart::Even)], section->headerEven);
        take(now[1][static_cast<std::size_t>(PagePart::Default)], section->footerDefault);
        take(now[1][static_cast<std::size_t>(PagePart::First)], section->footerFirst);
        take(now[1][static_cast<std::size_t>(PagePart::Even)], section->footerEven);
    }
}

LayoutState::Role RunningStories::roleOf(std::size_t section, const LayoutState::Role* previous,
                                         const LayoutState::Role* old) {
    const std::vector<Ref<SectionProps>>& sections = after_.leaves->sections;
    const SectionProps& props = *sections[section];
    const bool isFirst = !previous || previous->last != section;
    LayoutState::Role result;
    result.section = result.last = section;
    std::uint32_t before = 0; // the number of the page before
    if (previous) {
        before = previous->number;
        for (std::size_t i = previous->section + 1; i <= previous->last; ++i)
            before = sections[i]->pageNumberStart.value_or(before);
    }
    result.number = isFirst ? props.pageNumberStart.value_or(before + 1) : before + 1;
    if (isFirst && (props.start == SectionStart::EvenPage || props.start == SectionStart::OddPage)) {
        result.number += (result.number % 2 == 0) == (props.start == SectionStart::EvenPage) ? 0 : 1;
        if (previous && before % 2 == result.number % 2) {
            result.section = result.last = previous->last;
            result.number = before + 1;
            result.isBlank = true;
            return result;
        }
    }
    if (isFirst && props.differentFirstPage.value_or(false))
        result.part = PagePart::First;
    else if (after_.document.settings->evenAndOddHeaders && result.number % 2 == 0)
        result.part = PagePart::Even;
    result.header = storyOf(StoryKind::Header, section, result, old ? old->header : nullptr);
    result.footer = storyOf(StoryKind::Footer, section, result, old ? old->footer : nullptr);
    return result;
}

Ref<RunningStory> RunningStories::storyOf(StoryKind kind, std::size_t section, const LayoutState::Role& role,
                                          const Ref<RunningStory>& old) {
    const std::optional<StoryId> id =
        stories_[section][kind == StoryKind::Header ? 0 : 1][static_cast<std::size_t>(role.part)];
    if (!id)
        return nullptr;
    const Ref<Story> story = after_.document.stories->find(*id);
    if (!story || story->kind != kind)
        return nullptr;
    const SectionProps& props = *after_.leaves->sections[section];
    const Known& known = knownOf(story);
    const Emu width = emptyPage(props).body.rect.width;
    const Number number = known.showsNumber
                              ? Number({role.number, props.pageNumberFormat.value_or(NumberFormat::Decimal)})
                              : std::nullopt;
    Ref<RunningStory>& result = all_[{*id, width, number}];
    if (!result && old && known.isUnchanged && old->story->id == *id && old->width == width &&
        old->number == number)
        result = old;
    if (!result)
        result = make(story, known, width, number);
    return result;
}

const RunningStories::Known& RunningStories::knownOf(const Ref<Story>& story) {
    const auto [found, isNew] = known_.try_emplace(story->id);
    Known& result = found->second;
    if (!isNew)
        return result;
    result.leaves = std::make_shared<const Leaves>(*story, after_.document.finalSection);
    result.showsNumber = showsPageNumber(*result.leaves);
    if (const Ref<Story> was = before_.document.stories->find(story->id)) {
        LayoutState now = stateOf(after_, result.leaves);
        const LayoutState then =
            stateOf(before_, std::make_shared<const Leaves>(*was, after_.document.finalSection));
        TableFlow tables(now, cache_);
        const std::size_t count = now.leaves->all.size();
        result.isUnchanged =
            count == then.leaves->all.size() && unchangedLeaves(then, now, tables).front == count;
    }
    return result;
}

Ref<RunningStory> RunningStories::make(const Ref<Story>& story, const Known& known, Emu width,
                                       const Number& number) {
    LayoutState state = stateOf(after_, known.leaves);
    if (number)
        addPageNumbers(state.derived, *known.leaves, number->first, number->second);
    PlacedRows rows = TableFlow(state, cache_).story(story->blocks, width);
    return std::make_shared<const RunningStory>(
        RunningStory{story, width, number, std::move(rows.content), rows.height});
}

void RunningStories::makeRoom(PageLayout& page, const LayoutState::Role& role) {
    const SectionProps& section = page.start.section ? *page.start.section : *emptyOf<SectionProps>();
    const auto distance = [](std::optional<Emu> asked) { return limited(asked.value_or(fromPoints(36))); };
    const Emu above = distance(section.marginHeader), below = distance(section.marginFooter);
    Rect& body = page.body.rect;
    // How much more than the margin it wants. A negative margin says that the body stays where it is.
    const auto wanted = [](const Ref<RunningStory>& story, Emu edge, Emu margin, std::optional<Emu> asked) {
        return story && asked.value_or(0) >= 0 ? std::max<Emu>(0, edge + story->height - margin) : 0;
    };
    const Emu top = wanted(role.header, above, body.y, section.marginTop);
    const Emu bottom = wanted(role.footer, below, page.height - body.y - body.height, section.marginBottom);
    const Emu room = std::max<Emu>(0, body.height - page.height / 3);
    const Emu down = std::min(top, std::max(room / 2, room - bottom)), up = std::min(bottom, room - down);
    body.y += down;
    body.height -= down + up;

    const auto regionOf = [&](RegionKind kind, const Ref<RunningStory>& story, Emu edge, Emu most) {
        if (!story)
            return Region{kind};
        const Emu height = std::clamp<Emu>(story->height, 0, std::max<Emu>(0, most - edge));
        const Emu y = kind == RegionKind::Header ? edge : page.height - edge - height;
        return Region{kind, {body.x, y, body.width, height}, story->story->id, height < story->height};
    };
    page.header = regionOf(RegionKind::Header, role.header, above, body.y);
    page.footer = regionOf(RegionKind::Footer, role.footer, below, page.height - body.y - body.height);
}

void RunningStories::place(PageLayout& page, const LayoutState::Role& role) {
    for (const auto& [region, story] :
         {std::pair(&page.header, &role.header), {&page.footer, &role.footer}}) {
        if (!*story)
            continue;
        const std::size_t items = page.items.size(), cells = page.cells.size(), lines = page.lines.size();
        append(page, (*story)->content, {region->rect.x, region->rect.y});
        const auto mark = [kind = region->kind](auto& list, std::size_t first) {
            for (std::size_t i = first; i < list.size(); ++i)
                list[i].region = kind;
        };
        mark(page.items, items);
        mark(page.cells, cells);
        mark(page.lines, lines);
    }
}

} // namespace de
