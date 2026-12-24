#include "core/commands/format.h"
#include "core/commands/format_copy.h"
#include "core/commands/list.h"
#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "support/commands.h"
#include "support/notation.h"
#include "support/random_documents.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Commands on random nested documents with random selections. Deleting is compared with the plain model in
// support/random_documents.h.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::commands_random {

using namespace random_documents;

namespace {

// Checks each anchor after deleting from one place to a later one, or `inCells`: it covers what is left of
// the units it covered, no more, and it is lost only if nothing at all is left in it.
void checkAnchors(const Document& before, const Document& after, StoryKind kind, Position from, Position to,
                  const std::set<BlockId>& inCells) {
    const Placed old = placed(blocksOf(before, kind));
    const Placed now = placed(blocksOf(after, kind));
    const std::set<std::pair<char16_t, const void*>> left(now.units.begin(), now.units.end());
    std::vector<std::size_t> leftBefore{0}; // how many units before each one are left
    for (const auto& unit : old.units)
        leftBefore.push_back(leftBefore.back() + left.count(unit));

    for (std::size_t i = 0; i < before.anchors->size(); ++i) {
        const Anchor anchor = before.anchors->anchors()[i];
        const std::optional<AnchorRecord> found = after.anchors->find(anchor.id);
        INFO("anchor " << anchor.id.value << " of kind " << static_cast<int>(anchor.kind));
        if (!old.starts.contains(anchor.start.block)) { // in another story
            REQUIRE(found == before.anchors->at(i));
            continue;
        }
        const std::size_t start = leftBefore[old.indexOf(anchor.start)];
        const std::size_t end = leftBefore[old.indexOf(anchor.end)];
        // Whether the end of a paragraph that is not selected lies in the anchor.
        bool hasMark = false;
        const auto isBefore = [&old](Position a, Position b) {
            const auto order = [&old](Position at) {
                return std::pair(std::ranges::find(old.paragraphs, at.block) - old.paragraphs.begin(),
                                 at.offset);
            };
            return order(a) < order(b);
        };
        for (std::size_t each = 0; each + 1 < old.paragraphs.size(); ++each) {
            const BlockId id = old.paragraphs[each];
            const Position mark{
                id, static_cast<std::uint32_t>(old.starts.at(old.paragraphs[each + 1]) - old.starts.at(id))};
            const bool isSelected =
                inCells.empty() ? !isBefore(mark, from) && isBefore(mark, to) : inCells.contains(id);
            const bool isCovered = !isBefore(mark, anchor.start) && isBefore(mark, anchor.end);
            hasMark = hasMark || (isCovered && !isSelected);
        }
        if (!found) {
            REQUIRE(anchor.kind != AnchorKind::OpaqueRange);
            REQUIRE(anchor.start != anchor.end);
            REQUIRE(start == end);
            REQUIRE_FALSE(hasMark);
            continue;
        }
        REQUIRE(now.indexOf(found->anchor.start) == start);
        REQUIRE(now.indexOf(found->anchor.end) == end);
        // Each end stays in its container if a paragraph at or before it is left there (step.h,
        // ReplaceChildren).
        const auto staysInside = [&](BlockId was, BlockId is) {
            return std::ranges::all_of(old.containers, [&](const auto& container) {
                const auto& [id, inside] = container;
                const auto still = now.containers.find(id);
                if (still == now.containers.end() || !inside.contains(was))
                    return true;
                const auto behind = std::next(std::ranges::find(old.paragraphs, was));
                const bool isAnyLeft = std::any_of(old.paragraphs.begin(), behind, [&](BlockId each) {
                    return inside.contains(each) && still->second.contains(each);
                });
                return !isAnyLeft || still->second.contains(is);
            });
        };
        REQUIRE(staysInside(anchor.start.block, found->anchor.start.block));
        REQUIRE(staysInside(anchor.end.block, found->anchor.end.block));
        if (anchor.start != anchor.end && anchor.kind != AnchorKind::OpaqueRange)
            REQUIRE(found->anchor.start != found->anchor.end);
    }
}

std::size_t markersIn(const Placed& story, const Document& document) {
    std::set<const void*> markers;
    for (const auto& [id, paragraph] : paragraphsOf(document))
        for (const InlineObject& object : paragraph->objects)
            if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object))
                markers.insert(opaque->get());
    return static_cast<std::size_t>(std::ranges::count_if(
        story.units, [&markers](const auto& unit) { return markers.contains(unit.second); }));
}

std::u16string lettersOf(const Document& document, StoryKind kind) {
    std::u16string result;
    eachNode(blocksOf(document, kind), [&result]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
            result += node->text;
    });
    return result;
}

} // namespace

TEST_CASE("deleting any range of any document does what a plain model does") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::size_t across = 0; // ranges over more than one paragraph
    std::size_t overCells = 0;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 400; ++seed) {
        Random random(seed);
        const Nodes nodes = random.body();
        const Document document = random.document(nodes, seed);
        REQUIRE(validate(document).empty());
        Selection selection{random.place(document), random.place(document)};
        INFO("seed " << seed << ": " << print(document, selection, random.kind));

        // The order of the ends, as the model sees them.
        std::map<BlockId, std::size_t> order;
        each(nodes, [&order](const Node& node) { order.emplace(node.id, order.size()); });
        const auto keyOf = [&order](Position at) { return std::pair(order.at(at.block), at.offset); };
        const auto [from, to] = std::minmax(selection.anchor, selection.head,
                                            [&](Position a, Position b) { return keyOf(a) < keyOf(b); });
        if (from == to)
            continue;
        const std::set<BlockId> inCells = paragraphsInCells(nodes, from, to);
        overCells += inCells.empty() ? 0U : 1U;
        across += from.block == to.block ? 0U : 1U;
        Nodes expected = nodes;
        const Position caret = removeRange(expected, from, to);

        Editor editor(document);
        REQUIRE(editor.setSelection(selection).ok());
        const Transaction transaction = deleteSelection(editor.context(), DeleteUnit::GraphemeAfter);
        REQUIRE(obeysRule1(document, transaction.steps));
        const Result<void> done = editor.run(transaction);
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        const Document after = editor.document();
        REQUIRE(validate(after).empty());
        const StoryId storyId{random.kind == StoryKind::Body ? 1U : 3U};
        const Document wanted =
            withStory(withoutAnchors(document), {storyId, random.kind, toBlocks(expected), {}});
        INFO("after:    " << print(after, editor.selection(), random.kind));
        INFO("expected: " << print(wanted, {caret, caret}, random.kind));
        REQUIRE(equalIgnoringBlockIds(withoutAnchors(after), wanted));

        // The IDs of the paragraphs may differ, so the caret is compared by their number.
        const auto numberOf = [](const Placed& story, BlockId id) {
            return std::ranges::find(story.paragraphs, id) - story.paragraphs.begin();
        };
        const Position now = editor.selection().head;
        REQUIRE(editor.selection().anchor == now);
        REQUIRE(now.offset == caret.offset);
        REQUIRE(numberOf(placed(blocksOf(after, random.kind)), now.block) ==
                numberOf(placed(toBlocks(expected)), caret.block));
        checkAnchors(document, after, random.kind, from, to, inCells);

        // What is outside is not even copied, unless a field marker in it lost its partner.
        const Paragraphs paragraphs = paragraphsOf(after);
        std::map<BlockId, std::size_t> lengths;
        each(expected, [&lengths](const Node& node) { lengths.emplace(node.id, node.units.size()); });
        for (const auto& [id, old] : paragraphsOf(document)) {
            const auto found = order.find(id);
            const bool isOutside =
                found == order.end() ||
                (inCells.empty() ? found->second < order.at(from.block) || found->second > order.at(to.block)
                                 : !inCells.contains(id));
            if (isOutside && (found == order.end() || lengths.at(id) == old->text.size()))
                REQUIRE(paragraphs.at(id) == old);
        }

        if (after == document)
            continue;
        REQUIRE(editor.undo());
        REQUIRE(editor.document() == document);
        REQUIRE(editor.selection() == selection);
        REQUIRE(editor.redo());
        REQUIRE(editor.document() == after);
    }
    CHECK(across > 250);
    CHECK(overCells > 20);
}

TEST_CASE("any command at any selection gives a valid document and can be undone") {
    constexpr std::uint32_t firstSeed = 20261222;
    const std::vector<std::pair<std::string, Command>> commands{
        {"type", [](const EditContext& c) { return insertText(c, u"x"); }},
        {"type lines", [](const EditContext& c) { return insertText(c, u"\r\ny\n"); }},
        {"backspace", [](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeBefore); }},
        {"delete", [](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeAfter); }},
        {"delete a word", [](const EditContext& c) { return deleteSelection(c, DeleteUnit::WordBefore); }},
        {"enter", splitParagraph},
        {"bold",
         [](const EditContext& c) { return applyRunProps(c, RunPropsPatch().set(&RunProps::bold, true)); }},
        {"not bold",
         [](const EditContext& c) { return applyRunProps(c, RunPropsPatch().clear(&RunProps::bold)); }},
        {"center",
         [](const EditContext& c) {
             return applyParagraphProps(
                 c, ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::Center));
         }},
        {"heading", [](const EditContext& c) { return applyStyle(c, "Heading").value(); }},
        {"no list", [](const EditContext& c) { return setList(c, NumId{}).value(); }},
        {"numbers", [](const EditContext& c) { return startList(c, ListKind::Numbered); }},
        {"bullets", [](const EditContext& c) { return startList(c, ListKind::Bulleted); }},
        {"deeper", [](const EditContext& c) { return changeListLevel(c, 1); }},
        {"indent", [](const EditContext& c) { return changeIndent(c, 1); }},
        {"clear the format", clearFormat}};

    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 35; ++seed) {
        INFO("seed " << seed);
        Random random(seed);
        const Document start = random.document(random.body(), seed);
        auto now = std::chrono::steady_clock::time_point();
        Editor editor(start, [&now] { return now += std::chrono::seconds(2); }); // so no typing is merged
        std::vector<Document> versions{start};
        for (int i = 0; i < 20; ++i) {
            const Position head = random.place(editor.document());
            const Selection chosen{random.pick(2) == 0 ? head : random.place(editor.document()), head};
            REQUIRE(editor.setSelection(chosen).ok());
            const auto& [name, command] = commands[random.pick(commands.size())];
            const Document before = editor.document();
            INFO(name << " at " << print(before, chosen, random.kind));
            const Transaction transaction = command(editor.context());
            REQUIRE(obeysRule1(before, transaction.steps));
            const Result<void> done = editor.run(transaction);
            INFO((done ? std::string() : done.error().message));
            REQUIRE(done.ok());
            const Document& after = editor.document();
            REQUIRE(validate(after).empty());
            if (transaction.steps.empty()) {
                REQUIRE(after == before);
                continue;
            }
            REQUIRE((after != before || transaction.label == UndoLabel::Typing)); // x typed over an x
            ++edits[name];
            if (chosen.anchor == chosen.head) // only a selection deletes field markers
                REQUIRE(markersIn(placed(blocksOf(after, random.kind)), after) ==
                        markersIn(placed(blocksOf(before, random.kind)), before));
            REQUIRE(transaction.selectionAfter.has_value());
            if (transaction.label != UndoLabel::Typing && transaction.label != UndoLabel::Deletion &&
                transaction.label != UndoLabel::ParagraphSplit) {
                REQUIRE(lettersOf(after, random.kind) == lettersOf(before, random.kind));
                REQUIRE(editor.selection() == chosen);
            }
            versions.push_back(after);
        }
        while (versions.size() > 1) {
            REQUIRE(editor.document() == versions.back());
            versions.pop_back();
            REQUIRE(editor.undo());
        }
        REQUIRE(editor.document() == start);
        REQUIRE_FALSE(editor.undo());
    }
    for (const auto& [name, command] : commands) {
        INFO(name);
        CHECK(edits[name] > 8);
    }
}

} // namespace de::test::commands_random
