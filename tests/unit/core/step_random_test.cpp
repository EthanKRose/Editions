#include "core/edit/step.h"

#include "core/model/validate.h"
#include "support/random_steps.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Places = std::map<std::uint64_t, Position>; // by tag

bool sameUnits(const Units& a, const Units& b) {
    return std::ranges::equal(a, b, [](const Unit& x, const Unit& y) {
        return x.character == y.character && sameAttributes(x.attributes, y.attributes) &&
               x.object == y.object;
    });
}

Places placesOf(const Shadow& shadow) {
    Places result;
    for (const auto& [block, units] : shadow)
        for (std::size_t i = 0; i < units.size(); ++i)
            result[units[i].tag] = {block, static_cast<std::uint32_t>(i)};
    return result;
}

// Every unit that exists on both sides must be where the mapping says, by its left and by its right edge.
void checkSurvivors(const Places& before, const Places& after, const Mapping& mapping) {
    for (const auto& [tag, old] : before) {
        const auto now = after.find(tag);
        if (now == after.end())
            continue;
        const Position right{old.block, old.offset + 1};
        const Position newRight{now->second.block, now->second.offset + 1};
        INFO("unit at block " << old.block.value << ", offset " << old.offset);
        REQUIRE(mapping.map(old, Gravity::After) == Mapped{now->second, false});
        REQUIRE(mapping.map(right, Gravity::Before) == Mapped{newRight, false});
    }
}

using Ids = std::set<BlockId>;

// The paragraphs of the story that holds one of the nodes, in reading order. None if no story does.
std::vector<Ref<Paragraph>> storyWith(const Document& document, const Ids& nodes) {
    for (const Ref<Story>& story : document.stories->all()) {
        std::vector<Ref<Paragraph>> result;
        bool here = false;
        eachNode(story->blocks, [&](const auto& node) {
            here = here || nodes.contains(node->id);
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                result.push_back(node);
        });
        if (here)
            return result;
    }
    return {};
}

// Where positions in `gone` must be, by the plain order of all paragraphs: at the end of the last one before
// the replaced nodes, or else at the start of the first one after that place. `gone` and `came` are all nodes
// in the old and in the new children.
std::optional<Position> expectedFallback(const Document& before, const Ids& gone, const Document& after,
                                         const Ids& came) {
    const std::vector<Ref<Paragraph>> old = storyWith(before, gone);
    const auto first = std::ranges::find_if(old, [&](const auto& node) { return gone.contains(node->id); });
    if (first == old.end())
        return std::nullopt; // no paragraph is gone, so nothing asks for it
    if (first != old.begin())
        return Position{(*std::prev(first))->id,
                        static_cast<std::uint32_t>((*std::prev(first))->text.size())};
    // The new children, if any, or else what followed the old ones.
    const std::vector<Ref<Paragraph>> now = storyWith(after, came);
    if (!now.empty())
        return Position{now.front()->id, 0};
    const auto next = std::ranges::find_if(old, [&](const auto& node) { return !gone.contains(node->id); });
    return next != old.end() ? std::optional(Position{(*next)->id, 0}) : std::nullopt;
}

// A position is deleted exactly if the units on both sides of it are gone, or its whole block with the
// children it was in. Then it is at the fallback, or nowhere.
void checkDeleted(const Shadow& before, const Places& after, const Mapping& mapping, const Ids& gone,
                  const Ids& came, std::optional<Position> fallback) {
    for (const auto& [block, units] : before) {
        if (gone.contains(block) && !came.contains(block)) {
            INFO("removed block " << block.value);
            const Mapped expected{fallback.value_or(Position{}), true};
            for (const std::size_t offset : {std::size_t{0}, units.size()}) {
                const Position position{block, static_cast<std::uint32_t>(offset)};
                REQUIRE(mapping.map(position, Gravity::Before) == expected);
                REQUIRE(mapping.map(position, Gravity::After) == expected);
            }
            continue;
        }
        for (std::size_t i = 0; i <= units.size(); ++i) {
            const bool inside = i > 0 && i < units.size() && !after.contains(units[i - 1].tag) &&
                                !after.contains(units[i].tag);
            INFO("block " << block.value << ", offset " << i);
            const Position position{block, static_cast<std::uint32_t>(i)};
            REQUIRE(mapping.map(position, Gravity::Before).deleted == inside);
            REQUIRE(mapping.map(position, Gravity::After).deleted == inside);
        }
    }
}

// Every node of the document, by ID.
std::map<BlockId, const void*> nodesOf(const Document& document) {
    std::map<BlockId, const void*> result;
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&](const auto& node) { result[node->id] = node.get(); });
    return result;
}

Document start() {
    Piece linked = r(u"link");
    linked.run.link = ref(Link{u"https://example.org", {}, {}});
    Paragraph sectionEnd = p(u"end of a section");
    sectionEnd.mark.sectionBreak = ref(SectionProps{});
    return doc(
        p({r(u"one \U0001F469 "), linked, r(u"two", bold()), obj(Break{})}), p(),
        table(row(cell(p(u"a"), p(u"b")), cell(p(u"before"), table(row(cell(p(u"deep"), p()))), p(u"after"))),
              row(cell(wrapper(p(u"c"), p(u"d"))), cell(p()))),
        contents(p(u"entry"), p(u"entry 2")), wrapper(p({obj(Image{}), r(u"\U0001F469")}), sectionEnd),
        opaque(), p(u"last"), story(StoryKind::Header, p(u"header"), p(u"more")));
}

} // namespace

TEST_CASE("random steps do what a plain model does, map every unit and undo exactly") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::array<int, std::variant_size_v<Step>> made{};
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 25; ++seed) {
        Document document = start();
        REQUIRE(validate(document).empty());
        RandomSteps steps(seed, document);
        const Shadow original = steps.shadow;
        std::vector<Document> versions{document};
        std::vector<Applied> history;
        std::vector<Ids> restoredBy; // the nodes that undo of each step must put back themselves
        Mapping whole;

        for (int i = 0; i < 60; ++i) {
            const Shadow oldShadow = steps.shadow;
            const Document oldDocument = document;
            const Paragraphs old = paragraphsOf(document);
            const Step step = steps.next(document);
            INFO("seed " << seed << ", step " << i << " of kind " << step.index());
            ++made.at(step.index());
            const Result<Applied> applied = applyStep(document, step);
            REQUIRE(applied.ok());
            const std::vector<Violation> violations = validate(document);
            INFO((violations.empty() ? std::string() : violations.front().message));
            REQUIRE(violations.empty());

            const Paragraphs now = paragraphsOf(document);
            REQUIRE(now.size() == steps.shadow.size());
            for (const auto& [id, node] : now) {
                REQUIRE(sameUnits(unitsOf(node->text, node->runs, node->objects), steps.shadow.at(id)));
                if (!steps.touched.contains(id))
                    REQUIRE(node == old.at(id));
            }

            const Mapping& mapping = applied.value().mapping;
            const Places before = placesOf(oldShadow);
            const Places after = placesOf(steps.shadow);
            checkSurvivors(before, after, mapping);
            checkSurvivors(after, before, mapping.inverted());
            checkDeleted(oldShadow, after, mapping, steps.replaced, steps.added,
                         steps.fallback
                             ? steps.fallback
                             : expectedFallback(oldDocument, steps.replaced, document, steps.added));
            checkDeleted(steps.shadow, before, mapping.inverted(), steps.added, steps.replaced,
                         expectedFallback(document, steps.added, oldDocument, steps.replaced));

            whole.append(mapping);
            history.push_back(applied.value());
            const bool isSplitOrJoin =
                std::holds_alternative<SplitParagraph>(step) || std::holds_alternative<JoinParagraphs>(step);
            restoredBy.push_back(isSplitOrJoin ? steps.touched : steps.replaced);
            versions.push_back(document);
        }
        INFO("seed " << seed);
        checkSurvivors(placesOf(original), placesOf(steps.shadow), whole);
        checkSurvivors(placesOf(steps.shadow), placesOf(original), whole.inverted());

        for (std::size_t i = history.size(); i-- > 0;) {
            INFO("undo of step " << i << " of kind " << history[i].step.index());
            REQUIRE(applyStep(document, history[i].inverse).ok());
            REQUIRE(document == versions[i]);
            const auto restored = nodesOf(document);
            for (const auto& [id, node] : nodesOf(versions[i]))
                if (restoredBy[i].contains(id))
                    REQUIRE(restored.at(id) == node);
        }
        for (std::size_t i = 0; i < history.size(); ++i) {
            INFO("redo of step " << i << " of kind " << history[i].step.index());
            REQUIRE(applyStep(document, history[i].step).ok());
            REQUIRE(document == versions[i + 1]);
        }
    }
    for (const int count : made)
        CHECK(count >= 100);
}
