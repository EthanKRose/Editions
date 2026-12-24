#include "core/commands/slice.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "core/derived/field_instruction.h"
#include "core/edit/block_path.h"
#include "support/random_documents.h"
#include "support/slices.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Random selections of random nested documents, pasted over random selections of the same or another one, and
// compared with a plain model: it copies and pastes on a tree that it can change, one unit at a time.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::paste_random {

using namespace random_documents;

namespace {

// --- The model of copying

bool holds(const Node& node, BlockId id) {
    bool result = false;
    each(node.children, [&](const Node& child) { result = result || child.id == id; });
    return result || node.id == id;
}

// What is selected of some nodes, taken in reading order.
struct Taking {
    Position from, to;
    bool isInside = false;

    Nodes take(const Nodes& list) {
        Nodes result;
        for (const Node& node : list)
            for (Node& taken : take(node))
                result.push_back(std::move(taken));
        return result;
    }
    Nodes take(const Node& node) {
        const bool hasFrom = holds(node, from.block);
        const bool hasTo = holds(node, to.block);
        if (!hasFrom && !hasTo)
            return isInside ? Nodes{node} : Nodes{};
        if (node.kind == Kind::Paragraph) {
            Node result = node;
            if (hasTo) {
                result.units.resize(to.offset);
                result.attributes.mark.sectionBreak = nullptr;
            }
            if (hasFrom)
                result.units.erase(result.units.begin(), result.units.begin() + from.offset);
            isInside = !hasTo;
            return {result};
        }
        if (node.kind != Kind::Table)
            return take(node.children);
        Node result = node;
        result.children.clear();
        for (const Node& line : node.children) {
            Node copy = line;
            bool isTouched = isInside;
            for (Node& box : copy.children) {
                if (holds(box, from.block) && holds(box, to.block))
                    return take(box.children);
                Node last;
                each(box.children, [&last](const Node& child) {
                    if (child.kind == Kind::Paragraph)
                        last = child;
                });
                last.units.clear();
                box.children = take(box.children);
                isTouched = isTouched || !box.children.empty();
                if (!endsWell(box.children))
                    box.children.push_back(last);
            }
            if (isTouched)
                result.children.push_back(copy);
        }
        for (Node& box : result.children.front().children)
            if (box.cell.verticalMerge)
                box.cell.verticalMerge = VerticalMerge::Start;
        return {result};
    }
};

// The table with nothing but the cells of the rectangle.
Node cut(const CellsBetween& area) {
    Node result = *area.table;
    result.columns = area.right - area.left;
    result.children.clear();
    for (std::size_t i = area.top; i < area.bottom; ++i) {
        const Node& old = area.table->children[i];
        Node line = old;
        line.children.clear();
        // How many of these columns are in the rectangle.
        const auto widthOf = [&area](std::size_t first, std::size_t end) {
            first = std::max(first, area.left);
            end = std::min(end, area.right);
            return static_cast<std::uint32_t>(end - std::min(first, end));
        };
        const auto orNone = [](std::uint32_t count, std::uint32_t least) {
            return count < least ? std::nullopt : std::optional(count);
        };
        std::size_t column = old.row.gridBefore.value_or(0);
        if (old.row.gridBefore)
            line.row.gridBefore = orNone(widthOf(0, column), 1);
        for (const Node& box : old.children) {
            const std::size_t first = column;
            column += box.cell.gridSpan.value_or(1);
            const std::uint32_t width = widthOf(first, column);
            if (width == 0)
                continue;
            Node copy = box;
            if (i == area.top && box.cell.verticalMerge == VerticalMerge::Continue) {
                // Its content is in the first row that it covers.
                for (std::size_t above = i;
                     copy.cell.verticalMerge == VerticalMerge::Continue && above-- > 0;) {
                    std::size_t at = area.table->children[above].row.gridBefore.value_or(0);
                    for (const Node& each : area.table->children[above].children) {
                        if (at == first)
                            copy = each;
                        at += each.cell.gridSpan.value_or(1);
                    }
                }
            }
            if (width != column - first)
                copy.cell.gridSpan = orNone(width, 2);
            line.children.push_back(copy);
        }
        if (old.row.gridAfter)
            line.row.gridAfter = orNone(widthOf(column, column + *old.row.gridAfter), 1);
        if (!line.children.empty())
            result.children.push_back(line);
    }
    return result;
}

struct Piece {
    Nodes nodes;
    bool openEnd = false;
    bool isText = false;    // of the inside of one paragraph
    bool isAllText = false; // and all that is in it
};

Piece take(Nodes source, Position from, Position to) {
    std::vector<Node> paragraphs;
    each(source, [&paragraphs](const Node& node) {
        if (node.kind == Kind::Paragraph)
            paragraphs.push_back(node);
    });
    Piece result;
    const bool isOne = from.block == to.block;
    if (!isOne && from == Position{paragraphs.front().id, 0} &&
        to == Position{paragraphs.back().id, static_cast<std::uint32_t>(paragraphs.back().units.size())}) {
        result.nodes = source;
        if (result.nodes.back().kind == Kind::Paragraph)
            result.nodes.back().attributes.mark.sectionBreak = nullptr;
    } else {
        const CellsBetween area = cellsBetween(source, from.block, to.block);
        result.nodes = area.cells.empty() ? Taking{from, to}.take(source) : Nodes{cut(area)};
    }
    result.openEnd = result.nodes.back().id == to.block;
    if (result.nodes.size() > 1 && result.openEnd && result.nodes.back().units.empty()) {
        result.nodes.pop_back();
        result.openEnd = false;
    }
    result.isText = result.openEnd && result.nodes.size() == 1;
    result.isAllText =
        result.isText && from.offset == 0 && std::ranges::any_of(paragraphs, [to](const Node& node) {
            return node.id == to.block && node.units.size() == to.offset;
        });
    return result;
}

// Whether a paragraph or container holds anything but itself; for what another document cannot take.
// Where an opaque block was between two tables, an empty paragraph is.
Nodes withoutOpaque(const Nodes& nodes) {
    Nodes flat; // without Wrappers
    const auto add = [&flat](const auto& self, const Nodes& list) -> void {
        for (const Node& node : list) {
            if (node.kind == Kind::Wrapper)
                self(self, node.children);
            else
                flat.push_back(node);
        }
    };
    add(add, nodes);
    Nodes result;
    bool isOpaque = false; // the last one
    for (Node& node : flat) {
        if (node.kind == Kind::Opaque) {
            isOpaque = true;
            continue;
        }
        if (isOpaque && node.kind == Kind::Table && !result.empty() && result.back().kind == Kind::Table)
            result.push_back({Kind::Paragraph, {node.id.value + 500'000}});
        isOpaque = false;
        node.children = withoutOpaque(node.children);
        result.push_back(std::move(node));
    }
    return result;
}

// As it arrives: no tracked changes, only whole fields and only in the same document, and links and IDs of
// its own.
void renew(Piece& piece, const Nodes& source, bool isSame) {
    const Pairs whole = pairsOf(source);
    const Pairs left = pairsOf(piece.nodes);
    if (!isSame)
        piece.nodes = withoutOpaque(piece.nodes);
    std::map<Ref<Link>, Ref<Link>> links;
    each(piece.nodes, [&](Node& node) {
        node.id.value += 1'000'000;
        node.attributes.mark.marks = nullptr;
        std::erase_if(node.units, [&](const Unit& unit) {
            const auto pair = pairOf(unit);
            return pair && *pair != PairId{} && (!isSame || left.at(*pair) != whole.at(*pair));
        });
        for (Unit& unit : node.units) {
            unit.attributes.marks = nullptr;
            if (Ref<Link>& link = unit.attributes.link) {
                Ref<Link>& copy = links[link];
                if (!copy)
                    copy = ref(*link);
                link = copy;
            }
            if (const auto pair = pairOf(unit); pair && *pair != PairId{}) {
                OpaqueInline marker = *std::get<Ref<OpaqueInline>>(unit.object);
                marker.pair.value += 1'000'000;
                unit.object = ref(marker);
            }
        }
    });
}

// --- The model of pasting

Unit separator(char16_t character, const Node& after) {
    Unit result;
    result.character = character;
    result.attributes.props = after.attributes.mark.props;
    return result;
}

// Everything in one line: a separator after each paragraph, which the end of its cell or row replaces.
void flatten(const Nodes& nodes, Units& to, std::optional<Unit>& waiting) {
    for (const Node& node : nodes) {
        if (node.kind == Kind::Paragraph) {
            if (waiting)
                to.push_back(*waiting);
            to.insert(to.end(), node.units.begin(), node.units.end());
            waiting = separator(u'\n', node);
        }
        flatten(node.children, to, waiting);
        if (waiting && node.kind == Kind::Cell)
            waiting->character = u'\t';
        if (waiting && node.kind == Kind::Row)
            waiting->character = u'\n';
    }
}

// Joins the paragraph at the index with the next one, as after a deletion.
void joinNext(Nodes& list, std::size_t index) {
    const Node second = list[index + 1];
    Node& first = list[index];
    if (first.units.empty())
        first.attributes = second.attributes;
    first.attributes.mark = second.attributes.mark;
    first.units.insert(first.units.end(), second.units.begin(), second.units.end());
    list.erase(list.begin() + signedOf(index + 1));
}

// Whether a section may end in this list, for something that is not the last in it.
bool mayEndSection(const Nodes& body, BlockId paragraph) {
    bool result = true;
    each(body, [&](const Node& node) {
        if (node.kind != Kind::Wrapper && node.id != paragraph && holds(node, paragraph))
            result = false;
    });
    return result;
}

void put(Nodes& body, Position at, Piece piece, bool asLine, bool isBody) {
    if (asLine) {
        Node line = Node{};
        std::optional<Unit> waiting;
        flatten(piece.nodes, line.units, waiting);
        if (!piece.openEnd && waiting)
            line.units.push_back(*waiting);
        piece = {{line}, true, true, false};
    }
    if (!isBody || !mayEndSection(body, at.block))
        each(piece.nodes, [](Node& node) { node.attributes.mark.sectionBreak = nullptr; });
    findIn(
        body, true, [at](const Node& node) { return node.id == at.block; },
        [&](Nodes& list, std::size_t i) {
            Units& units = list[i].units;
            const auto middle = units.begin() + at.offset;
            if (piece.isText) {
                // Here no paragraph names the default style.
                if (piece.isAllText && units.empty() && *list[i].attributes.props == ParagraphProps{}) {
                    const ParagraphMark mark = list[i].attributes.mark;
                    list[i].attributes = piece.nodes.front().attributes;
                    list[i].attributes.mark = mark;
                }
                const Units& added = piece.nodes.front().units;
                units.insert(middle, added.begin(), added.end());
                return;
            }
            Node rest = list[i];
            rest.id.value += 2'000'000;
            rest.units.assign(middle, units.end());
            units.erase(middle, units.end());
            list[i].attributes.mark.marks = nullptr;
            list[i].attributes.mark.sectionBreak = nullptr;
            list.insert(list.begin() + signedOf(i + 1), rest);
            list.insert(list.begin() + signedOf(i + 1), piece.nodes.begin(), piece.nodes.end());
            if (piece.openEnd)
                joinNext(list, i + piece.nodes.size());
            if (piece.nodes.front().kind == Kind::Paragraph) {
                joinNext(list, i);              // it goes on
            } else if (list[i].units.empty()) { // nothing is before the caret, so nothing stays there
                const Node before = list[i];
                list.erase(list.begin() + signedOf(i));
                if (!isValid(body))
                    list.insert(list.begin() + signedOf(i), before);
            }
        });
}

// --- Comparing

// The document without anchors, with field pairs numbered as they come, and with the new lists as the ones
// that they are copies of: 1 has numbers and 2 has bullets.
Document normalised(const Document& document) {
    Document result = withoutAnchors(document);
    std::map<PairId, std::uint64_t> pairs;
    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& story : document.stories->all()) {
        Story copy = *story;
        copy.blocks = withLists(copy.blocks, {}, [&](BlockList list, BlockId /*parent*/) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const auto* held = std::get_if<Ref<Paragraph>>(&list.at(i));
                if (!held)
                    continue;
                Paragraph paragraph = **held;
                if (paragraph.props->numbering && paragraph.props->numbering->value > 2) {
                    ParagraphProps props = *paragraph.props;
                    const NumberingInstance* found = document.numbering->findInstance(*props.numbering);
                    REQUIRE(found);
                    const auto& level = document.numbering->findAbstract(found->abstractId)->levels.at(0);
                    props.numbering = NumId{level.format == NumberFormat::Bullet ? 2U : 1U};
                    paragraph.props = ref(props);
                }
                for (InlineObject& object : paragraph.objects) {
                    const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object);
                    if (!opaque || (*opaque)->role == MarkerRole::None)
                        continue;
                    OpaqueInline marker = **opaque;
                    marker.pair = {pairs.try_emplace(marker.pair, pairs.size() + 1).first->second};
                    object = ref(marker);
                }
                list = list.replace(i, ref(std::move(paragraph)));
            }
            return list;
        });
        stories.push_back(ref(std::move(copy)));
    }
    result.stories = ref(StoryMap(std::move(stories)));
    result.numbering = emptyOf<Numbering>();
    result.comments = emptyOf<CommentTable>();
    return result;
}

// The end of the last paragraph that has text, or that has none.
std::optional<Position> endOf(const Nodes& nodes, bool isEmpty) {
    std::optional<Position> result;
    each(nodes, [&](const Node& node) {
        if (node.kind == Kind::Paragraph && node.units.empty() == isEmpty)
            result = Position{node.id, static_cast<std::uint32_t>(node.units.size())};
    });
    return result;
}

// Puts a content control around all text of the first paragraph where one can be.
std::optional<Anchor> addControl(Document& document, const BlockList& blocks) {
    std::optional<Anchor> result;
    eachNode(blocks, [&]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
            const auto length = static_cast<std::uint32_t>(node->text.size());
            const Anchor added{{5000}, AnchorKind::InlineWrapper, {node->id, 0}, {node->id, length}};
            const AnchorRecord record{added, ref(AnchorPayload{{}, emptyOf<OpaqueXml>(), {}})};
            if (!result && length > 2 && applyStep(document, SetAnchor{added.id, record}))
                result = added;
        }
    });
    return result;
}

// An anchor as what it is around: its kind, its name, and the letters in it. A hidden bookmark may get
// another name.
using Range = std::tuple<AnchorKind, std::u16string, std::u16string>;

std::optional<Range> rangeOf(const AnchorRecord& record, const Placed& story) {
    const auto& [id, kind, start, end] = record.anchor;
    if (!story.starts.contains(start.block))
        return {};
    std::u16string inside;
    for (std::size_t i = story.indexOf(start); i < story.indexOf(end); ++i)
        if (story.units[i].first > 0x3000 && story.units[i].first != objectCharacter)
            inside += story.units[i].first;
    const std::u16string& name = record.payload->name;
    return Range{kind, name.starts_with(u'_') ? u"_" : name, inside};
}

// --- Cells over cells: not in the model, which has no rows and columns to add

// The table of a slice that fills cells one by one there.
Ref<Table> cellsFor(const Slice& slice, const Document& target, const Selection& selection) {
    if (slice.isEmpty() || !touchedArea(target, selection))
        return nullptr;
    const BlockList& body = slice.content.stories->body()->blocks;
    const auto* table = body.size() == 1 ? std::get_if<Ref<Table>>(&body.at(0)) : nullptr;
    std::size_t shown = 0;
    if (table)
        for (const Ref<Row>& row : (*table)->rows)
            shown += static_cast<std::size_t>(
                std::ranges::count_if(row->cells, [](const Ref<Cell>& cell) { return !continues(*cell); }));
    return shown > 1 ? *table : nullptr;
}

// The letters of the cells that show, by their place, counted from a row and a column on.
using CellTexts = std::map<std::tuple<std::size_t, std::uint64_t, std::uint64_t>, std::u16string>;
CellTexts textsOf(const Table& table, std::size_t firstRow = 0, std::uint64_t firstColumn = 0) {
    CellTexts result;
    for (std::size_t i = 0; i < table.rows.size(); ++i) {
        const std::vector<Place> places = placesOf(*table.rows[i]);
        for (std::size_t j = 0; j < places.size(); ++j) {
            const Cell& cell = *table.rows[i]->cells[j];
            if (continues(cell))
                continue;
            std::u16string& text = result[{i + firstRow, places[j].column + firstColumn, places[j].span}];
            for (const auto& [unit, look] : placed(cell.children).units)
                if (unit > 0x3000 && unit != objectCharacter)
                    text += unit;
        }
    }
    return result;
}

// Every copied cell is in its place, and no other cell is another one now.
void requireFilled(const Table& source, const TableArea& area, const Document& after) {
    const std::optional<BlockPath> path = findNode(after, area.table->id);
    const Ref<Table> table = path ? std::get<Ref<Table>>(path->levels.front().node) : nullptr;
    REQUIRE(table);
    const CellTexts now = textsOf(*table);
    CellTexts wanted = textsOf(*area.table);
    for (const auto& [place, text] : textsOf(source, area.firstRow, area.firstColumn))
        wanted[place] = text;
    for (const auto& [place, text] : now)
        REQUIRE((wanted.contains(place) || text.empty())); // else in a new row or column
    for (const auto& [place, text] : wanted) {
        REQUIRE(now.contains(place));
        REQUIRE(now.at(place) == text);
    }
}

} // namespace

TEST_CASE("copying any range and pasting it anywhere does what a plain model does") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::map<std::string, int> seen;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 400; ++seed) {
        Random random(seed);
        const Nodes targetNodes = random.body();
        Document target = random.document(targetNodes, seed);
        const std::optional<Anchor> control =
            seed % 5 == 0 ? addControl(target, blocksOf(target, random.kind)) : std::nullopt;
        const bool isSame = seed % 2 == 0;
        Random other(seed + 1'000'000);
        const Nodes sourceNodes = isSame ? targetNodes : other.body();
        const Document source = isSame ? target : other.document(sourceNodes, seed + 1);
        Random& chooser = isSame ? random : other;
        const auto ordered = [](const Nodes& nodes, Position a, Position b) {
            std::map<BlockId, std::size_t> order;
            each(nodes, [&order](const Node& node) { order.emplace(node.id, order.size()); });
            const bool isReversed =
                std::pair(order.at(b.block), b.offset) < std::pair(order.at(a.block), a.offset);
            return isReversed ? std::pair(b, a) : std::pair(a, b);
        };
        // Now and then all text of a paragraph into an empty one, which chance hardly ever chooses.
        const std::optional<Position> whole = seed % 7 == 0 ? endOf(sourceNodes, false) : std::nullopt;
        const std::optional<Position> empty = whole ? endOf(targetNodes, true) : std::nullopt;
        const auto [from, to] = whole ? std::pair(Position{whole->block, 0}, *whole)
                                      : ordered(sourceNodes, chooser.place(source), chooser.place(source));
        const Position head =
            control ? Position{control->start.block, control->end.offset / 2 + 1} : random.place(target);
        const Selection selection{empty || random.pick(2) == 0 ? head : random.place(target), head};
        INFO("seed " << seed << ": " << print(source, {from, to}, chooser.kind));
        INFO("into " << print(target, selection, random.kind));
        const Slice slice = copySlice(source, {to, from});
        if (from == to) {
            REQUIRE(slice.isEmpty());
            continue;
        }

        if (const Ref<Table> cells = cellsFor(slice, target, selection)) {
            Editor filled(target);
            REQUIRE(filled.setSelection(selection).ok());
            const Result<Transaction> made = pasteSlice(filled.context(), slice);
            if (!made) {
                REQUIRE(made.error().message.starts_with("the copied cells and the cells here"));
                ++seen["other merges"];
                continue;
            }
            REQUIRE(obeysRule1(target, made.value().steps));
            const Result<void> done = filled.run(made.value());
            INFO((done ? std::string() : done.error().message));
            REQUIRE(done.ok());
            const Document after = filled.document();
            INFO("after:    " << print(after, filled.selection(), random.kind));
            REQUIRE(validate(after).empty());
            requireFilled(*cells, *touchedArea(target, selection), after);
            ++seen["cells"];
            REQUIRE(filled.undo());
            REQUIRE(filled.document() == target);
            REQUIRE(filled.redo());
            REQUIRE(filled.document() == after);
            continue;
        }

        // What the deletion leaves, by the model that commands_random_test.cpp checks.
        const auto [start, end] = ordered(targetNodes, selection.anchor, selection.head);
        Nodes expected = targetNodes;
        const Position caret = start == end ? start : removeRange(expected, start, end);
        Editor cleared(target);
        REQUIRE(cleared.setSelection(selection).ok());
        if (start != end)
            REQUIRE(cleared.run(deleteSelection(cleared.context(), DeleteUnit::GraphemeAfter)).ok());

        const auto isInControl = [](const Document& document, Position first, Position last) {
            return std::ranges::any_of(document.anchors->anchors(), [&](const Anchor& anchor) {
                const auto low = anchor.start.offset;
                const auto high = anchor.end.offset;
                return anchor.kind == AnchorKind::InlineWrapper && anchor.start.block == first.block &&
                       (first == last ? low < first.offset && last.offset < high
                                      : low <= first.offset && last.offset <= high);
            });
        };
        const bool asLine =
            start.block == end.block
                ? isInControl(target, start, end)
                : isInControl(cleared.document(), cleared.selection().head, cleared.selection().head);
        Piece piece = take(sourceNodes, from, to);
        renew(piece, sourceNodes, isSame);
        const bool isNothing = std::ranges::all_of(
            piece.nodes, [](const Node& node) { return node.kind == Kind::Paragraph && node.units.empty(); });
        const std::size_t before = placed(toBlocks(expected)).indexOf(caret);
        put(expected, caret, piece, asLine, random.kind == StoryKind::Body);

        Editor editor(target);
        REQUIRE(editor.setSelection(selection).ok());
        const Result<Transaction> transaction = pasteSlice(editor.context(), slice);
        INFO((transaction ? std::string() : transaction.error().message));
        REQUIRE(transaction.ok());
        if (transaction.value().steps.empty()) {
            REQUIRE(isNothing);
            ++seen["nothing"];
            continue;
        }
        REQUIRE(obeysRule1(target, transaction.value().steps));
        const Result<void> done = editor.run(transaction.value());
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        const Document after = editor.document();
        REQUIRE(validate(after).empty());

        const StoryId storyId{random.kind == StoryKind::Body ? 1U : 3U};
        const Document wanted = withStory(target, {storyId, random.kind, toBlocks(expected), {}});
        INFO("after:    " << print(after, editor.selection(), random.kind));
        INFO("expected: " << print(wanted, {}, random.kind));
        Document comparable = normalised(after);
        for (const Ref<Story>& story : after.stories->all()) // those of pasted comments
            if (!target.stories->find(story->id))
                REQUIRE(applyStep(comparable, SetPart{RemoveStory{story->id}}).ok());
        REQUIRE(equalIgnoringBlockIds(comparable, normalised(wanted)));

        // The caret is behind all units that came.
        const Placed now = placed(blocksOf(after, random.kind));
        const std::size_t rest = placed(blocksOf(cleared.document(), random.kind)).units.size() - before;
        REQUIRE(editor.selection().anchor == editor.selection().head);
        REQUIRE(now.units.size() - now.indexOf(editor.selection().head) == rest);

        // New anchors: those of which both ends were copied, around the same letters.
        const Placed old = placed(blocksOf(source, chooser.kind));
        const std::set<BlockId> copied = paragraphsInCells(sourceNodes, from, to);
        std::multiset<Range> wantedRanges;
        std::multiset<Range> ranges;
        std::set<std::u16string> names;
        for (std::size_t i = 0; i < cleared.document().anchors->size(); ++i)
            if (cleared.document().anchors->anchors()[i].kind == AnchorKind::Bookmark)
                names.insert(foldedName(cleared.document().anchors->payload(i)->name));
        for (std::size_t i = 0; i < source.anchors->size(); ++i) {
            const AnchorRecord record = source.anchors->at(i);
            std::optional<Range> range = rangeOf(record, old);
            if (!range)
                continue;
            const bool isCopied =
                copied.empty()
                    ? ordered(sourceNodes, from, record.anchor.start).first == from &&
                          ordered(sourceNodes, record.anchor.end, to).second == to
                    : copied.contains(record.anchor.start.block) && copied.contains(record.anchor.end.block);
            if (!isCopied)
                continue;
            const auto kind = record.anchor.kind;
            if (!isSame && (kind == AnchorKind::InlineWrapper || kind == AnchorKind::OpaqueRange))
                continue;
            if (chooser.kind == StoryKind::Comment && kind == AnchorKind::CommentRange)
                continue; // the only comment is on its own text, which is copied as a body
            if (kind == AnchorKind::CommentRange && random.kind != StoryKind::Body &&
                random.kind != StoryKind::Footnote)
                continue; // SPEC 6.2
            if (kind == AnchorKind::Bookmark && !record.payload->name.starts_with(u'_') &&
                names.contains(foldedName(record.payload->name)))
                continue;
            wantedRanges.insert(*std::move(range));
        }
        for (std::size_t i = 0; i < after.anchors->size(); ++i)
            if (!target.anchors->find(after.anchors->anchors()[i].id))
                if (const auto range = rangeOf(after.anchors->at(i), now))
                    ranges.insert(*range);
        // One around something that did not come, or with the same name as another, need not be there.
        REQUIRE(std::ranges::includes(wantedRanges, ranges));
        for (const Range& range : wantedRanges) {
            const auto& [kind, name, inside] = range;
            const bool isNamedTwice =
                std::ranges::count_if(wantedRanges, [&](const Range& twin) {
                    return !name.empty() && name != u"_" && equalIgnoringCase(std::get<1>(twin), name);
                }) > 1;
            INFO("anchor of kind " << static_cast<int>(kind) << " around " << inside.size() << " letters");
            REQUIRE((ranges.contains(range) || inside.empty() || isNamedTwice));
            seen["anchor"] += ranges.contains(range) && !inside.empty() ? 1 : 0;
        }

        // What is outside the selection is the very same, but for fields that lost a marker.
        const Paragraphs paragraphs = paragraphsOf(after);
        std::map<BlockId, std::size_t> order;
        each(targetNodes, [&order](const Node& node) { order.emplace(node.id, order.size()); });
        const Paragraphs left = paragraphsOf(cleared.document());
        const std::set<BlockId> inCells = paragraphsInCells(targetNodes, start, end);
        for (const auto& [id, paragraph] : paragraphsOf(target)) {
            const auto found = order.find(id);
            const bool isOutside =
                found == order.end() || (inCells.empty() ? found->second < order.at(start.block) ||
                                                               found->second > order.at(end.block)
                                                         : !inCells.contains(id));
            if (isOutside && left.at(id) == paragraph)
                REQUIRE(paragraphs.at(id) == paragraph);
        }

        const Paragraph& at = *paragraphsOf(cleared.document()).at(cleared.selection().head.block);
        if (piece.isAllText && !asLine && at.text.empty())
            ++seen[*at.props == ParagraphProps{} ? "brought" : "kept"];
        ++seen[asLine ? "line" : piece.nodes.size() > 1 ? "blocks" : "text"];
        seen["table"] += std::ranges::count(piece.nodes, Kind::Table, &Node::kind) > 0 ? 1 : 0;
        REQUIRE(editor.undo());
        REQUIRE(editor.document() == target);
        REQUIRE(editor.selection() == selection);
        REQUIRE(editor.redo());
        REQUIRE(editor.document() == after);
    }
    CHECK(seen["line"] > 12);
    CHECK(seen["blocks"] > 100);
    CHECK(seen["text"] > 25);
    CHECK(seen["table"] > 40);
    CHECK(seen["anchor"] > 25);
    CHECK(seen["brought"] > 2);
    CHECK(seen["kept"] > 5);
    CHECK(seen["cells"] > 10);
    CHECK(seen["other merges"] > 2);
}

TEST_CASE("many pastes one after the other can all be undone") {
    constexpr std::uint32_t firstSeed = 20261222;
    std::size_t pastes = 0;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 8; ++seed) {
        INFO("seed " << seed);
        Random random(seed);
        const Document start = random.document(random.body(), seed);
        Editor editor(start);
        std::vector<Document> versions{start};
        for (int i = 0; i < 12; ++i) {
            const Slice slice = copySlice(editor.document(),
                                          {random.place(editor.document()), random.place(editor.document())});
            const Position head = random.place(editor.document());
            REQUIRE(editor.setSelection({random.pick(2) == 0 ? head : random.place(editor.document()), head})
                        .ok());
            const Result<Transaction> transaction = pasteSlice(editor.context(), slice);
            if (!transaction) { // tables pasted into each other, or cells that do not fit
                const Error& error = transaction.error();
                REQUIRE((error.code == ErrorCode::LimitExceeded ||
                         error.message.starts_with("the copied cells and the cells here")));
                continue;
            }
            const Result<void> done = editor.run(transaction.value());
            INFO((done ? std::string() : done.error().message));
            REQUIRE(done.ok());
            if (!transaction.value().steps.empty())
                versions.push_back(editor.document());
        }
        for (std::size_t i = versions.size() - 1; i-- > 0;) {
            REQUIRE(editor.undo());
            REQUIRE(editor.document() == versions[i]);
        }
        CHECK_FALSE(editor.undo());
        pastes += versions.size() - 1;
    }
    CHECK(pastes > 60);
}

} // namespace de::test::paste_random
