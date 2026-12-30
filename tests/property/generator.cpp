#include "property/generator.h"

#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/validate.h"
#include "property/start_document.h"
#include "support/build.h"
#include "support/notation.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <variant>

namespace de::test::property {

namespace {

std::string kindName(StoryKind kind) {
    constexpr std::array names{"body", "header", "footer", "footnote", "comment"};
    return names.at(static_cast<std::size_t>(kind));
}

// A place as a developer finds it in the printed document.
std::string describePlace(const Document& document, Position at) {
    for (const StoryText& text : storyTexts(document))
        for (std::size_t i = 0; i < text.paragraphs.size(); ++i)
            if (text.paragraphs[i]->id == at.block)
                return "story " + std::to_string(text.story->id.value) + " paragraph " + std::to_string(i) +
                       " (block " + std::to_string(at.block.value) + ") offset " + std::to_string(at.offset);
    return "nowhere (block " + std::to_string(at.block.value) + ")";
}

std::string printStory(const Document& document, const Story& story, const Selection& selection) {
    return "story " + std::to_string(story.id.value) + " " + kindName(story.kind) + ": " +
           notation::Printer(document, selection).blocks(story.blocks);
}

std::string print(const std::vector<Violation>& violations) {
    std::string result;
    for (const Violation& each : violations)
        result += "\n    rule " + std::to_string(each.invariant) + ", block " +
                  std::to_string(each.block.value) + ": " + each.message;
    return result;
}

bool isSpace(char16_t unit) { return unit == u' ' || unit == u'\t' || unit == u'\n'; } // of those typed here
bool startsWithSpace(const std::u16string& text) { return !text.empty() && isSpace(text.front()); }
bool endsWithSpace(const std::u16string& text) { return !text.empty() && isSpace(text.back()); }

} // namespace

std::string printDocument(const Document& document, const Selection& selection) {
    std::ostringstream out;
    for (const Ref<Story>& story : document.stories->all())
        out << "  " << printStory(document, *story, selection) << "\n";
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        const AnchorRecord record = document.anchors->at(i);
        constexpr std::array kinds{"bookmark", "comment", "inline control", "opaque range"};
        out << "  " << kinds.at(static_cast<std::size_t>(record.anchor.kind)) << " " << record.anchor.id.value
            << ": " << describePlace(document, record.anchor.start) << " to "
            << describePlace(document, record.anchor.end) << "\n";
    }
    return out.str();
}

std::vector<StoryText> storyTexts(const Document& document) {
    std::vector<StoryText> result;
    for (const Ref<Story>& story : document.stories->all()) {
        StoryText text{story.get(), {}};
        eachNode(story->blocks, [&text]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                text.paragraphs.push_back(node.get());
        });
        result.push_back(std::move(text));
    }
    return result;
}

std::vector<std::string> containersOf(const Document& document, Position at) {
    const std::optional<BlockPath> path = findNode(document, at.block);
    if (!path)
        return {};
    std::vector<std::string> result{kindName(path->story->kind)};
    const auto add = [&result](const std::string& name) {
        if (std::ranges::find(result, name) == result.end())
            result.push_back(name);
    };
    std::size_t tables = 0;
    for (const BlockPath::Level& level : path->levels) {
        if (const auto* cell = std::get_if<Ref<Cell>>(&level.node)) {
            add(++tables > 1 ? "nested table" : "cell");
            if ((*cell)->props->gridSpan.value_or(1) > 1 || (*cell)->props->verticalMerge)
                add("merged cell");
        } else if (std::holds_alternative<Ref<Wrapper>>(level.node)) {
            add("content control");
        } else if (std::holds_alternative<Ref<FieldBlock>>(level.node)) {
            add("contents list");
        }
    }
    for (const Anchor& anchor : document.anchors->anchors())
        if (anchor.kind == AnchorKind::InlineWrapper && anchor.start.block == at.block &&
            anchor.start.offset < at.offset && at.offset < anchor.end.offset)
            add("inline control");
    return result;
}

std::vector<std::string> placesOf(const Document& before, const Selection& selection, UndoLabel label) {
    std::vector<std::string> result = containersOf(before, selection.head);
    const std::optional<BlockPath> anchor = findNode(before, selection.anchor.block);
    const std::optional<BlockPath> head = findNode(before, selection.head.block);
    if (label != UndoLabel::Deletion || !anchor || !head)
        return result;
    // Paths compare by the cell or container that the paragraph is directly in.
    const auto parentOf = [](const BlockPath& path) {
        return path.levels.size() < 2
                   ? BlockId{}
                   : std::visit([](const auto& node) { return node->id; }, path.levels[1].node);
    };
    if (parentOf(*anchor) == parentOf(*head))
        return result;
    result.emplace_back("deletion across an edge");

    bool isInside = false; // between the two ends, which come in any order
    const auto touches = [&](const Ref<Cell>& cell, int& ends) {
        bool isTouched = false;
        eachNode(cell->children, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
                const bool isEnd = node->id == selection.anchor.block || node->id == selection.head.block;
                ends += isEnd ? 1 : 0;
                isTouched = isTouched || isInside || isEnd;
            }
        });
        return isTouched;
    };
    bool isOverMerged = false;
    eachNode(head->story->blocks, [&]([[maybe_unused]] const auto& node) {
        using Node = std::remove_cvref_t<decltype(*node)>;
        if constexpr (std::is_same_v<Node, Paragraph>) {
            if (node->id == selection.anchor.block || node->id == selection.head.block)
                isInside = !isInside;
        } else if constexpr (std::is_same_v<Node, Row>) {
            bool isMerged = false;
            bool isTouched = false;
            bool isInOneCell = false;
            for (const Ref<Cell>& cell : node->cells) {
                int ends = 0;
                isTouched = touches(cell, ends) || isTouched;
                isMerged = isMerged || cell->props->verticalMerge.has_value();
                isInOneCell = isInOneCell || ends == 2;
            }
            isOverMerged = isOverMerged || (isMerged && isTouched && !isInOneCell);
        }
    });
    if (isOverMerged)
        result.emplace_back("deletion over merged rows");
    return result;
}

std::chrono::system_clock::time_point wallTime(Session::Time now) {
    return std::chrono::sys_days(std::chrono::year(2026) / 12 / 22) +
           std::chrono::duration_cast<std::chrono::system_clock::duration>(now.time_since_epoch());
}

// --- Session

Session::Session(Editor& tested, const Document& otherDocument, Time& time)
    : editor(tested), other(otherDocument), now_(time), start_(tested.document()) {}

std::string Session::describe(const Document& document, const Selection& selection) {
    if (selection.anchor == selection.head)
        return "at " + describePlace(document, selection.head);
    return "from " + describePlace(document, selection.anchor) + " to " +
           describePlace(document, selection.head);
}

void Session::note(std::string_view text) {
    notes_ += notes_.empty() ? "" : ", ";
    notes_ += text;
}

void Session::fail(const std::string& message) {
    if (!problem_)
        problem_ = message;
}

void Session::run(const Result<Transaction>& result, const Allowed& allowed) {
    if (result) {
        run(result.value(), allowed);
        return;
    }
    const std::string& message = result.error().message;
    note("refused: " + message);
    if (std::ranges::find(allowed.errors, message) == allowed.errors.end())
        fail("the command refused with an error that is not expected: " + message);
}

bool Session::mayJoin(const Transaction& transaction) const {
    if (!lastTyped_ || transaction.coalesce != CoalesceKey::Typing || transaction.steps.size() != 1)
        return false;
    // SPEC 5.3: right behind the last keystroke, within a second, and no new word after a space.
    const auto* typed = std::get_if<ReplaceText>(&transaction.steps.front());
    return typed && typed->from == typed->to && Position{typed->block, typed->from} == lastTyped_->end &&
           now_ - lastTyped_->at < std::chrono::seconds(1) &&
           (!lastTyped_->endsInSpace || startsWithSpace(typed->slice.text));
}

namespace {

// The notes that the text refers to.
std::set<StoryId> notesUsedIn(const Document& document) {
    std::set<StoryId> result;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            eachNote(paragraph->objects, [&result](const NoteRef& note) { result.insert(note.story); });
    return result;
}

} // namespace

void Session::run(const Transaction& transaction, const Allowed& allowed) {
    if (problem_)
        return;
    const Document before = editor.document();
    const Selection selection = editor.selection();
    if (const Result<void> done = editor.run(transaction); !done) {
        fail("the editor refused the transaction: " + done.error().message + ", " + done.error().context);
        return;
    }
    if (transaction.steps.empty()) {
        if (editor.document() != before)
            fail("a transaction without steps changed the document");
        if (editor.selection() != selection) {
            lastTyped_.reset();
            noteEffect();
        }
        check();
        return;
    }
    const bool isSame = editor.document() == before;
    if (isSame && !allowed.sameResult)
        fail("a transaction with steps changed nothing");
    const std::set<StoryId> used = notesUsedIn(editor.document());
    for (const StoryId note : notesUsedIn(before))
        if (!used.contains(note) && editor.document().stories->find(note))
            fail("a note without a reference is left");
    if (!isSame)
        std::ranges::move(placesOf(before, selection, transaction.label), std::back_inserter(places_));

    ++lastState_;
    done_.push_back(
        {before, editor.document(), selection, editor.selection(), state_, lastState_, mayJoin(transaction)});
    undone_.clear();
    state_ = lastState_;
    lastTyped_.reset();
    // travel() sees what was merged by the states: it could not if one came twice in the same typing.
    bool isRepeated = isSame;
    for (auto entry = done_.rbegin(); entry != done_.rend(); ++entry) {
        isRepeated = isRepeated ||
                     (entry->before == editor.document() && entry->selectionBefore == editor.selection());
        if (!entry->mayJoin)
            break;
    }
    if (isRepeated)
        editor.takeSaveSnapshot(); // the next keystroke starts anew
    else if (const auto* typed = std::get_if<ReplaceText>(&transaction.steps.back());
             typed && transaction.coalesce == CoalesceKey::Typing)
        lastTyped_ = Typed{now_,
                           {typed->block, typed->from + static_cast<std::uint32_t>(typed->slice.text.size())},
                           endsWithSpace(typed->slice.text)};
    noteEffect();
    if (const std::string violations = print(validator(editor.document())); !violations.empty())
        fail("the document is not valid:" + violations);
    check();
}

void Session::select(const Selection& selection) {
    if (problem_)
        return;
    note(describe(editor.document(), selection));
    if (selection != editor.selection()) {
        noteEffect();
        lastTyped_.reset();
    }
    if (const Result<void> done = editor.setSelection(selection); !done)
        fail("the selection was refused: " + done.error().message);
    else if (editor.selection() != selection)
        fail("the selection is not the one that was set");
}

void Session::travel(bool isUndo) {
    if (problem_)
        return;
    std::vector<Entry>& from = isUndo ? done_ : undone_;
    const std::string name = isUndo ? "undo" : "redo";
    const bool can = !from.empty();
    if ((isUndo ? editor.undo() : editor.redo()) != can) {
        fail(name + (can ? " did nothing" : " did something, but there was nothing left"));
        return;
    }
    if (!can)
        return;
    lastTyped_.reset();
    noteEffect();
    Entry entry = std::move(from.back());
    from.pop_back();
    const auto isThere = [&] {
        return editor.document() == (isUndo ? entry.before : entry.after) &&
               editor.selection() == (isUndo ? entry.selectionBefore : entry.selectionAfter);
    };
    // Which keystrokes the editor merged is seen here. It may merge only where the model allows it.
    while (!isThere()) {
        if (!isUndo || !entry.mayJoin || from.empty()) {
            fail(name + " did not give the " + (isUndo ? "earlier" : "later") +
                 (editor.document() == (isUndo ? entry.before : entry.after) ? " selection" : " document"));
            return;
        }
        Entry& earlier = from.back();
        entry.before = std::move(earlier.before);
        entry.selectionBefore = earlier.selectionBefore;
        entry.stateBefore = earlier.stateBefore;
        entry.mayJoin = earlier.mayJoin;
        from.pop_back();
        ++merged_;
    }
    state_ = isUndo ? entry.stateBefore : entry.stateAfter;
    (isUndo ? undone_ : done_).push_back(std::move(entry));
    check();
}

void Session::takeSnapshot() {
    if (problem_)
        return;
    const SaveSnapshot taken = editor.takeSaveSnapshot();
    snapshot_ = {taken.state, state_};
    lastTyped_.reset();
    noteEffect();
    if (taken.document != editor.document())
        fail("the snapshot is not the document");
}

void Session::markSaved() {
    if (problem_ || !snapshot_)
        return;
    editor.markSaved(snapshot_->first);
    saved_ = snapshot_->second;
    noteEffect();
    check();
}

void Session::wait(std::chrono::milliseconds pause) {
    now_ += pause;
    note(std::to_string(pause.count()) + " ms");
    noteEffect();
}

void Session::check() {
    if (editor.isModified() != (state_ != saved_))
        fail(editor.isModified() ? "modified, though this version was saved"
                                 : "not modified, though another version was saved");
    if (editor.undoLabel().has_value() == done_.empty())
        fail("the undo label is wrong");
    if (editor.redoLabel().has_value() == undone_.empty())
        fail("the redo label is wrong");
    if (!done_.empty() && editor.document() != done_.back().after)
        fail("the document is not the one that the last change gave");
    if (!editor.setSelection(editor.selection()))
        fail("the selection is not valid");
}

void Session::unwind() {
    while (!problem_ && !done_.empty())
        undo(); // compares each version and selection on the way, the first ones last
    undo();     // nothing is left
    if (problem_)
        return;
    if (editor.document() != start_)
        fail("after undoing everything the document is not the original");
    while (!problem_ && !undone_.empty())
        redo();
    redo();
}

// --- Sequences

namespace {

constexpr std::uint32_t otherSeed = 0x40000000; // added to the seed, for the document to copy from

struct Problem {
    std::size_t at = 0; // the call; the number of calls if it showed when everything was undone
    std::string message;
};

struct Replay {
    const std::vector<EditCommand>& commands;
    const Document& other;
    Coverage* coverage = nullptr;      // to add to, or null
    std::ostringstream* log = nullptr; // for what each call does, or null
    std::size_t merged = 0;

    std::optional<Problem> run(Editor& editor, Session::Time& now, const Calls& calls) {
        Session session(editor, other, now);
        std::size_t at = 0;
        try {
            for (; at < calls.size() && !session.problem(); ++at)
                step(session, calls[at]);
            if (session.problem())
                return Problem{at - 1, *session.problem()};
            session.unwind();
        } catch (const std::exception& thrown) {
            return Problem{at, std::string("exception: ") + thrown.what()};
        }
        merged = session.merged();
        if (session.problem())
            return Problem{at, *session.problem()};
        return {};
    }

private:
    void step(Session& session, const Call& call) const {
        const EditCommand& command = commands.at(call.command);
        if (log)
            *log << "  " << command.name << ": ";
        command.act(session, Choices(call.arguments));
        session.check();
        const bool hadEffect = session.takeEffect();
        const std::vector<std::string> places = session.takePlaces();
        if (coverage) {
            auto& counts = (*coverage)[command.name];
            counts["effects"] += hadEffect ? 1 : 0;
            counts["tracked effects"] += hadEffect && session.editor.tracking() ? 1 : 0;
            for (const std::string& place : places)
                ++counts[place];
        }
        const std::string notes = session.takeNotes();
        if (log) {
            const Selection& selection = session.editor.selection();
            *log << notes << "\n";
            for (const StoryText& text : storyTexts(session.editor.document()))
                for (const Paragraph* each : text.paragraphs)
                    if (each->id == selection.head.block)
                        *log << "    -> " << printStory(session.editor.document(), *text.story, selection)
                             << "\n";
        }
    }
};

} // namespace

Calls shrink(Calls calls, const Fails& fails, std::chrono::milliseconds limit) {
    const auto end = std::chrono::steady_clock::now() + limit;
    const auto works = [&](const Calls& candidate) {
        if (std::chrono::steady_clock::now() >= end || !fails(candidate))
            return false;
        calls = candidate;
        return true;
    };
    // Without one call, and with another value for an argument: in the document without that call, the old
    // one may choose something else. That takes many runs, so only for a few calls.
    const auto dropsOneOfFew = [&] {
        constexpr std::size_t few = 8;
        constexpr std::uint32_t values = 8;
        if (calls.size() > few)
            return false;
        for (std::size_t gone = 0; gone < calls.size(); ++gone) {
            Calls fewer = calls;
            fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(gone));
            for (std::size_t i = 0; i < fewer.size() * 3; ++i)
                for (std::uint32_t value = 0; value < values; ++value) {
                    Calls candidate = fewer;
                    candidate[i / 3].arguments.at(i % 3) = value * (0xFFFFFFFFU / values);
                    if (works(candidate))
                        return true;
                }
        }
        return false;
    };
    for (bool isShorter = true; isShorter;) {
        isShorter = false;
        // Without a half, without a quarter, and so on, down to single calls.
        for (std::size_t size = std::max<std::size_t>(calls.size() / 2, 1); size > 0; size /= 2) {
            for (std::size_t at = 0; at < calls.size();) {
                Calls candidate = calls;
                const auto from = candidate.begin() + static_cast<std::ptrdiff_t>(at);
                const std::size_t count = std::min(size, calls.size() - at);
                candidate.erase(from, from + static_cast<std::ptrdiff_t>(count));
                if (works(candidate))
                    isShorter = true;
                else
                    at += size;
            }
        }
        // The first choice of all, or else one that is half as far.
        for (std::size_t i = 0; i < calls.size(); ++i) {
            for (std::size_t which = 0; which < calls[i].arguments.size(); ++which) {
                Calls candidate = calls;
                std::uint32_t& argument = candidate[i].arguments.at(which);
                if (argument == 0)
                    continue;
                argument = 0;
                if (works(candidate))
                    continue;
                do
                    argument = calls[i].arguments.at(which) / 2;
                while (argument > 0 && works(candidate));
            }
        }
        isShorter = isShorter || dropsOneOfFew();
    }
    return calls;
}

std::optional<SeedRange> seedsFrom(std::string_view text) {
    const auto number = [](std::string_view digits) -> std::optional<std::uint32_t> {
        std::uint32_t result = 0;
        const char* const begin = digits.data();
        const char* const end = begin + digits.size();
        const auto [stop, error] = std::from_chars(begin, end, result);
        return error == std::errc() && stop == end ? std::optional(result) : std::nullopt;
    };
    const std::size_t dash = text.find('-');
    const auto first = number(text.substr(0, dash));
    const auto last = dash == std::string_view::npos ? first : number(text.substr(dash + 1));
    if (!first || !last || *first > *last)
        return {};
    return SeedRange{*first, *last};
}

SeedRange chosenSeeds(SeedRange otherwise) {
    const char* const given = std::getenv("DE_PROPERTY_SEEDS");
    if (!given)
        return otherwise;
    const std::optional<SeedRange> range = seedsFrom(given);
    if (!range)
        throw std::invalid_argument("DE_PROPERTY_SEEDS is neither <seed> nor <first>-<last>: " +
                                    std::string(given));
    return *range;
}

RandomEdits::RandomEdits(std::uint32_t seed, std::vector<EditCommand> commands)
    : seed_(seed), commands_(std::move(commands)) {}

std::optional<std::string> RandomEdits::replay(Editor& editor, const Calls& calls) {
    const Document other = startDocument(seed_ + otherSeed);
    const std::optional<Problem> problem = Replay{commands_, other}.run(editor, *now_, calls);
    return problem ? std::optional(problem->message) : std::nullopt;
}

std::optional<Failure> RandomEdits::run(Editor& editor, std::size_t count) {
    // The engine is defined to the bit, unlike the distributions of the standard library.
    std::mt19937 random(seed_);
    std::vector<std::size_t> byWeight; // each command as often as its weight
    for (std::size_t i = 0; i < commands_.size(); ++i)
        byWeight.insert(byWeight.end(), commands_[i].weight, i);
    Calls calls(count);
    for (Call& call : calls) {
        call.command = byWeight.at(random() % byWeight.size());
        for (std::uint32_t& argument : call.arguments)
            argument = static_cast<std::uint32_t>(random());
    }

    const Document start = editor.document();
    const Selection selection = editor.selection();
    const bool isTracking = editor.tracking();
    const std::u16string author = editor.author();
    const Document other = startDocument(seed_ + otherSeed);
    Replay replay{commands_, other, &coverage_};
    const std::optional<Problem> problem = replay.run(editor, *now_, calls);
    merged_ += replay.merged;
    if (!problem)
        return {};

    const auto again = [&](const Calls& candidate, std::ostringstream* log) -> std::optional<Problem> {
        Session::Time now;
        Editor fresh(start, [&now] { return now; }, [&now] { return wallTime(now); });
        if (!fresh.setSelection(selection))
            return Problem{0, "the first selection was refused"};
        fresh.setTracking(isTracking);
        fresh.setAuthor(author);
        return Replay{commands_, other, nullptr, log}.run(fresh, now, candidate);
    };
    calls.resize(std::min(problem->at + 1, count));
    Failure result{seed_, shrink(calls, [&](const Calls& each) { return again(each, {}).has_value(); }), {}};
    std::ostringstream log;
    const std::optional<Problem> last = again(result.calls, &log);
    std::ostringstream report;
    report << "seed " << seed_ << ", ";
    if (problem->at < count)
        report << "command " << problem->at + 1 << " of " << count << ": ";
    else
        report << "undoing all " << count << " commands: ";
    report << problem->message << "\nshrunk to " << result.calls.size() << " commands:\n"
           << log.str() << "  "
           << (last ? last->message : "does not fail when it is run again: not deterministic")
           << "\nthe same as data, for RandomEdits::replay():\n";
    for (const Call& each : result.calls)
        report << "  call(\"" << commands_.at(each.command).name << "\", {" << each.arguments[0] << "U, "
               << each.arguments[1] << "U, " << each.arguments[2] << "U}),\n";
    report << "start document (see support/notation.h):\n"
           << printDocument(start, selection) << "run this seed alone: DE_PROPERTY_SEEDS=" << seed_
           << " <build directory>/de_property_tests\n";
    result.report = report.str();
    return result;
}

} // namespace de::test::property
