#include "core/commands/format.h"
#include "core/commands/list.h"
#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "support/commands.h"
#include "support/notation.h"
#include "support/random_anchors.h"
#include "support/random_steps.h"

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

// Commands on random nested documents with random selections. Deleting is compared with a plain model, which
// does what SPEC 5.5 and 6.5 say one block and one paragraph mark at a time, on a tree it can change.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::commands_random {

namespace {

enum class Kind : std::uint8_t { Paragraph, Table, Row, Cell, Wrapper, FieldBlock, Opaque };

struct Node {
    Kind kind = Kind::Paragraph;
    BlockId id;
    Paragraph attributes = {}; // of a paragraph: all but its content
    Units units = {};          // its content
    CellProps cell = {};       // of a cell
    std::vector<Node> children = {};
    bool isCovered = false; // lies between the ends of the range; of a paragraph: its mark is selected
};
using Nodes = std::vector<Node>;

bool holdsList(const Node& node) {
    return node.kind == Kind::Cell || node.kind == Kind::Wrapper || node.kind == Kind::FieldBlock;
}

BlockList toBlocks(const Nodes& nodes);

Ref<Row> toRow(const Node& node) {
    Row result;
    result.id = node.id;
    for (const Node& child : node.children) {
        Cell cell;
        cell.id = child.id;
        cell.props = ref(child.cell);
        cell.children = toBlocks(child.children);
        result.cells.push_back(ref(std::move(cell)));
    }
    return ref(std::move(result));
}

Block toBlock(const Node& node) {
    switch (node.kind) {
    case Kind::Table: {
        Table result;
        result.id = node.id;
        for (const Node& child : node.children)
            result.rows.push_back(toRow(child));
        result.grid.assign(3, fromPoints(72));
        return ref(std::move(result));
    }
    case Kind::Wrapper: {
        Wrapper result;
        result.id = node.id;
        result.children = toBlocks(node.children);
        return ref(std::move(result));
    }
    case Kind::FieldBlock: {
        FieldBlock result = contents();
        result.id = node.id;
        result.children = toBlocks(node.children);
        return ref(std::move(result));
    }
    case Kind::Opaque: {
        OpaqueBlock result = opaque();
        result.id = node.id;
        return ref(std::move(result));
    }
    default: {
        Paragraph result = node.attributes;
        result.id = node.id;
        setContent(result, node.units);
        return ref(std::move(result));
    }
    }
}

BlockList toBlocks(const Nodes& nodes) {
    std::vector<Block> result;
    for (const Node& node : nodes)
        result.push_back(toBlock(node));
    return BlockList(result);
}

// Calls visit(node) for all nodes in reading order, a parent first.
template <class List, class Visit> void each(List& nodes, const Visit& visit) {
    for (auto& node : nodes) {
        visit(node);
        each(node.children, visit);
    }
}

// Rule 1 of SPEC 4.3.
bool endsWell(const Nodes& nodes) {
    if (nodes.empty())
        return false;
    const Node& last = nodes.back();
    return last.kind == Kind::Paragraph ||
           ((last.kind == Kind::Wrapper || last.kind == Kind::FieldBlock) && endsWell(last.children));
}
bool startsWell(const Nodes& nodes) {
    if (nodes.empty())
        return false;
    const Node& first = nodes.front();
    return first.kind == Kind::Paragraph ||
           ((first.kind == Kind::Wrapper || first.kind == Kind::FieldBlock) && startsWell(first.children));
}
bool isValid(const Nodes& body) {
    bool result = endsWell(body);
    each(body, [&result](const Node& node) {
        result = result && (!holdsList(node) || endsWell(node.children)) &&
                 (node.kind != Kind::FieldBlock || startsWell(node.children));
    });
    return result;
}

// --- The model of deleting

using Pairs = std::map<PairId, int>;

std::optional<PairId> pairOf(const Unit& unit) {
    if (unit.character != objectCharacter)
        return {};
    const auto* marker = std::get_if<Ref<OpaqueInline>>(&unit.object);
    return marker ? std::optional((*marker)->pair) : std::nullopt;
}

Pairs pairsOf(const Nodes& body) {
    Pairs result;
    each(body, [&result](const Node& node) {
        for (const Unit& unit : node.units)
            if (const auto pair = pairOf(unit))
                ++result[*pair];
    });
    return result;
}

// Calls use(list, index) for the first block in reading order that the test holds for. Returns whether there
// is one.
bool findIn(Nodes& list, bool isList, const std::function<bool(const Node&)>& test,
            const std::function<void(Nodes&, std::size_t)>& use) {
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (isList && test(list[i])) {
            use(list, i);
            return true;
        }
        if (findIn(list[i].children, holdsList(list[i]), test, use))
            return true;
    }
    return false;
}

// The first place in a node.
Position startOf(const Node& node) {
    if (node.kind == Kind::Paragraph)
        return {node.id, 0};
    for (const Node& child : node.children)
        if (const Position start = startOf(child); start.block != BlockId{})
            return start;
    return {};
}

void removeMark(Nodes& body, BlockId id, Position& caret) {
    findIn(
        body, true, [id](const Node& node) { return node.id == id; },
        [&body, &caret](Nodes& list, std::size_t i) {
            Node& node = list[i];
            node.attributes.mark.marks = nullptr;
            if (i + 1 == list.size())
                return;
            if (Node& next = list[i + 1]; next.kind == Kind::Paragraph) {
                if (node.units.empty())
                    node.attributes = next.attributes;
                node.attributes.mark = next.attributes.mark;
                node.units.insert(node.units.end(), next.units.begin(), next.units.end());
                list.erase(list.begin() + signedOf(i + 1));
            } else if (node.units.empty()) {
                const Node old = node;
                list.erase(list.begin() + signedOf(i));
                if (!isValid(body))
                    list.insert(list.begin() + signedOf(i), old);
                else if (caret.block == old.id)
                    caret = startOf(list[i]);
            }
        });
}

// Deletes from one place up to a later one. Returns where the caret is then.
Position removeRange(Nodes& body, Position from, Position to) {
    std::vector<Node> paragraphs;
    each(body, [&paragraphs](const Node& node) {
        if (node.kind == Kind::Paragraph)
            paragraphs.push_back(node);
    });
    if (from.block != to.block && from == Position{paragraphs.front().id, 0} &&
        to == Position{paragraphs.back().id, static_cast<std::uint32_t>(paragraphs.back().units.size())}) {
        Node last = paragraphs.back();
        last.units.clear();
        body = {last};
        return {last.id, 0};
    }

    Position caret = from;
    const Pairs before = pairsOf(body);
    if (from.block == to.block) {
        each(body, [&](Node& node) {
            if (node.id == from.block)
                node.units.erase(node.units.begin() + from.offset, node.units.begin() + to.offset);
        });
    } else {
        // The text, and what is covered: nodes that start and end between the two paragraphs.
        std::vector<BlockId> marks;
        bool isInside = false;
        const std::function<bool(Node&)> visit = [&](Node& node) { // whether all of it is inside
            bool isWhole = isInside;
            if (node.id == from.block) {
                node.units.resize(from.offset);
                marks.push_back(node.id);
                isInside = true;
                return false;
            }
            if (node.id == to.block) {
                node.units.erase(node.units.begin(), node.units.begin() + to.offset);
                isInside = false;
                return false;
            }
            for (Node& child : node.children)
                isWhole = visit(child) && isWhole;
            isWhole = isWhole && isInside;
            node.isCovered = isWhole;
            if (node.kind == Kind::Paragraph && isWhole) {
                node.units.clear();
                marks.push_back(node.id);
            }
            return isWhole;
        };
        for (Node& node : body)
            visit(node);

        const auto isGoing = [](const Node& node) { return node.isCovered && node.kind != Kind::Paragraph; };
        while (findIn(body, true, isGoing, [&](Nodes& list, std::size_t i) {
            Node last; // the last paragraph in all that go from this list
            for (const Node& old : list)
                if (isGoing(old))
                    each(old.children, [&last](const Node& node) {
                        if (node.kind == Kind::Paragraph)
                            last = node;
                    });
            std::erase_if(list, isGoing);
            if (!isValid(body)) // it has to stay, but empty
                list.insert(list.begin() + signedOf(i), last);
        })) {
        }
        for (auto id = marks.rbegin(); id != marks.rend(); ++id)
            removeMark(body, *id, caret);
    }
    const Pairs after = pairsOf(body);
    each(body, [&](Node& node) {
        const auto isLone = [&](const Unit& unit) {
            const auto pair = pairOf(unit);
            return pair && after.at(*pair) != before.at(*pair);
        };
        if (node.id == caret.block)
            caret.offset -= static_cast<std::uint32_t>(
                std::count_if(node.units.begin(), node.units.begin() + caret.offset, isLone));
        std::erase_if(node.units, isLone);
    });
    return caret;
}

// --- Random documents

// The blocks of the only story of this kind.
BlockList blocksOf(const Document& document, StoryKind kind) {
    for (const Ref<Story>& story : document.stories->all())
        if (story->kind == kind)
            return story->blocks;
    return {};
}

class Random {
public:
    explicit Random(std::uint32_t seed) : random_(seed) {
        constexpr std::array others{StoryKind::Header, StoryKind::Footer, StoryKind::Footnote,
                                    StoryKind::Comment};
        kind = pick(2) == 0 ? StoryKind::Body : others[pick(others.size())];
    }

    StoryKind kind; // of the story with the blocks

    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    Nodes body() {
        Nodes result = list(0, kind == StoryKind::Body, false);
        for (std::size_t count = pick(4); count > 0; --count)
            addField(result);
        return result;
    }

    // With some anchors of all kinds.
    Document document(const Nodes& body, std::uint32_t seed) {
        Document result = notation::emptyDocument();
        result.stories = ref(StoryMap({ref(Story{{1}, StoryKind::Body, toBlocks(body), {}})}));
        result = movedTo(kind, result);
        if (kind != StoryKind::Comment) { // comment ranges need one
            Paragraph note = p(u"comment");
            note.id = {100001};
            result = withStory(result, {{2}, StoryKind::Comment, blocks(note), {}});
            Comment comment;
            comment.id = {1};
            comment.story = {2};
            result.comments = ref(CommentTable({comment}));
        }
        RandomAnchors anchors(seed);
        for (std::size_t count = pick(12); count > 0; --count)
            REQUIRE(applyStep(result, anchors.next(result)).ok());
        return result;
    }

    // Often at an edge of the text.
    Position place(const Document& document) {
        std::vector<Ref<Paragraph>> all;
        eachNode(blocksOf(document, kind), [&all]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                all.push_back(node);
        });
        const Paragraph& chosen = *all[pick(all.size())];
        const std::size_t length = chosen.text.size();
        const std::size_t offset = pick(3) == 0 ? 0 : pick(3) == 0 ? length : pick(length + 1);
        return {chosen.id, static_cast<std::uint32_t>(offset)};
    }

private:
    BlockId newId() { return {nextId_++}; }

    Run look() {
        Run result;
        result.props = ref(pick(3) == 0 ? bold() : RunProps{});
        if (pick(4) == 0)
            result.link = links_[pick(2)];
        if (pick(4) == 0)
            result.marks = notation::insertedByAnn();
        return result;
    }

    // Each letter is there once, so nothing can be lost or moved unseen. All are clusters of their own.
    Unit letter() {
        Unit unit;
        unit.character = nextLetter_++;
        unit.attributes = look();
        return unit;
    }

    Node paragraph(bool mayEndSection) {
        Node result;
        result.id = newId();
        for (std::size_t length = pick(3) == 0 ? 0 : pick(5); length > 0; --length) {
            result.units.push_back(letter());
            if (pick(8) == 0) {
                result.units.back().character = objectCharacter;
                result.units.back().object = ref(Break{});
            }
        }
        ParagraphProps props;
        if (pick(3) == 0)
            props.style = pick(2) == 0 ? "Heading" : "ListItem";
        if (pick(3) == 0)
            props.numbering = NumId{pick(3)};
        props.spaceBefore = static_cast<Emu>(result.id.value); // tells which paragraph's properties won
        result.attributes.props = ref(std::move(props));
        result.attributes.mark.props = ref(test::only(&RunProps::size, static_cast<Emu>(result.id.value)));
        if (pick(4) == 0)
            result.attributes.mark.marks = notation::insertedByAnn();
        if (mayEndSection && pick(3) == 0)
            result.attributes.mark.sectionBreak =
                ref(test::only(&SectionProps::pageWidth, static_cast<Emu>(result.id.value)));
        return result;
    }

    // `isLastOnly`: a section may end only in the last paragraph.
    Nodes list(int depth, bool mayEndSection, bool isLastOnly) {
        Nodes result;
        for (std::size_t count = 1 + pick(depth == 0 ? 6 : 3); count > 0; --count) {
            const bool mayEnd = mayEndSection && (!isLastOnly || count == 1);
            const std::size_t choice = depth > 3 ? 9 : pick(depth == 0 ? 10 : 14);
            if (choice == 0 || choice == 1)
                result.push_back(table(depth));
            else if (choice == 2)
                result.push_back({Kind::Wrapper, newId(), {}, {}, {}, list(depth + 1, mayEnd, isLastOnly)});
            else if (choice == 3)
                result.push_back(fieldBlock(depth, mayEnd));
            else if (choice == 4)
                result.push_back({Kind::Opaque, newId()});
            else
                result.push_back(paragraph(mayEnd));
        }
        if (!endsWell(result))
            result.push_back(paragraph(false));
        return result;
    }

    Node fieldBlock(int depth, bool mayEndSection) {
        Node result{Kind::FieldBlock, newId(), {}, {}, {}, list(depth + 1, mayEndSection, true)};
        if (!startsWell(result.children))
            result.children.insert(result.children.begin(), paragraph(false));
        return result;
    }

    Node table(int depth) {
        Node result{Kind::Table, newId()};
        for (std::size_t rows = pick(6) == 0 ? 0 : 1 + pick(3); rows > 0; --rows) {
            Node row{Kind::Row, newId()};
            // Often the same cells as in the row above, some of them merged with those.
            const Node* above = result.children.empty() || pick(3) == 0 ? nullptr : &result.children.back();
            std::uint32_t free = 3; // columns of the grid
            for (std::size_t cells = above ? above->children.size() : 1 + pick(3); cells > 0; --cells) {
                Node next{Kind::Cell, newId(), {}, {}, {}, list(depth + 1, false, false)};
                const auto room = free - static_cast<std::uint32_t>(cells) + 1;
                if (above)
                    next.cell.gridSpan = above->children[row.children.size()].cell.gridSpan;
                else if (room > 1 && pick(3) == 0)
                    next.cell.gridSpan = 2 + static_cast<std::uint32_t>(pick(room - 1));
                if (pick(3) == 0)
                    next.cell.verticalMerge = above ? VerticalMerge::Continue : VerticalMerge::Start;
                free -= next.cell.gridSpan.value_or(1);
                row.children.push_back(std::move(next));
            }
            result.children.push_back(std::move(row));
        }
        return result;
    }

    // Two or three markers of a new pair, in order, anywhere in the body.
    void addField(Nodes& body) {
        std::vector<Node*> all;
        each(body, [&all](Node& node) {
            if (node.kind == Kind::Paragraph)
                all.push_back(&node);
        });
        std::vector<std::pair<std::size_t, std::size_t>> places;
        for (std::size_t count = 2 + pick(2); count > 0; --count) {
            const std::size_t chosen = pick(all.size());
            places.emplace_back(chosen, pick(all[chosen]->units.size() + 1));
        }
        std::ranges::sort(places);
        const PairId pair{nextPair_++};
        for (std::size_t i = places.size(); i-- > 0;) { // from the last on, so that the places stay right
            Unit unit = letter();
            unit.character = objectCharacter;
            const MarkerRole role = i == 0                   ? MarkerRole::FieldBegin
                                    : i + 1 == places.size() ? MarkerRole::FieldEnd
                                                             : MarkerRole::FieldSeparate;
            unit.object = ref(OpaqueInline{emptyOf<OpaqueXml>(), role, pair});
            Units& units = all[places[i].first]->units;
            units.insert(units.begin() + signedOf(places[i].second), std::move(unit));
        }
    }

    std::mt19937 random_;
    std::uint64_t nextId_ = 1, nextPair_ = 1;
    char16_t nextLetter_ = 0x4E00;
    std::array<Ref<Link>, 2> links_{ref(Link{u"https://example.org", {}, {}}),
                                    ref(Link{u"https://example.org", {}, {}})};
};

// What the units of one story are, in reading order, and where: each letter is there once, and each object is
// one of its own.
struct Placed {
    std::vector<std::pair<char16_t, const void*>> units;
    std::map<BlockId, std::size_t> starts; // of each paragraph among the units
    std::vector<BlockId> paragraphs;
    std::map<BlockId, std::set<BlockId>> containers; // the paragraphs in each cell, Wrapper and FieldBlock

    std::size_t indexOf(Position at) const { return starts.at(at.block) + at.offset; }
};

Placed placed(const BlockList& blocks) {
    Placed result;
    eachNode(blocks, [&result]([[maybe_unused]] const auto& node) {
        if constexpr (requires { node->children; }) {
            std::set<BlockId>& inside = result.containers[node->id];
            eachNode(node->children, [&inside]([[maybe_unused]] const auto& child) {
                if constexpr (std::is_same_v<decltype(child), const Ref<Paragraph>&>)
                    inside.insert(child->id);
            });
        }
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
            result.starts.emplace(node->id, result.units.size());
            result.paragraphs.push_back(node->id);
            std::size_t object = 0;
            for (const char16_t unit : node->text) {
                const void* held = nullptr;
                if (unit == objectCharacter)
                    held = std::visit([](const auto& each) { return static_cast<const void*>(each.get()); },
                                      node->objects[object++]);
                result.units.emplace_back(unit, held);
            }
        }
    });
    return result;
}

// Checks each anchor after deleting from one place to a later one: it covers what is left of the units it
// covered, no more, and it is lost only if nothing at
// all is left in it.
void checkAnchors(const Document& before, const Document& after, StoryKind kind, Position from, Position to) {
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
            const bool isSelected = !isBefore(mark, from) && isBefore(mark, to);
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

Document withoutAnchors(Document document) {
    document.anchors = emptyOf<AnchorTable>();
    return document;
}

} // namespace

TEST_CASE("deleting any range of any document does what a plain model does") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::size_t across = 0; // ranges over more than one paragraph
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
        checkAnchors(document, after, random.kind, from, to);

        // What is outside is not even copied, unless a field marker in it lost its partner.
        const Paragraphs paragraphs = paragraphsOf(after);
        std::map<BlockId, std::size_t> lengths;
        each(expected, [&lengths](const Node& node) { lengths.emplace(node.id, node.units.size()); });
        for (const auto& [id, old] : paragraphsOf(document)) {
            const auto found = order.find(id);
            const bool isOutside = found == order.end() || found->second < order.at(from.block) ||
                                   found->second > order.at(to.block);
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
        {"deeper", [](const EditContext& c) { return changeListLevel(c, 1); }}};

    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 25; ++seed) {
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
