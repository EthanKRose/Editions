#pragma once

#include "core/commands/format.h"
#include "core/commands/list.h"
#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "core/edit/editor.h"
#include "support/commands.h"
#include "support/notation.h"
#include "support/random_documents.h"
#include "support/revision_model.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Random edits with tracking on, for the tests that check them against models.
namespace de::test::tracked_edits {

using namespace random_documents;
using namespace std::chrono_literals;
using revision_model::isDeleted;
using revision_model::isInserted;

inline Nodes withoutRevisions(Nodes nodes) {
    each(nodes, [](Node& node) {
        node.attributes.mark.marks = nullptr;
        for (Unit& unit : node.units)
            unit.attributes.marks = nullptr;
    });
    return nodes;
}

// The paragraphs in rows whose marks pass the test, and with `cells` also those in such cells.
template <class Test>
std::set<BlockId> paragraphsInRows(const Document& document, const Test& test, bool cells = false) {
    std::set<BlockId> result;
    const auto add = [&result](const Cell& cell) {
        eachNode(cell.children, [&result]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                result.insert(node->id);
        });
    };
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Row>&>)
                for (const Ref<Cell>& cell : node->cells)
                    if (test(node->marks) || (cells && test(cell->marks)))
                        add(*cell);
        });
    return result;
}

// How much text and paragraph ends are before each place where an anchor is, without what has marks that pass
// the test.
template <class Test>
std::map<AnchorId, std::pair<std::size_t, std::size_t>> anchorPlaces(const Document& document,
                                                                     const Test& goes) {
    std::map<BlockId, std::vector<std::size_t>> before;
    std::size_t count = 0;
    const std::set<BlockId> isGone = paragraphsInRows(document, goes, true);
    for (const Ref<Story>& story : document.stories->all()) {
        eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
                std::vector<std::size_t>& places = before[node->id];
                const bool isLeft = !isGone.contains(node->id);
                places.push_back(count);
                for (const Unit& unit : unitsOf(node->text, node->runs, node->objects))
                    places.push_back(count += isLeft && !goes(unit.attributes.marks) ? 1U : 0U);
                count += isLeft && !goes(node->mark.marks) ? 1U : 0U;
            }
        });
    }
    std::map<AnchorId, std::pair<std::size_t, std::size_t>> result;
    for (const Anchor& anchor : document.anchors->anchors())
        result.emplace(anchor.id, std::pair(before.at(anchor.start.block).at(anchor.start.offset),
                                            before.at(anchor.end.block).at(anchor.end.offset)));
    return result;
}

// The blocks that tracking cannot delete (SPEC 6.4), and tables without rows.
inline std::set<BlockId> untrackable(const Document& document) {
    std::set<BlockId> result;
    for (const Ref<Story>& story : document.stories->all()) {
        eachNode(story->blocks, [&result](const auto& node) {
            using Held = std::decay_t<decltype(*node)>;
            bool isOne = std::is_same_v<Held, Wrapper> || std::is_same_v<Held, FieldBlock> ||
                         std::is_same_v<Held, OpaqueBlock>;
            if constexpr (std::is_same_v<Held, Table>)
                isOne = node->rows.empty();
            if (isOne)
                result.insert(node->id);
        });
    }
    return result;
}

// Whether an edit without tracking took one of them away.
inline bool loseUntrackable(const Document& before, const Document& after) {
    return !std::ranges::includes(untrackable(after), untrackable(before));
}

// Whether a cell lies wholly in each of the touched columns. Tracking marks cells, so nothing can say that a
// column without one goes.
inline bool haveCells(const TableArea& area) {
    std::set<std::size_t> covered;
    for (const Ref<Row>& row : area.table->rows) {
        std::size_t column = row->props->gridBefore.value_or(0);
        for (const Ref<Cell>& cell : row->cells) {
            const std::size_t end = column + cell->props->gridSpan.value_or(1);
            if (column >= area.firstColumn && end <= area.endColumn)
                for (std::size_t i = column; i < end; ++i)
                    covered.insert(i);
            column = end;
        }
    }
    return covered.size() == area.endColumn - area.firstColumn;
}

using Letter = std::pair<char16_t, const void*>; // the object tells object characters apart

inline const void* identityOf(const Unit& unit) {
    if (unit.character != objectCharacter)
        return nullptr;
    return std::visit([](const auto& held) { return static_cast<const void*>(held.get()); }, unit.object);
}

// --- Edits

struct NamedCommand {
    std::string name;
    Command run;
    bool replaces = false; // puts text in the place of a selection

    bool isForParagraphs = false;
    bool isStructural = false; // changes tables, or puts in blocks
    bool isForTables = false;  // works on touchedArea()

    bool deletes() const { return replaces || name.starts_with("backspace") || name.starts_with("delete"); }
};

// The letter is new, so that none can go or move unseen.
inline std::vector<NamedCommand> commandsWith(char16_t letter) {
    const auto text = [letter](const EditContext& c) { return insertText(c, std::u16string(1, letter)); };
    return {
        {"type", text, true},
        {"type again", text, true},
        {"backspace", [](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeBefore); }},
        {"delete", [](const EditContext& c) { return deleteSelection(c, DeleteUnit::GraphemeAfter); }},
        {"delete the word before",
         [](const EditContext& c) { return deleteSelection(c, DeleteUnit::WordBefore); }},
        {"delete the word after",
         [](const EditContext& c) { return deleteSelection(c, DeleteUnit::WordAfter); }},
        {"enter", splitParagraph, true},
        {"bold",
         [](const EditContext& c) { return applyRunProps(c, RunPropsPatch().set(&RunProps::bold, true)); }},
        {"not bold",
         [](const EditContext& c) { return applyRunProps(c, RunPropsPatch().clear(&RunProps::bold)); }},
        {"center",
         [](const EditContext& c) {
             return applyParagraphProps(
                 c, ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::Center));
         },
         false, true},
        {"no alignment or space",
         [](const EditContext& c) {
             return applyParagraphProps(
                 c,
                 ParagraphPropsPatch().clear(&ParagraphProps::alignment).clear(&ParagraphProps::spaceBefore));
         },
         false, true},
        {"list of the style",
         [](const EditContext& c) {
             return applyParagraphProps(c, ParagraphPropsPatch().clear(&ParagraphProps::numbering));
         },
         false, true},
        {"heading", [](const EditContext& c) { return applyStyle(c, "Heading").value(); }, false, true},
        {"normal", [](const EditContext& c) { return applyStyle(c, "Normal").value(); }, false, true},
        {"strong", [](const EditContext& c) { return applyStyle(c, "Strong").value(); }},
        {"no list", [](const EditContext& c) { return setList(c, NumId{}).value(); }, false, true},
        {"numbers", [](const EditContext& c) { return startList(c, ListKind::Numbered); }, false, true},
        {"deeper", [](const EditContext& c) { return changeListLevel(c, 1); }, false, true}};
}

// --- Edits of tables, and pasting

// The slice as it is pasted with tracking on: without containers and blocks that cannot be marked.
// Where one stood between two tables, an empty paragraph keeps these apart, unless `inLine`: where all is
// pasted as one line, there are no tables.
inline BlockList unwrapped(const BlockList& blocks, bool inLine = false);

inline void addUnwrapped(const BlockList& blocks, std::vector<Block>& result, Ref<Paragraph>& between,
                         bool inLine) {
    const auto leaveOut = [&between](BlockId id) {
        Paragraph empty;
        empty.id = id;
        between = ref(std::move(empty));
    };
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const Block& block = blocks.at(i);
        if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            addUnwrapped((*wrapper)->children, result, between, inLine);
        } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
            addUnwrapped((*field)->children, result, between, inLine);
        } else if (const auto* opaque = std::get_if<Ref<OpaqueBlock>>(&block)) {
            leaveOut((*opaque)->id);
        } else if (const auto* held = std::get_if<Ref<Table>>(&block)) {
            Table table = **held;
            if (table.rows.empty()) {
                leaveOut(table.id);
                continue;
            }
            for (Ref<Row>& row : table.rows) {
                Row line = *row;
                for (Ref<Cell>& each : line.cells) {
                    Cell cell = *each;
                    cell.children = unwrapped(cell.children, inLine);
                    each = ref(std::move(cell));
                }
                row = ref(std::move(line));
            }
            if (between && !inLine && !result.empty() && std::holds_alternative<Ref<Table>>(result.back()))
                result.emplace_back(between);
            between = nullptr;
            result.emplace_back(ref(std::move(table)));
        } else {
            between = nullptr;
            result.push_back(block);
        }
    }
}

inline BlockList unwrapped(const BlockList& blocks, bool inLine) {
    std::vector<Block> result;
    Ref<Paragraph> between;
    addUnwrapped(blocks, result, between, inLine);
    return BlockList(result);
}

inline Slice unwrapped(Slice slice, bool inLine = false) {
    if (slice.isEmpty())
        return slice;
    Story body = *slice.content.stories->body();
    body.blocks = unwrapped(body.blocks, inLine);
    slice.content = withStory(std::move(slice.content), std::move(body));
    return slice;
}

// With one bookmark around any part of the text, and one at a place. A slice keeps only those that were
// copied whole, which random ones hardly ever are.
inline Document withBookmarks(Document document, Random& random, std::uint32_t number) {
    const std::vector<BlockId> order = placed(blocksOf(document, StoryKind::Body)).paragraphs;
    const auto isBefore = [&order](Position a, Position b) {
        return std::pair(std::ranges::find(order, a.block), a.offset) <
               std::pair(std::ranges::find(order, b.block), b.offset);
    };
    for (const std::uint64_t id : {std::uint64_t{901}, std::uint64_t{902}}) {
        Position start = random.place(document);
        Position end = id == 901 ? random.place(document) : start;
        if (isBefore(end, start))
            std::swap(start, end);
        AnchorPayload payload;
        payload.name = u"pasted" + std::u16string(1, static_cast<char16_t>(u'0' + number % 1000)) +
                       (id == 901 ? u"range" : u"place");
        REQUIRE(
            applyStep(document,
                      SetAnchor{{id}, AnchorRecord{{{id}, AnchorKind::Bookmark, start, end}, ref(payload)}})
                .ok());
    }
    return document;
}

// `source` seeds what is pasted; its letters are not in the documents, and others for each `source` that is
// near.
inline std::vector<NamedCommand> structuralCommands(std::uint32_t source) {
    Random random(source, static_cast<char16_t>(0x8000 + 0x200 * (source % 15)));
    random.kind = StoryKind::Body;
    const Document other = random.document(random.body(), source);
    Slice slice = copySlice(other, {random.place(other), random.place(other)});
    if (!slice.isEmpty())
        slice.content = withBookmarks(std::move(slice.content), random, source);
    const auto orNothing = [](Result<Transaction> result) {
        return result ? std::move(result).value() : Transaction{};
    };
    std::vector<NamedCommand> result{
        {"row above", [](const EditContext& c) { return insertRows(c, RowSide::Above); }},
        {"row below", [](const EditContext& c) { return insertRows(c, RowSide::Below); }},
        {"no rows", deleteRows},
        {"column left",
         [orNothing](const EditContext& c) { return orNothing(insertColumns(c, ColumnSide::Left)); }},
        {"column right",
         [orNothing](const EditContext& c) { return orNothing(insertColumns(c, ColumnSide::Right)); }},
        {"no columns", deleteColumns},
        {"new table", [orNothing](const EditContext& c) { return orNothing(insertTable(c, 2, 2)); }, true},
        {"paste",
         [orNothing, slice](const EditContext& c) {
             return orNothing(pasteSlice(c, c.tracking ? slice : unwrapped(slice)));
         },
         true}};
    for (NamedCommand& command : result) {
        command.isStructural = true;
        command.isForTables = !command.replaces;
    }
    return result;
}

// Both ends in the same table, if there is one and the command needs it.
inline Selection selectionFor(const NamedCommand& command, Random& random, const Document& document) {
    std::vector<std::vector<BlockId>> tables;
    if (command.isForTables)
        eachNode(blocksOf(document, random.kind), [&tables]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Table>&>) {
                std::vector<BlockId> paragraphs;
                for (const Ref<Row>& row : node->rows)
                    for (const Ref<Cell>& cell : row->cells)
                        eachNode(cell->children, [&paragraphs]([[maybe_unused]] const auto& inner) {
                            if constexpr (std::is_same_v<decltype(inner), const Ref<Paragraph>&>)
                                paragraphs.push_back(inner->id);
                        });
                if (!paragraphs.empty())
                    tables.push_back(std::move(paragraphs));
            }
        });
    if (tables.empty()) {
        const Position head = random.place(document);
        return {random.pick(3) == 0 ? head : random.place(document), head};
    }
    const std::vector<BlockId>& chosen = tables[random.pick(tables.size())];
    const Position head{chosen[random.pick(chosen.size())], 0};
    return {random.pick(2) == 0 ? head : Position{chosen[random.pick(chosen.size())], 0}, head};
}

inline constexpr char16_t firstTyped = 0x7000; // the documents have letters from 0x4E00 on

// An editor whose clocks go on by itself: often by less than a second, so that typing is merged.
struct Session {
    explicit Session(const Document& document, bool isTracking)
        : editor(
              document, [this] { return std::chrono::steady_clock::time_point(now += 300ms); },
              [this] { return std::chrono::system_clock::time_point(now += 7s); }) {
        editor.setTracking(isTracking);
        editor.setAuthor(u"Ann");
    }

    // Runs the command at the selection. Returns whether it changed the document.
    bool run(const NamedCommand& command, const Selection& at) {
        REQUIRE(editor.setSelection(at).ok());
        const Document before = editor.document();
        const Transaction transaction = command.run(editor.context());
        REQUIRE(obeysRule1(before, transaction.steps));
        const Result<void> done = editor.run(transaction);
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        REQUIRE(validate(editor.document()).empty());
        return !transaction.steps.empty();
    }

    // Undoes everything and does it again.
    void replay(const Document& start) {
        const Document last = editor.document();
        while (editor.undo()) {
        }
        REQUIRE(editor.document() == start);
        while (editor.redo()) {
        }
        REQUIRE(editor.document() == last);
    }

    std::chrono::milliseconds now{0};
    Editor editor;
};

inline constexpr std::uint32_t firstSeed = 20261222;

} // namespace de::test::tracked_edits
