#include "core/edit/step.h"

#include "core/model/validate.h"
#include "support/random_steps.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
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

// The paragraphs of each story in reading order, nesting ignored.
using Flat = std::map<StoryId, std::vector<Ref<Paragraph>>>;
Flat flat(const Document& document) {
    Flat result;
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&](const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                result[story->id].push_back(node);
        });
    return result;
}

std::size_t indexIn(const std::vector<Ref<Paragraph>>& paragraphs, BlockId id) {
    const auto found =
        std::ranges::find_if(paragraphs, [id](const Ref<Paragraph>& node) { return node->id == id; });
    return static_cast<std::size_t>(found - paragraphs.begin());
}

std::uint32_t lengthOf(const Paragraph& paragraph) {
    return static_cast<std::uint32_t>(paragraph.text.size());
}

// SPEC 5.2, read off the flat lists: from the removed paragraph step by step back to one that is still there,
// or else forward to one. If there is none, the start of the story; without a story nowhere.
Position expectedFallback(const Flat& before, const Flat& after, BlockId removed) {
    for (const auto& [story, old] : before) {
        const std::size_t index = indexIn(old, removed);
        if (index == old.size())
            continue;
        const auto found = after.find(story);
        if (found == after.end())
            return {};
        const std::vector<Ref<Paragraph>>& now = found->second;
        for (std::size_t i = index; i-- > 0;)
            if (const std::size_t there = indexIn(now, old[i]->id); there < now.size())
                return {now[there]->id, lengthOf(*now[there])};
        for (std::size_t i = index + 1; i < old.size(); ++i)
            if (indexIn(now, old[i]->id) < now.size())
                return {old[i]->id, 0};
        return {now.front()->id, 0};
    }
    return {};
}

// A position is deleted exactly if the units on both sides of it are gone, or its whole block with the
// children it was in. Then it is at the fallback: the named one if there is one.
void checkDeleted(const Shadow& before, const Places& after, const Mapping& mapping, const Ids& gone,
                  const Ids& came, const Flat& flatBefore, const Flat& flatAfter,
                  std::optional<Position> named) {
    for (const auto& [block, units] : before) {
        if (gone.contains(block) && !came.contains(block)) {
            INFO("removed block " << block.value);
            const Mapped expected{named ? *named : expectedFallback(flatBefore, flatAfter, block), true};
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

// Whether the paragraphs that both have are in the same order.
bool keepsOrder(const std::vector<Ref<Paragraph>>& before, const std::vector<Ref<Paragraph>>& after) {
    std::size_t last = 0;
    for (const Ref<Paragraph>& node : before) {
        const std::size_t index = indexIn(after, node->id);
        if (index < after.size() && index < last)
            return false;
        last = index < after.size() ? index : last;
    }
    return true;
}

// Random pairs of positions of a story keep their order if the surviving paragraphs keep theirs. Returns how
// many stories lost their order, for which nothing is checked.
int checkOrder(const Flat& before, const Flat& after, const Mapping& mapping, std::mt19937& random) {
    int reordered = 0;
    for (const auto& [story, old] : before) {
        const auto found = after.find(story);
        const std::vector<Ref<Paragraph>> now =
            found == after.end() ? std::vector<Ref<Paragraph>>() : found->second;
        if (!keepsOrder(old, now)) {
            ++reordered;
            continue;
        }
        const auto place = [&](std::size_t index, std::uint32_t offset) { // to compare
            return std::pair(index, offset);
        };
        const auto any = [&] {
            const std::size_t index = random() % old.size();
            return place(index, static_cast<std::uint32_t>(random() % (lengthOf(*old[index]) + 1)));
        };
        for (int i = 0; i < 12; ++i) {
            const auto [first, second] = std::minmax({any(), any()});
            const Position start{old[first.first]->id, first.second};
            const Position end{old[second.first]->id, second.second};
            for (const Gravity gravity : {Gravity::Before, Gravity::After}) {
                const Position newStart = mapping.map(start, gravity).pos;
                const Position newEnd = mapping.map(end, gravity).pos;
                INFO("range from block " << start.block.value << ", offset " << start.offset << " to block "
                                         << end.block.value << ", offset " << end.offset);
                INFO("became block " << newStart.block.value << ", offset " << newStart.offset << " to block "
                                     << newEnd.block.value << ", offset " << newEnd.offset);
                REQUIRE(place(indexIn(now, newStart.block), newStart.offset) <=
                        place(indexIn(now, newEnd.block), newEnd.offset));
            }
        }
    }
    return reordered;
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
    int reordered = 0;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 25; ++seed) {
        Document document = start();
        REQUIRE(validate(document).empty());
        RandomSteps steps(seed, document);
        std::mt19937 random(seed);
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
            const Flat flatBefore = flat(oldDocument);
            const Flat flatAfter = flat(document);
            if (!steps.fallback) // a named one may be anywhere
                reordered += checkOrder(flatBefore, flatAfter, mapping, random);
            checkOrder(flatAfter, flatBefore, mapping.inverted(), random);
            checkDeleted(oldShadow, after, mapping, steps.replaced, steps.added, flatBefore, flatAfter,
                         steps.fallback);
            checkDeleted(steps.shadow, before, mapping.inverted(), steps.added, steps.replaced, flatAfter,
                         flatBefore, {});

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
    CHECK(reordered >= 20); // the generator does move blocks
    for (const int count : made)
        CHECK(count >= 100);
}
