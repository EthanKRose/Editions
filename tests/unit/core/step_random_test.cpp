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
        if (mapping.map(old, Gravity::After) == Mapped{now->second, false} &&
            mapping.map(right, Gravity::Before) == Mapped{newRight, false})
            continue; // messages for every unit would take most of the time of this test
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

// The cells and containers around each paragraph, the innermost first.
using Containers = std::map<BlockId, std::vector<BlockId>>;
Containers containersIn(const Document& document) {
    Containers result;
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->children; })
                eachNode(node->children, [&]([[maybe_unused]] const auto& inner) {
                    if constexpr (std::is_same_v<decltype(inner), const Ref<Paragraph>&>)
                        result[inner->id].insert(result[inner->id].begin(), node->id);
                });
        });
    return result;
}

// Read off the flat lists: from the removed paragraph step by step back to one that is still there, or else
// forward to one, first only among those in the same cell or container, then in the one around that, and last
// in the story. If there is none, the start of the story; without a story nowhere.
Position expectedFallback(const Flat& before, const Flat& after, const Containers& containers,
                          BlockId removed) {
    for (const auto& [story, old] : before) {
        const std::size_t index = indexIn(old, removed);
        if (index == old.size())
            continue;
        const auto found = after.find(story);
        if (found == after.end())
            return {};
        const std::vector<Ref<Paragraph>>& now = found->second;
        std::vector<BlockId> around;
        if (const auto own = containers.find(removed); own != containers.end())
            around = own->second;
        around.emplace_back(); // the story
        for (const BlockId container : around) {
            const auto isLeft = [&](std::size_t i) {
                const auto its = containers.find(old[i]->id);
                const bool isInside = container == BlockId{} ||
                                      (its != containers.end() &&
                                       std::ranges::find(its->second, container) != its->second.end());
                return isInside && indexIn(now, old[i]->id) < now.size();
            };
            for (std::size_t i = index; i-- > 0;)
                if (isLeft(i))
                    return {old[i]->id, lengthOf(*now[indexIn(now, old[i]->id)])};
            for (std::size_t i = index + 1; i < old.size(); ++i)
                if (isLeft(i))
                    return {old[i]->id, 0};
        }
        return {now.front()->id, 0};
    }
    return {};
}

// A position is deleted exactly if the units on both sides of it are gone, or its whole block with the
// children it was in. Then it is at the fallback: the named one if there is one.
void checkDeleted(const Shadow& before, const Places& after, const Mapping& mapping, const Ids& gone,
                  const Ids& came, const Flat& flatBefore, const Flat& flatAfter,
                  const Containers& containers, std::optional<Position> named) {
    for (const auto& [block, units] : before) {
        if (gone.contains(block) && !came.contains(block)) {
            INFO("removed block " << block.value);
            const Mapped expected{named ? *named : expectedFallback(flatBefore, flatAfter, containers, block),
                                  true};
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
            const Position position{block, static_cast<std::uint32_t>(i)};
            if (mapping.map(position, Gravity::Before).deleted == inside &&
                mapping.map(position, Gravity::After).deleted == inside)
                continue;
            INFO("block " << block.value << ", offset " << i);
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

// What became of the anchors that a step met that does not set them.
struct AnchorCounts {
    std::array<int, 4> lost{}, moved{}; // by kind
};

// Compares each anchor with the units it covered. A unit that is still there must still be inside, or still
// be outside. An anchor may go only if none of its units is left, or its story is not.
void checkAnchors(const Document& before, const Document& after, const Places& oldPlaces,
                  const Places& newPlaces, const Flat& flatBefore, const Flat& flatAfter, bool isInOrder,
                  const Ids& movedAnywhere, AnchorCounts& counts) {
    // One number for each place in a document, in reading order.
    using Numbers = std::map<BlockId, std::uint64_t>;
    const auto number = [](const Flat& stories) {
        Numbers result;
        for (const auto& [story, paragraphs] : stories)
            for (const Ref<Paragraph>& node : paragraphs)
                result.emplace(node->id, std::uint64_t{result.size() + 1} << 32U);
        return result;
    };
    const Numbers oldNumbers = number(flatBefore);
    const Numbers newNumbers = number(flatAfter);
    const auto place = [](const Numbers& numbers, Position position) {
        return numbers.at(position.block) + position.offset;
    };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> survivors; // the place before and after
    for (const auto& [tag, position] : oldPlaces)
        if (const auto now = newPlaces.find(tag); now != newPlaces.end())
            survivors.emplace_back(place(oldNumbers, position), place(newNumbers, now->second));

    const auto isInside = [](std::uint64_t unit, std::pair<std::uint64_t, std::uint64_t> range) {
        return range.first <= unit && unit < range.second;
    };
    for (std::size_t i = 0; i < before.anchors->size(); ++i) {
        const AnchorRecord old = before.anchors->at(i);
        const auto& [id, kind, start, end] = old.anchor;
        INFO("anchor " << id.value << " of kind " << static_cast<int>(kind));
        const std::pair oldRange{place(oldNumbers, start), place(oldNumbers, end)};
        const std::optional<AnchorRecord> now = after.anchors->find(id);
        // A named fallback or another order of the blocks may well take ends away from their units.
        const bool isKnown =
            isInOrder && !movedAnywhere.contains(start.block) && !movedAnywhere.contains(end.block);
        if (!now) {
            ++counts.lost.at(static_cast<std::size_t>(kind));
            const bool isStoryGone = std::ranges::none_of(flatBefore, [&](const auto& story) {
                return flatAfter.contains(story.first) &&
                       indexIn(story.second, old.anchor.start.block) < story.second.size();
            });
            REQUIRE((isStoryGone || (kind != AnchorKind::OpaqueRange && start != end)));
            for (const auto& [oldPlace, newPlace] : survivors)
                REQUIRE_FALSE((isKnown && isInside(oldPlace, oldRange)));
            continue;
        }
        REQUIRE(now->payload == old.payload);
        REQUIRE(now->anchor.kind == kind);
        if (now->anchor != old.anchor)
            ++counts.moved.at(static_cast<std::size_t>(kind));
        if (start == end)
            REQUIRE(now->anchor.start == now->anchor.end);
        else if (kind != AnchorKind::OpaqueRange)
            REQUIRE(now->anchor.start != now->anchor.end);
        if (!isKnown)
            continue;
        const std::pair newRange{place(newNumbers, now->anchor.start), place(newNumbers, now->anchor.end)};
        const bool isKept = std::ranges::all_of(survivors, [&](const auto& unit) {
            return isInside(unit.first, oldRange) == isInside(unit.second, newRange);
        });
        REQUIRE(isKept);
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
    Document result = doc(
        p({r(u"one \U0001F469 "), linked, r(u"two", bold()), obj(Break{})}), p(),
        table(row(cell(p(u"a"), p(u"b")), cell(p(u"before"), table(row(cell(p(u"deep"), p()))), p(u"after"))),
              row(cell(wrapper(p(u"c"), p(u"d"))), cell(p()))),
        contents(p(u"entry"), p(u"entry 2")), wrapper(p({obj(Image{}), r(u"\U0001F469")}), sectionEnd),
        opaque(), p(u"last"), story(StoryKind::Header, p(u"header"), p(u"more")),
        story(StoryKind::Comment, p(u"a comment")));
    Comment comment;
    comment.id = {1};
    comment.story = {3};
    result.comments = ref(CommentTable({comment}));
    return result;
}

} // namespace

TEST_CASE("random steps do what a plain model does, map every unit and undo exactly") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::array<int, std::variant_size_v<Step>> made{};
    int reordered = 0;
    AnchorCounts anchorCounts;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 25; ++seed) {
        Document document = start();
        REQUIRE(validate(document).empty());
        RandomSteps steps(seed, document);
        for (int i = 0; i < 20; ++i)
            REQUIRE(applyStep(document, steps.anchors.next(document)).ok());
        std::mt19937 random(seed);
        const Shadow original = steps.shadow;
        std::vector<Document> versions{document};
        std::vector<Applied> history;
        std::vector<Ids> restoredBy; // the nodes that undo of each step must put back themselves
        Mapping whole;

        for (int i = 0; i < 85; ++i) {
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
            int moves = 0;
            for (const auto& [story, paragraphs] : flatBefore)
                if (const auto found = flatAfter.find(story); found != flatAfter.end())
                    moves += keepsOrder(paragraphs, found->second) ? 0 : 1;
            if (!steps.fallback) // a named one may be anywhere
                reordered += checkOrder(flatBefore, flatAfter, mapping, random);
            const auto* part = std::get_if<SetPart>(&step);
            const bool setsAnchors = std::holds_alternative<SetAnchor>(step) ||
                                     (part && std::holds_alternative<Ref<AnchorTable>>(part->value));
            if (!setsAnchors) {
                Ids movedAnywhere = steps.fallback ? steps.replaced : Ids();
                for (const BlockId id : steps.added)
                    movedAnywhere.erase(id);
                checkAnchors(oldDocument, document, before, after, flatBefore, flatAfter, moves == 0,
                             movedAnywhere, anchorCounts);
            }
            checkOrder(flatAfter, flatBefore, mapping.inverted(), random);
            checkDeleted(oldShadow, after, mapping, steps.replaced, steps.added, flatBefore, flatAfter,
                         containersIn(oldDocument), steps.fallback);
            checkDeleted(steps.shadow, before, mapping.inverted(), steps.added, steps.replaced, flatAfter,
                         flatBefore, containersIn(document), {});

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
            REQUIRE(undoStep(document, history[i]).ok());
            REQUIRE(document == versions[i]);
            const auto restored = nodesOf(document);
            for (const auto& [id, node] : nodesOf(versions[i]))
                if (restoredBy[i].contains(id))
                    REQUIRE(restored.at(id) == node);
        }
        for (std::size_t i = 0; i < history.size(); ++i) {
            INFO("redo of step " << i << " of kind " << history[i].step.index());
            REQUIRE(redoStep(document, history[i]).ok());
            REQUIRE(document == versions[i + 1]);
        }
    }
    CHECK(reordered >= 20); // the generator does move blocks
    for (const int count : made)
        CHECK(count >= 100);
    for (const int count : anchorCounts.moved)
        CHECK(count >= 50);                   // each kind really is moved
    for (const int count : anchorCounts.lost) // OpaqueRange: only with its story
        CHECK(count >= 1);
}
