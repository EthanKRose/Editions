#include "core/commands/accept_changes.h"
#include "support/table_notation.h"
#include "support/tracked_edits.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Random edits with tracking on, checked with a plain model that takes marks away again: without all that was
// inserted the document is the old one, and without all that was deleted it is what the same edits give with
// tracking off (SPEC 6.5).

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::revisions_random {

using namespace tracked_edits;
using namespace revision_model;

namespace {

std::vector<NamedCommand> allCommands(char16_t letter, std::uint32_t source) {
    std::vector<NamedCommand> result = commandsWith(letter);
    for (NamedCommand& command : structuralCommands(source))
        result.push_back(std::move(command));
    return result;
}

// Text or a structure, each half of the time.
const NamedCommand& choose(const std::vector<NamedCommand>& commands, Random& random) {
    const auto first = static_cast<std::size_t>(
        std::ranges::find(commands, true, &NamedCommand::isStructural) - commands.begin());
    return random.pick(2) == 0 ? commands[random.pick(first)]
                               : commands[first + random.pick(commands.size() - first)];
}

void checkAllDid(std::map<std::string, int>& edits) {
    for (const NamedCommand& command : allCommands(firstTyped, 0)) {
        INFO(command.name);
        CHECK(edits[command.name] > 1);
    }
}

// Whether a cell lies wholly in each of the touched columns.
bool haveCells(const TableArea& area) {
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

std::vector<BlockId> paragraphsIn(const BlockList& blocks) {
    std::vector<BlockId> result;
    eachNode(blocks, [&result]([[maybe_unused]] const auto& node) {
        if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
            result.push_back(node->id);
    });
    return result;
}

} // namespace

TEST_CASE("tracked edits taken back give the old document") {
    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 60; ++seed) {
        Random random(seed);
        const Document start = random.document(withoutRevisions(random.body()), seed);
        Session session(start, true);
        char16_t letter = firstTyped;
        bool isExact = true; // widths are rounded, and what a paste defines stays
        for (std::uint32_t i = 0; i < 12; ++i) {
            const Document before = session.editor.document();
            const std::vector<NamedCommand> commands = allCommands(letter++, seed * 15 + i);
            const NamedCommand& command = choose(commands, random);
            const Selection at = selectionFor(command, random, before);
            INFO("seed " << seed << ", edit " << i << ", " << command.name << " at "
                         << print(before, at, random.kind));
            edits[command.name] += session.run(command, at) ? 1 : 0;
            isExact = isExact && !command.isStructural;
            const Document& after = session.editor.document();
            INFO("gives " << print(after, session.editor.selection(), random.kind));
            Document old = rejected(after);
            Document wanted = withoutAnchors(start);
            old.numbering = start.numbering; // new lists are not tracked
            if (!isExact) {
                old = comparable(old, start);
                wanted = comparable(start, start);
            }
            INFO("back  " << print(old, {}, random.kind));
            REQUIRE(equalIgnoringBlockIds(old, wanted));
            auto places = anchorPlaces(after, isInserted);
            std::erase_if(places, [&start](const auto& place) { return !start.anchors->find(place.first); });
            for (const auto& [id, place] : anchorPlaces(start, isInserted)) {
                INFO("anchor " << id.value << " from " << place.first << " to " << place.second);
                REQUIRE(places[id] == place);
            }
        }
        INFO("seed " << seed);
        session.replay(start);
    }
    checkAllDid(edits);
}

TEST_CASE("one tracked edit accepted is the edit without tracking") {
    std::map<std::string, int> edits;
    std::size_t compared = 0; // edits of tables and pastes, with their anchors
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 500; ++seed) {
        Random random(seed);
        const Document start = random.document(withoutRevisions(random.body()), seed);
        const std::vector<NamedCommand> commands = allCommands(firstTyped, seed);
        const NamedCommand& command = choose(commands, random);
        const Selection at = selectionFor(command, random, start);
        INFO("seed " << seed << ", " << command.name << " at " << print(start, at, random.kind));
        Session plain(start, false);
        plain.run(command, at);
        // Containers cannot be marked, so they stay when tracking is on.
        if (!command.isForTables && loseUntrackable(start, plain.editor.document()))
            continue;
        // Nothing can say that a column goes if there is no cell to mark in it.
        if (command.name == "no columns")
            if (const std::optional<TableArea> area = touchedArea(start, at); area && !haveCells(*area))
                continue;
        Session tracked(start, true);
        edits[command.name] += tracked.run(command, at) ? 1 : 0;
        Document wanted = plain.editor.document();
        Document now = tracked.editor.document();
        INFO("gives    " << print(now, tracked.editor.selection(), random.kind));
        if (command.isStructural) {
            // The model leaves anchors out. Only a replacement may move them (SPEC 6.5).
            if (at.anchor == at.head || !command.replaces) {
                Document whole = now;
                acceptChanges(whole);
                REQUIRE(anchorPlaces(whole, isDeleted) == anchorPlaces(wanted, isDeleted));
                ++compared;
            }
            now = comparable(accepted(now), start);
            wanted = comparable(wanted, start);
        } else {
            acceptChanges(now);
        }
        INFO("accepted " << print(now, {}, random.kind));
        INFO("wanted   " << print(wanted, plain.editor.selection(), random.kind));
        // New text is behind the old one's anchors. And where an anchor goes with paragraphs that go is for
        // accepting to decide.
        if (at.anchor != at.head && (command.replaces || at.anchor.block != at.head.block)) {
            now = withoutAnchors(now);
            wanted = withoutAnchors(wanted);
        }
        REQUIRE(equalIgnoringBlockIds(now, wanted));
    }
    CHECK(compared > 100);
    checkAllDid(edits);
}

TEST_CASE("many tracked edits of a table accepted are the same edits without tracking") {
    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 80; ++seed) {
        Random random(seed);
        // Without merges: how far one goes on below a deleted row is decided when that is accepted.
        constexpr std::array<std::u16string_view, 4> starts{u"@a b / c d", u"@a b c / d- e / f g-",
                                                            u"@a- b / . c d / e f .", u"@a b c d"};
        const std::u16string_view chosen = starts.at(random.pick(starts.size()));
        const bool hasSpans = chosen.find(u'-') != std::u16string_view::npos;
        const tables::Case start = tables::parse(chosen);
        Session tracked(start.document, true);
        Session plain(start.document, false);
        const auto tableIn = [](const Session& session) {
            Ref<Table> result;
            eachNode(body(session.editor.document()), [&result]([[maybe_unused]] const auto& node) {
                if constexpr (std::is_same_v<decltype(node), const Ref<Table>&>)
                    result = node;
            });
            return result;
        };
        bool isCut = false; // columns were deleted
        for (int i = 0; i < 10; ++i) {
            const Ref<Table> table = tableIn(plain);
            const Ref<Table> both = tableIn(tracked);
            const Ref<Table> left = both ? Model(Resolution::Accept).structure(*both) : nullptr;
            REQUIRE((table == nullptr) == (left == nullptr));
            if (!table)
                break;
            // The same cell in both, by its place among those that are left.
            const auto pick = [&] {
                const std::size_t row = random.pick(table->rows.size());
                const std::size_t cell = random.pick(table->rows[row]->cells.size());
                const auto startIn = [&](const Table& in) {
                    return Position{paragraphsIn(in.rows.at(row)->cells.at(cell)->children).front(), 0};
                };
                return std::pair(startIn(*table), startIn(*left));
            };
            const std::vector<NamedCommand> commands = structuralCommands(0);
            const NamedCommand& command = commands[random.pick(6)];
            // A cell that reaches over the edge of a deleted column gets wider, but without that column it
            // ends there.
            const bool isDeletion = command.name.starts_with("no ");
            if (isCut && hasSpans && command.name.starts_with("column"))
                continue;
            isCut = isCut || command.name == "no columns";
            const auto head = pick();
            // More new rows would come from deleted ones between the ends.
            const auto anchor = isDeletion && random.pick(2) == 0 ? pick() : head;
            INFO("seed " << seed << ", edit " << i << ", " << command.name);
            INFO("at      " << print(plain.editor.document(), {anchor.first, head.first}));
            INFO("tracked " << print(tracked.editor.document(), {anchor.second, head.second}));
            plain.run(command, {anchor.first, head.first});
            edits[command.name] += tracked.run(command, {anchor.second, head.second}) ? 1 : 0;
            INFO("gives   " << print(tracked.editor.document(), tracked.editor.selection()));
            INFO("wanted  " << print(plain.editor.document(), plain.editor.selection()));
            REQUIRE(equalIgnoringBlockIds(comparable(accepted(tracked.editor.document()), start.document),
                                          comparable(plain.editor.document(), start.document)));
            REQUIRE(equalIgnoringBlockIds(comparable(rejected(tracked.editor.document()), start.document),
                                          comparable(start.document, start.document)));
        }
        INFO("seed " << seed);
        tracked.replay(start.document);
    }
    for (const auto& [name, count] : edits) {
        INFO(name);
        CHECK(count > 5);
    }
}

TEST_CASE("two authors never lose each other's text, but in rows of the one who deletes them") {
    constexpr std::array<std::u16string_view, 2> authors{u"Ann", u"Bo"};
    std::size_t kept = 0; // text of the other one that was deleted
    std::size_t lost = 0; // that was in such rows
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 40; ++seed) {
        Random random(seed);
        const Document start = random.document(random.body(), seed); // some of it inserted by Ann
        Session session(start, true);
        char16_t letter = firstTyped;
        for (std::uint32_t i = 0; i < 16; ++i) {
            const std::u16string_view author = authors.at(random.pick(authors.size()));
            session.editor.setAuthor(author);
            const Document before = session.editor.document();
            const std::vector<NamedCommand> commands = allCommands(letter++, seed * 16 + i);
            const NamedCommand& command = choose(commands, random);
            const Selection at = selectionFor(command, random, before);
            INFO("seed " << seed << ", edit " << i << ", " << (author == u"Bo" ? "Bo: " : "Ann: ")
                         << command.name << " at " << print(before, at, random.kind));
            session.run(command, at);
            const Document& after = session.editor.document();
            INFO("gives " << print(after, session.editor.selection(), random.kind));

            struct Found {
                Unit unit;
                BlockId block;
            };
            const auto unitsIn = [](const Document& document) {
                std::map<Letter, Found> result;
                for (const auto& [id, paragraph] : paragraphsOf(document))
                    for (const Unit& unit : unitsOf(paragraph->text, paragraph->runs, paragraph->objects))
                        result.emplace(Letter(unit.character, identityOf(unit)), Found{unit, id});
                return result;
            };
            const auto old = unitsIn(before);
            const auto now = unitsIn(after);
            // Rows of this author go for real with all in them (SPEC 6.4), and so do the other markers of a
            // field that loses one there.
            const std::set<BlockId> own = paragraphsInRows(before, [author](const Ref<RevisionMarks>& marks) {
                return isInserted(marks) && notation::insertionOf(marks)->author == author;
            });
            std::set<PairId> cut;
            for (const auto& [key, place] : old)
                if (const std::optional<PairId> pair = pairOf(place.unit); pair && own.contains(place.block))
                    cut.insert(*pair);
            for (const auto& [key, place] : old) {
                const Ref<RevisionMarks>& marks = place.unit.attributes.marks;
                if (key.first == u'\n' ||
                    (isInserted(marks) && notation::insertionOf(marks)->author == author))
                    continue;
                const auto found = now.find(key);
                const std::optional<PairId> pair = pairOf(place.unit);
                if (found == now.end() && (own.contains(place.block) || (pair && cut.contains(*pair)))) {
                    ++lost;
                    continue;
                }
                INFO("letter " << static_cast<int>(key.first));
                REQUIRE(found != now.end());
                const Ref<RevisionMarks>& left = found->second.unit.attributes.marks;
                REQUIRE(isInserted(left) == isInserted(marks));
                if (isInserted(marks))
                    REQUIRE(left->inserted == marks->inserted);
                if (isDeleted(marks))
                    REQUIRE(left->deleted == marks->deleted);
                else if (isDeleted(left))
                    kept += isInserted(marks) ? 1U : 0U;
            }
        }
        INFO("seed " << seed);
        session.replay(start);
    }
    CHECK(kept > 5);
    CHECK(lost > 5);
}

} // namespace de::test::revisions_random
