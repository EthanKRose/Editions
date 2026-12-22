#include "core/commands/accept_changes.h"
#include "core/commands/draft.h"
#include "core/commands/format.h"
#include "core/commands/list.h"
#include "core/commands/text.h"
#include "core/edit/block_path.h"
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
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Random edits with tracking on, checked with a plain model that takes marks away again: without all that was
// inserted the document is the old one, and without all that was deleted it is what the same edits give with
// tracking off (SPEC 6.5).

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::revisions_random {

using namespace random_documents;
using namespace std::chrono_literals;

namespace {

bool isInserted(const Ref<RevisionMarks>& marks) { return marks && marks->inserted; }
bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

Nodes withoutRevisions(Nodes nodes) {
    each(nodes, [](Node& node) {
        node.attributes.mark.marks = nullptr;
        for (Unit& unit : node.units)
            unit.attributes.marks = nullptr;
    });
    return nodes;
}

// --- Taking back all changes

// What was tracked, taken back: inserted text goes, old formatting returns, and an inserted paragraph end
// joins the paragraph to the next one.
BlockList rejected(const BlockList& story) {
    return withLists(story, {}, [](const BlockList& list, BlockId /*parent*/) {
        std::vector<Block> result; // from the last to the first
        for (std::size_t i = list.size(); i-- > 0;) {
            if (const auto* table = std::get_if<Ref<Table>>(&list.at(i))) {
                Table copy = **table;
                for (Ref<Row>& each : copy.rows) {
                    Row line = *each;
                    REQUIRE_FALSE(isInserted(line.marks));
                    line.marks = nullptr;
                    each = ref(std::move(line));
                }
                result.emplace_back(ref(std::move(copy)));
                continue;
            }
            const auto* held = std::get_if<Ref<Paragraph>>(&list.at(i));
            if (!held) {
                result.push_back(list.at(i));
                continue;
            }
            Paragraph paragraph = **held;
            Units units;
            for (Unit& unit : unitsOf(paragraph.text, paragraph.runs, paragraph.objects)) {
                const Ref<RevisionMarks> marks = std::exchange(unit.attributes.marks, nullptr);
                if (isInserted(marks))
                    continue;
                if (marks && marks->formatted)
                    unit.attributes.props = marks->formatted->old;
                units.push_back(std::move(unit));
            }
            if (paragraph.propsChange)
                paragraph.props = paragraph.propsChange->old;
            paragraph.propsChange = nullptr;
            const Ref<RevisionMarks> marks = std::exchange(paragraph.mark.marks, nullptr);
            if (marks && marks->formatted)
                paragraph.mark.props = marks->formatted->old;
            if (isInserted(marks)) {
                REQUIRE_FALSE(result.empty());
                const Paragraph next = *std::get<Ref<Paragraph>>(result.back());
                result.pop_back();
                if (units.empty())
                    paragraph.props = next.props;
                paragraph.mark = next.mark;
                for (Unit& unit : unitsOf(next.text, next.runs, next.objects))
                    units.push_back(std::move(unit));
            }
            setContent(paragraph, units);
            result.emplace_back(ref(std::move(paragraph)));
        }
        std::ranges::reverse(result);
        return BlockList(result);
    });
}

Document rejected(Document document) {
    for (const Ref<Story>& old : document.stories->all()) {
        Story story = *old;
        story.blocks = rejected(story.blocks);
        document = withStory(std::move(document), std::move(story));
    }
    return document;
}

// How much that was not inserted, text and paragraph ends, is before each place where an anchor is.
std::map<AnchorId, std::pair<std::size_t, std::size_t>> anchorPlaces(const Document& document) {
    std::map<BlockId, std::vector<std::size_t>> before;
    std::size_t count = 0;
    for (const Ref<Story>& story : document.stories->all()) {
        eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
                std::vector<std::size_t>& places = before[node->id];
                places.push_back(count);
                for (const Unit& unit : unitsOf(node->text, node->runs, node->objects))
                    places.push_back(count += isInserted(unit.attributes.marks) ? 0U : 1U);
                count += isInserted(node->mark.marks) ? 0U : 1U;
            }
        });
    }
    std::map<AnchorId, std::pair<std::size_t, std::size_t>> result;
    for (const Anchor& anchor : document.anchors->anchors())
        result.emplace(anchor.id, std::pair(before.at(anchor.start.block).at(anchor.start.offset),
                                            before.at(anchor.end.block).at(anchor.end.offset)));
    return result;
}

// --- Accepting all changes, for letters and paragraph ends only

using Letter = std::pair<char16_t, const void*>; // the object tells object characters apart
using Letters = std::vector<Letter>;

const void* identityOf(const Unit& unit) {
    if (unit.character != objectCharacter)
        return nullptr;
    return std::visit([](const auto& held) { return static_cast<const void*>(held.get()); }, unit.object);
}

// One paragraph as it is without deleted content, or a sign for the start or end of something else.
struct Item {
    char sign = 'p';
    Letters letters = {};
    std::vector<Position> places = {}; // in the tracked document: before each letter, and at the end
    Position start = {};
    std::size_t joined = 1; // how many paragraphs it was
    bool isWaiting = false; // a deleted paragraph end here has nothing to join with, now or perhaps later

    bool isParagraph() const { return sign == 'p'; }
};
using Items = std::vector<Item>;

// `mustStart`: the list has to start with a paragraph.
Items accepted(const BlockList& list, bool mustStart) {
    Items result;
    const auto prepend = [&result](Items items) {
        result.insert(result.begin(), items.begin(), items.end());
    };
    const auto wrapped = [](char sign, Items items) {
        items.insert(items.begin(), Item{sign});
        items.push_back(Item{')'});
        return items;
    };
    const auto isStart = [](const Items& items) {
        const auto first = std::ranges::find_if(items, [](const Item& item) { return item.sign != 'W'; });
        return first != items.end() && (first->isParagraph() || first->sign == 'F');
    };
    for (std::size_t i = list.size(); i-- > 0;) {
        const Block& block = list.at(i);
        if (const auto* held = std::get_if<Ref<Paragraph>>(&block)) {
            const Paragraph& paragraph = **held;
            Item item;
            item.start = {paragraph.id, 0};
            std::uint32_t offset = 0;
            for (const Unit& unit : unitsOf(paragraph.text, paragraph.runs, paragraph.objects)) {
                if (!isDeleted(unit.attributes.marks)) {
                    item.letters.emplace_back(unit.character, identityOf(unit));
                    item.places.push_back({paragraph.id, offset});
                }
                ++offset;
            }
            item.places.push_back({paragraph.id, offset});
            if (!isDeleted(paragraph.mark.marks) || result.empty()) {
                prepend({item});
            } else if (result.front().isParagraph()) {
                Item& next = result.front();
                item.places.pop_back();
                next.letters.insert(next.letters.begin(), item.letters.begin(), item.letters.end());
                next.places.insert(next.places.begin(), item.places.begin(), item.places.end());
                next.start = item.start;
                next.joined += 1;
            } else if (!item.letters.empty() || (mustStart && i == 0 && !isStart(result))) {
                item.isWaiting = true;
                prepend({item});
            } else if (mustStart && i == 0) {
                result.front().isWaiting = true; // if the paragraph at its start is deleted, this one stays
            }
        } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            Items items;
            bool isAnyLeft = (*table)->rows.empty();
            for (const Ref<Row>& line : (*table)->rows) {
                if (isDeleted(line->marks))
                    continue;
                isAnyLeft = true;
                items.push_back({'r'});
                for (const Ref<Cell>& cell : line->cells)
                    for (Item& item : wrapped('c', accepted(cell->children, false)))
                        items.push_back(std::move(item));
            }
            if (isAnyLeft)
                prepend(wrapped('T', std::move(items)));
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            prepend(wrapped('W', accepted((*wrapper)->children, mustStart && i == 0)));
        } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
            prepend(wrapped('F', accepted((*field)->children, true)));
        } else {
            prepend({{'O'}});
        }
    }
    return result;
}

BlockId firstOf(const Document& document, StoryKind kind) {
    return placed(blocksOf(document, kind)).paragraphs.front();
}

bool areSame(const Items& a, const Items& b) {
    return std::ranges::equal(a, b, [](const Item& one, const Item& two) {
        return one.sign == two.sign && one.letters == two.letters;
    });
}

// Whether all text of the paragraph on one side of the place is field markers. They may go with their
// partners, after the paragraph's end, when tracking is off, but before it when the deletion is accepted. So
// a paragraph that is empty in the end was not always empty when its end went.
bool leavesMarkers(const Document& document, Position place) {
    const Ref<Paragraph> paragraph = paragraphsOf(document).at(place.block);
    const Units units = unitsOf(paragraph->text, paragraph->runs, paragraph->objects);
    const auto middle = units.begin() + static_cast<std::ptrdiff_t>(place.offset);
    const auto isMarker = [](const Unit& unit) { return pairOf(unit).has_value(); };
    return (middle != units.begin() && std::all_of(units.begin(), middle, isMarker)) ||
           (middle != units.end() && std::all_of(middle, units.end(), isMarker));
}

// How many blocks a document has that tracking cannot delete (SPEC 6.4), and tables without rows.
std::size_t untrackable(const Document& document) {
    std::size_t result = 0;
    for (const Ref<Story>& story : document.stories->all()) {
        eachNode(story->blocks, [&result](const auto& node) {
            using Held = std::decay_t<decltype(*node)>;
            if constexpr (std::is_same_v<Held, Wrapper> || std::is_same_v<Held, FieldBlock> ||
                          std::is_same_v<Held, OpaqueBlock>)
                ++result;
            else if constexpr (std::is_same_v<Held, Table>)
                result += node->rows.empty() ? 1U : 0U;
        });
    }
    return result;
}

// --- Edits

struct NamedCommand {
    std::string name;
    Command run;
    bool replaces = false; // puts text in the place of a selection

    bool deletes() const { return replaces || name.starts_with("backspace") || name.starts_with("delete"); }
};

// The letter is new, so that none can go or move unseen.
std::vector<NamedCommand> commandsWith(char16_t letter) {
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
         }},
        {"list of the style",
         [](const EditContext& c) {
             return applyParagraphProps(c, ParagraphPropsPatch().clear(&ParagraphProps::numbering));
         }},
        {"heading", [](const EditContext& c) { return applyStyle(c, "Heading").value(); }},
        {"strong", [](const EditContext& c) { return applyStyle(c, "Strong").value(); }},
        {"no list", [](const EditContext& c) { return setList(c, NumId{}).value(); }},
        {"numbers", [](const EditContext& c) { return startList(c, ListKind::Numbered); }},
        {"deeper", [](const EditContext& c) { return changeListLevel(c, 1); }}};
}

constexpr char16_t firstTyped = 0x7000; // the documents have letters from 0x4E00 on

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

constexpr std::uint32_t firstSeed = 20261222;

} // namespace

TEST_CASE("tracked edits taken back give the old document") {
    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 20; ++seed) {
        Random random(seed);
        const Document start = random.document(withoutRevisions(random.body()), seed);
        Session session(start, true);
        char16_t letter = firstTyped;
        for (int i = 0; i < 12; ++i) {
            const Document before = session.editor.document();
            const Position head = random.place(before);
            const Selection at{random.pick(2) == 0 ? head : random.place(before), head};
            const std::vector<NamedCommand> commands = commandsWith(letter++);
            const NamedCommand& command = commands[random.pick(commands.size())];
            INFO("seed " << seed << ", edit " << i << ", " << command.name << " at "
                         << print(before, at, random.kind));
            edits[command.name] += session.run(command, at) ? 1 : 0;
            const Document& after = session.editor.document();
            INFO("gives " << print(after, session.editor.selection(), random.kind));
            Document old = rejected(after);
            old.numbering = start.numbering; // new lists are not tracked
            REQUIRE(equalIgnoringBlockIds(withoutAnchors(old), withoutAnchors(start)));
            REQUIRE(anchorPlaces(after) == anchorPlaces(start));
        }
        INFO("seed " << seed);
        session.replay(start);
    }
    for (const NamedCommand& command : commandsWith(firstTyped)) {
        INFO(command.name);
        CHECK(edits[command.name] > 1);
    }
}

TEST_CASE("one tracked edit accepted is the edit without tracking") {
    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 200; ++seed) {
        Random random(seed);
        const Document start = random.document(withoutRevisions(random.body()), seed);
        const Position head = random.place(start);
        const Selection at{random.pick(3) == 0 ? head : random.place(start), head};
        const std::vector<NamedCommand> commands = commandsWith(firstTyped);
        const NamedCommand& command = commands[random.pick(commands.size())];
        INFO("seed " << seed << ", " << command.name << " at " << print(start, at, random.kind));
        Session plain(start, false);
        plain.run(command, at);
        if (untrackable(plain.editor.document()) != untrackable(start))
            continue;
        if (command.deletes() && at.anchor.block != at.head.block &&
            (leavesMarkers(start, at.anchor) || leavesMarkers(start, at.head)))
            continue;
        Session tracked(start, true);
        edits[command.name] += tracked.run(command, at) ? 1 : 0;
        Document wanted = plain.editor.document();
        Document now = tracked.editor.document();
        INFO("gives    " << print(now, tracked.editor.selection(), random.kind));
        acceptChanges(now);
        INFO("accepted " << print(now, tracked.editor.selection(), random.kind));
        INFO("wanted   " << print(wanted, plain.editor.selection(), random.kind));
        // New text is behind the old one's anchors. And where an anchor goes with paragraphs that go is for
        // accepting to decide.
        if (at.anchor != at.head && (command.replaces || at.anchor.block != at.head.block)) {
            now = withoutAnchors(now);
            wanted = withoutAnchors(wanted);
        }
        REQUIRE(equalIgnoringBlockIds(now, wanted));
    }
    for (const NamedCommand& command : commandsWith(firstTyped)) {
        INFO(command.name);
        CHECK(edits[command.name] > 1);
    }
}

TEST_CASE("many tracked edits accepted give the text of the same edits without tracking") {
    std::map<std::string, int> edits;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 20; ++seed) {
        Random random(seed);
        // Controls would lie around other text than without tracking, and so change what Enter does.
        const Document start = withoutAnchors(random.document(withoutRevisions(random.body()), seed));
        Session tracked(start, true);
        Session plain(start, false);
        char16_t letter = firstTyped;
        for (int i = 0; i < 12; ++i) {
            const Document before = plain.editor.document();
            const Items wasTracked = accepted(blocksOf(tracked.editor.document(), random.kind), false);
            const Items was = accepted(blocksOf(before, random.kind), false);
            // Whether such a paragraph goes depends on what is deleted later. Without tracking that is
            // decided.
            if (std::ranges::any_of(wasTracked, &Item::isWaiting))
                break;
            std::vector<BlockId> ids; // of the paragraphs, one for each item that is one
            for (const Item& item : was)
                ids.push_back(item.start.block);
            const Position head = random.place(before);
            const Selection at{random.pick(2) == 0 ? head : random.place(before), head};
            const auto itemOf = [&ids](Position place) {
                return static_cast<std::size_t>(std::ranges::find(ids, place.block) - ids.begin());
            };
            const auto isFirst = [&](Position a, Position b) {
                return std::pair(itemOf(a), a.offset) < std::pair(itemOf(b), b.offset);
            };
            // The same place in the tracked document: directly before the same letter. But a selection from
            // the start of a paragraph is also from the start of the deleted text there, and one of a
            // whole story takes in deleted paragraphs before it.
            const auto same = [&](Position place, Position other) {
                const Item& item = wasTracked.at(itemOf(place));
                if (coversStory(before, {place, other}))
                    return Position{firstOf(tracked.editor.document(), random.kind), 0};
                return place.offset == 0 && isFirst(place, other) ? item.start : item.places.at(place.offset);
            };
            Selection atTracked{same(at.anchor, at.head), same(at.head, at.anchor)};
            const std::vector<NamedCommand> commands = commandsWith(letter++);
            const NamedCommand& command = commands[random.pick(8)]; // those for text, and bold
            if (command.deletes() && at.anchor.block != at.head.block &&
                (leavesMarkers(before, at.anchor) || leavesMarkers(before, at.head)))
                continue;
            if (at.anchor == at.head && command.deletes() && !command.replaces) {
                // The key has to meet what it meets without tracking, and not step over something first.
                const Item& item = wasTracked.at(itemOf(head));
                const bool isBackwards =
                    command.name == "backspace" || command.name == "delete the word before";
                const bool isEdge = head.offset == (isBackwards ? 0 : item.letters.size());
                if (isEdge && item.joined > 1)
                    continue; // of an empty one it would delete the wrong end, which is deleted already
                // Nor does it do anything without a paragraph to go to, which here may be a deleted one.
                const auto hasPlace = [isBackwards](const Document& document, BlockId id) {
                    return (isBackwards ? placeBefore(document, id) : placeAfter(document, id)).has_value();
                };
                if (isEdge &&
                    hasPlace(before, head.block) != hasPlace(tracked.editor.document(), item.start.block))
                    continue;
                // A deleted table is still there, so the key goes into it and may delete an empty paragraph.
                const auto isBesideDeletedTable = [&] {
                    const std::optional<BlockPath> path =
                        findNode(tracked.editor.document(), item.start.block);
                    const std::size_t index = path->levels.front().index;
                    if (isBackwards ? index == 0 : index + 1 == path->siblings()->size())
                        return false;
                    const Block beside = path->siblings()->at(isBackwards ? index - 1 : index + 1);
                    const auto* table = std::get_if<Ref<Table>>(&beside);
                    return table && !(*table)->rows.empty() &&
                           std::ranges::all_of((*table)->rows,
                                               [](const Ref<Row>& row) { return isDeleted(row->marks); });
                };
                if (isEdge && isBesideDeletedTable())
                    continue;
                Position place = isBackwards && isEdge ? item.start : item.places[head.offset];
                if (isBackwards && !isEdge) {
                    place = item.places[head.offset - 1];
                    ++place.offset;
                }
                atTracked = {place, place};

                const Ref<Paragraph> own = findParagraph(tracked.editor.document(), place.block);
                const Units units = unitsOf(own->text, own->runs, own->objects);
                const auto middle = units.begin() + static_cast<std::ptrdiff_t>(place.offset);
                const auto isGone = [](const Unit& unit) { return isDeleted(unit.attributes.marks); };
                // Deleted text parts words, or joins them.
                if (command.name.starts_with("delete the word") &&
                    (item.joined > 1 || std::ranges::any_of(units, isGone)))
                    continue;
                // The caret steps over field markers, and what comes then may be deleted already: text, over
                // which the key only steps too, or the end of the paragraph.
                std::vector<Unit> ahead(isBackwards ? units.begin() : middle,
                                        isBackwards ? middle : units.end());
                if (isBackwards)
                    std::ranges::reverse(ahead);
                const auto met =
                    std::ranges::find_if(ahead, [](const Unit& unit) { return !pairOf(unit).has_value(); });
                if (!isEdge && (met == ahead.end() ? item.joined > 1 : isGone(*met)))
                    continue;
            }

            // New text stays before an edge if there is text before the selection in this paragraph.
            if (command.replaces && at.anchor.block != at.head.block &&
                wasTracked.at(std::min(itemOf(at.anchor), itemOf(head))).joined > 1)
                continue;
            // Enter asks whether the paragraph is empty, and whether only field markers are behind the caret:
            // the one with the end of the selection, not all those that will be joined.
            const bool isHeadLast = !isFirst(head, at.anchor);
            const Ref<Paragraph> last = findParagraph(tracked.editor.document(),
                                                      (isHeadLast ? atTracked.head : atTracked.anchor).block);
            if (command.name == "enter" &&
                (isDeleted(last->mark.marks) ||
                 (isAllDeleted(*last) &&
                  !wasTracked.at(itemOf(isHeadLast ? head : at.anchor)).letters.empty())))
                continue;
            // These two may take the paragraph out of its list instead. What list it is in can differ: a
            // paragraph is not joined to a deleted end before it yet, and Backspace takes Enter back with the
            // style that it gave.
            const auto isInList = [](const Document& document, Position place) {
                return withoutList(document, *findParagraph(document, place.block)).has_value();
            };
            if (at.anchor == at.head &&
                (command.name == "enter" || command.name == "backspace" ||
                 command.name == "delete the word before") &&
                isInList(before, head) != isInList(tracked.editor.document(), atTracked.head))
                continue;

            INFO("seed " << seed << ", edit " << i << ", " << command.name << " at "
                         << print(before, at, random.kind));
            INFO("tracked: " << print(tracked.editor.document(), atTracked, random.kind));
            Session trial(before, false);
            trial.run(command, at);
            if (untrackable(trial.editor.document()) != untrackable(before))
                continue;
            plain.run(command, at);
            edits[command.name] += tracked.run(command, atTracked) ? 1 : 0;
            INFO("gives  " << print(tracked.editor.document(), tracked.editor.selection(), random.kind));
            INFO("wanted " << print(plain.editor.document(), plain.editor.selection(), random.kind));
            REQUIRE(areSame(accepted(blocksOf(tracked.editor.document(), random.kind), false),
                            accepted(blocksOf(plain.editor.document(), random.kind), false)));
        }
    }
    for (const auto& [name, count] : edits) {
        INFO(name);
        CHECK(count > 5);
    }
}

TEST_CASE("two authors never lose each other's text") {
    constexpr std::array<std::u16string_view, 2> authors{u"Ann", u"Bo"};
    std::size_t kept = 0; // text of the other one that was deleted
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 12; ++seed) {
        Random random(seed);
        const Document start = random.document(random.body(), seed); // some of it inserted by Ann
        Session session(start, true);
        char16_t letter = firstTyped;
        for (int i = 0; i < 16; ++i) {
            const std::u16string_view author = authors.at(random.pick(authors.size()));
            session.editor.setAuthor(author);
            const Document before = session.editor.document();
            const Position head = random.place(before);
            const Selection at{random.pick(2) == 0 ? head : random.place(before), head};
            const std::vector<NamedCommand> commands = commandsWith(letter++);
            const NamedCommand& command = commands[random.pick(commands.size())];
            INFO("seed " << seed << ", edit " << i << ", " << (author == u"Bo" ? "Bo: " : "Ann: ")
                         << command.name << " at " << print(before, at, random.kind));
            session.run(command, at);
            const Document& after = session.editor.document();
            INFO("gives " << print(after, session.editor.selection(), random.kind));

            const auto unitsIn = [](const Document& document) {
                std::map<Letter, Ref<RevisionMarks>> result;
                for (const auto& [id, paragraph] : paragraphsOf(document))
                    for (const Unit& unit : unitsOf(paragraph->text, paragraph->runs, paragraph->objects))
                        result.emplace(Letter(unit.character, identityOf(unit)), unit.attributes.marks);
                return result;
            };
            const auto now = unitsIn(after);
            for (const auto& [unit, marks] : unitsIn(before)) {
                if (unit.first == u'\n' ||
                    (isInserted(marks) && notation::insertionOf(marks)->author == author))
                    continue;
                REQUIRE(now.contains(unit));
                const Ref<RevisionMarks>& left = now.at(unit);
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
}

} // namespace de::test::revisions_random
