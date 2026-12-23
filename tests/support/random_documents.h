#pragma once

#include "core/edit/editor.h"
#include "support/build.h"
#include "support/commands.h"
#include "support/notation.h"
#include "support/random_anchors.h"
#include "support/random_steps.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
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

// Random nested documents, and a plain model of deleting, which does what SPEC 5.5 and 6.5 say one block and
// one paragraph mark at a time, on a tree it can change.
namespace de::test::random_documents {

enum class Kind : std::uint8_t { Paragraph, Table, Row, Cell, Wrapper, FieldBlock, Opaque };

struct Node {
    Kind kind = Kind::Paragraph;
    BlockId id;
    Paragraph attributes = {}; // of a paragraph: all but its content
    Units units = {};          // its content
    CellProps cell = {};       // of a cell
    RowProps row = {};         // of a row
    std::size_t columns = 0;   // of a table's grid
    std::vector<Node> children = {};
    bool isCovered = false; // lies between the ends of the range; of a paragraph: its mark is selected
};
using Nodes = std::vector<Node>;

inline bool holdsList(const Node& node) {
    return node.kind == Kind::Cell || node.kind == Kind::Wrapper || node.kind == Kind::FieldBlock;
}

inline BlockList toBlocks(const Nodes& nodes);

inline Ref<Row> toRow(const Node& node) {
    Row result;
    result.id = node.id;
    result.props = ref(node.row);
    for (const Node& child : node.children) {
        Cell cell;
        cell.id = child.id;
        cell.props = ref(child.cell);
        cell.children = toBlocks(child.children);
        result.cells.push_back(ref(std::move(cell)));
    }
    return ref(std::move(result));
}

inline Block toBlock(const Node& node) {
    switch (node.kind) {
    case Kind::Table: {
        Table result;
        result.id = node.id;
        for (const Node& child : node.children)
            result.rows.push_back(toRow(child));
        result.grid.assign(node.columns, fromPoints(72));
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

inline BlockList toBlocks(const Nodes& nodes) {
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
inline bool endsWell(const Nodes& nodes) {
    if (nodes.empty())
        return false;
    const Node& last = nodes.back();
    return last.kind == Kind::Paragraph ||
           ((last.kind == Kind::Wrapper || last.kind == Kind::FieldBlock) && endsWell(last.children));
}
inline bool startsWell(const Nodes& nodes) {
    if (nodes.empty())
        return false;
    const Node& first = nodes.front();
    return first.kind == Kind::Paragraph ||
           ((first.kind == Kind::Wrapper || first.kind == Kind::FieldBlock) && startsWell(first.children));
}
inline bool isValid(const Nodes& body) {
    bool result = endsWell(body);
    each(body, [&result](const Node& node) {
        result = result && (!holdsList(node) || endsWell(node.children)) &&
                 (node.kind != Kind::FieldBlock || startsWell(node.children));
    });
    return result;
}

// --- The model of deleting

using Pairs = std::map<PairId, int>;

inline std::optional<PairId> pairOf(const Unit& unit) {
    if (unit.character != objectCharacter)
        return {};
    const auto* marker = std::get_if<Ref<OpaqueInline>>(&unit.object);
    return marker ? std::optional((*marker)->pair) : std::nullopt;
}

inline Pairs pairsOf(const Nodes& body) {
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
inline bool findIn(Nodes& list, bool isList, const std::function<bool(const Node&)>& test,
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
inline Position startOf(const Node& node) {
    if (node.kind == Kind::Paragraph)
        return {node.id, 0};
    for (const Node& child : node.children)
        if (const Position start = startOf(child); start.block != BlockId{})
            return start;
    return {};
}

inline void removeMark(Nodes& body, BlockId id, Position& caret) {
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

// The cells that a selection between two paragraphs means, the first one first: all that show in the smallest
// rectangle around the cells of both. None if both are in one cell or not in one table.
struct CellsBetween {
    std::vector<Node*> cells;
    Node* table = nullptr;
    std::size_t top = 0, bottom = 0, left = 0, right = 0; // rows and columns of the rectangle
};
inline CellsBetween cellsBetween(Nodes& body, BlockId from, BlockId to) {
    Node* table = nullptr; // the innermost one that holds both
    const auto holds = [](Node& node, BlockId id) {
        bool isFound = false;
        each(node.children, [&](const Node& child) { isFound = isFound || child.id == id; });
        return isFound;
    };
    each(body, [&](Node& node) {
        if (node.kind == Kind::Table && holds(node, from) && holds(node, to))
            table = &node;
    });
    if (!table)
        return {};
    // What each cell covers on the grid, with the merged ones below it.
    struct Box {
        Node* cell;
        std::size_t top, bottom, left, right;
        bool hasEnd;
    };
    std::vector<Box> boxes;
    std::size_t rowNumber = 0;
    for (Node& line : table->children) {
        std::size_t column = line.row.gridBefore.value_or(0);
        for (Node& cell : line.children) {
            const std::size_t right = column + cell.cell.gridSpan.value_or(1);
            const bool hasEnd = holds(cell, from) || holds(cell, to);
            const auto above = std::ranges::find_if(boxes, [&](const Box& box) {
                return box.bottom == rowNumber && box.left == column && box.right == right;
            });
            if (cell.cell.verticalMerge == VerticalMerge::Continue && above != boxes.end()) {
                ++above->bottom;
                above->hasEnd = above->hasEnd || hasEnd;
            } else {
                boxes.push_back({&cell, rowNumber, rowNumber + 1, column, right, hasEnd});
            }
            column = right;
        }
        ++rowNumber;
    }
    Box all{nullptr, rowNumber, 0, table->columns, 0, false};
    std::size_t ends = 0;
    for (const Box& box : boxes) {
        if (!box.hasEnd)
            continue;
        ++ends;
        all = {nullptr,
               std::min(all.top, box.top),
               std::max(all.bottom, box.bottom),
               std::min(all.left, box.left),
               std::max(all.right, box.right),
               false};
    }
    CellsBetween result{{}, table, all.top, all.bottom, all.left, all.right};
    for (const Box& box : boxes)
        if (ends > 1 && box.top < all.bottom && box.bottom > all.top && box.left < all.right &&
            box.right > all.left)
            result.cells.push_back(box.cell);
    return result;
}

// The paragraphs in the cells that such a selection means. None if it is one of text.
inline std::set<BlockId> paragraphsInCells(Nodes nodes, Position from, Position to) {
    std::set<BlockId> result;
    for (Node* cell : cellsBetween(nodes, from.block, to.block).cells)
        each(cell->children, [&result](const Node& node) { result.insert(node.id); });
    return result;
}

// Deletes from one place up to a later one. Returns where the caret is then.
inline Position removeRange(Nodes& body, Position from, Position to) {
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
    // Field markers whose partners went. Before the paragraph ends, since a paragraph with nothing else is
    // empty for the join.
    const auto removeLone = [&] {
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
    };
    if (const std::vector<Node*> cells = cellsBetween(body, from.block, to.block).cells; !cells.empty()) {
        for (Node* cell : cells) {
            // Of those directly in the cell the first one stays, with the look of the last. If there are
            // none, of those in its containers.
            std::vector<Node> inCell;
            std::ranges::copy_if(cell->children, std::back_inserter(inCell),
                                 [](const Node& node) { return node.kind == Kind::Paragraph; });
            if (inCell.empty())
                each(cell->children, [&inCell](const Node& node) {
                    if (node.kind == Kind::Paragraph)
                        inCell.push_back(node);
                });
            Node rest = inCell.back();
            rest.id = inCell.front().id;
            rest.units.clear();
            rest.attributes.mark.marks = nullptr;
            cell->children = {rest};
        }
        caret = {cells.front()->children.front().id, 0};
        removeLone();
    } else if (from.block == to.block) {
        each(body, [&](Node& node) {
            if (node.id == from.block)
                node.units.erase(node.units.begin() + from.offset, node.units.begin() + to.offset);
        });
        removeLone();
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
        removeLone();
        for (auto id = marks.rbegin(); id != marks.rend(); ++id)
            removeMark(body, *id, caret);
    }
    return caret;
}

// --- Random documents

// The blocks of the only story of this kind.
inline BlockList blocksOf(const Document& document, StoryKind kind) {
    for (const Ref<Story>& story : document.stories->all())
        if (story->kind == kind)
            return story->blocks;
    return {};
}

class Random {
public:
    // `firstLetter`: of the text, for two documents that share none.
    explicit Random(std::uint32_t seed, char16_t firstLetter = 0x4E00)
        : random_(seed), nextLetter_(firstLetter) {
        constexpr std::array others{StoryKind::Header, StoryKind::Footer, StoryKind::Footnote,
                                    StoryKind::Comment};
        kind = pick(2) == 0 ? StoryKind::Body : others[pick(others.size())];
    }

    StoryKind kind; // of the story with the blocks
    // Of the text. One object each, so that they are two links.
    std::array<Ref<Link>, 2> links{ref(Link{u"https://example.org", {}, {}}),
                                   ref(Link{u"https://example.org", {}, {}})};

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
            result.link = links[pick(2)];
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
        if (pick(4) == 0)
            props = {}; // only such a paragraph takes the properties of pasted text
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
                result.push_back(holder(Kind::Wrapper, list(depth + 1, mayEnd, isLastOnly)));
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

    Node holder(Kind type, Nodes children) {
        Node result{type, newId()};
        result.children = std::move(children);
        return result;
    }

    Node fieldBlock(int depth, bool mayEndSection) {
        Node result = holder(Kind::FieldBlock, list(depth + 1, mayEndSection, true));
        if (!startsWell(result.children))
            result.children.insert(result.children.begin(), paragraph(false));
        return result;
    }

    Node table(int depth) {
        Node result{Kind::Table, newId()};
        result.columns = 1 + pick(5);
        for (std::size_t rows = pick(6) == 0 ? 0 : 1 + pick(3); rows > 0; --rows) {
            Node row{Kind::Row, newId()};
            // Often the same cells as in the row above, some of them merged with those.
            const Node* above = result.children.empty() || pick(3) == 0 ? nullptr : &result.children.back();
            auto free = static_cast<std::uint32_t>(result.columns);
            if (above) {
                row.row = above->row;
            } else {
                if (free > 1 && pick(3) == 0)
                    row.row.gridBefore = 1 + static_cast<std::uint32_t>(pick(free - 1));
                free -= row.row.gridBefore.value_or(0);
                if (free > 1 && pick(3) == 0)
                    row.row.gridAfter = 1 + static_cast<std::uint32_t>(pick(free - 1));
                free -= row.row.gridAfter.value_or(0);
            }
            for (std::size_t cells = above ? above->children.size() : 1 + pick(std::min(free, 3U)); cells > 0;
                 --cells) {
                Node next = holder(Kind::Cell, list(depth + 1, false, false));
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
    char16_t nextLetter_;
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

inline Placed placed(const BlockList& blocks) {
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

inline Document withoutAnchors(Document document) {
    document.anchors = emptyOf<AnchorTable>();
    return document;
}

} // namespace de::test::random_documents
