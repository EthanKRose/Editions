#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace de {

// The headers and footers of the pages of one version of a document (docs/SPEC.md 7.8). A story is laid out
// once for all pages that show the same of it: one that shows the page number once for each page.
//
// Rules, where SPEC 7.3 leaves a choice:
// - A story that is higher than the margin moves the body, unless the margin is negative. The body keeps a
//   third of the page, or what the margins leave if that is less. A header and a footer that want more share
//   it: each gets half, and what the other one does not need. What does not fit is cut off at the end.
// - A page whose part (PagePart) has no story shows none.
class RunningStories {
public:
    // `before` is an earlier version, or empty; `after` the one at hand. Both, and the cache, must outlive
    // this, and the document, derived data and leaves must stay as they are.
    RunningStories(const LayoutState& before, const LayoutState& after, FlowCache& cache);

    // What the page behind `previous` is, or the first one for null, if it begins in this section. `old`:
    // what it was in the earlier version, or null; that decides nothing, but saves work.
    LayoutState::Role roleOf(std::size_t section, const LayoutState::Role* previous,
                             const LayoutState::Role* old);
    // Makes room on an empty page for what the role says. The regions, the body too, are then final.
    static void makeRoom(PageLayout& page, const LayoutState::Role& role);
    // Puts it there, behind all else.
    static void place(PageLayout& page, const LayoutState::Role& role);

private:
    using Number = std::optional<std::pair<std::uint32_t, NumberFormat>>;
    // A story of the document, once a page asked for it.
    struct Known {
        Ref<Leaves> leaves;
        bool showsNumber = false;
        bool isUnchanged = false; // looks as in the earlier version for the same width and number
    };

    Ref<RunningStory> storyOf(StoryKind kind, std::size_t section, const LayoutState::Role& role,
                              const Ref<RunningStory>& old);
    const Known& knownOf(const Ref<Story>& story);
    Ref<RunningStory> make(const Ref<Story>& story, const Known& known, Emu width, const Number& number);

    const LayoutState &before_, &after_;
    FlowCache& cache_;
    // By section, for a header and then a footer, and by PagePart.
    std::vector<std::array<std::array<std::optional<StoryId>, 3>, 2>> stories_;
    std::map<StoryId, Known> known_;
    std::map<std::tuple<StoryId, Emu, Number>, Ref<RunningStory>> all_;
};

} // namespace de
