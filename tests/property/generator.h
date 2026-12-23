#pragma once

#include "core/commands/slice.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/model/validate.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Long random sequences of real commands, run through an Editor beside a simple model of its history, and
// shrunk when something is wrong (SPEC 13).
//
// To add a command: write a function void(Session&, const Choices&) in edit_commands.cpp and give it one line
// in the table there. It builds a transaction from session.editor.context() and passes it to session.run(),
// which checks everything. Every choice it makes comes from the Choices, never from anything else.
namespace de::test::property {

// One command as data. The arguments are fractions of 2^32 that are resolved when the command runs, so they
// make sense in any document; 0 always stands for the first, simplest choice.
struct Call {
    std::size_t command = 0; // in the table of commands
    std::array<std::uint32_t, 3> arguments{};
};
using Calls = std::vector<Call>;
// A call of the command with this name, as reports print it. Throws std::invalid_argument if there is none.
Call call(std::string_view name, const std::array<std::uint32_t, 3>& arguments = {});

// Reads the arguments of a call.
class Choices {
public:
    explicit Choices(const std::array<std::uint32_t, 3>& arguments) : left_(arguments) {}

    // One of `count` options, at least 1. Reading the same argument again gives a further, independent
    // choice.
    std::size_t pick(std::size_t argument, std::size_t count) const {
        const std::uint64_t product = std::uint64_t{left_.at(argument)} * count;
        left_.at(argument) = static_cast<std::uint32_t>(product);
        return static_cast<std::size_t>(product >> 32U);
    }

private:
    mutable std::array<std::uint32_t, 3> left_;
};

// For each command: under "effects" how often it did anything at all, under "tracked effects" how often with
// tracking on, and under the names of placesOf() how many of its transactions changed the document there.
using Coverage = std::map<std::string, std::map<std::string, std::size_t>>;

// The kinds of containers around a place: of its story, and all that it is nested in.
std::vector<std::string> containersOf(const Document& document, Position at);
// Those around the head, and for a deletion also "deletion across an edge" of a container, and "deletion over
// merged rows" if it reaches out of a cell in a row with vertically merged cells.
std::vector<std::string> placesOf(const Document& before, const Selection& selection, UndoLabel label);

// All paragraphs of one story in reading order. Held by the document.
struct StoryText {
    const Story* story = nullptr;
    std::vector<const Paragraph*> paragraphs = {};
};
std::vector<StoryText> storyTexts(const Document& document);

// The stories in the notation of support/notation.h, and the anchors.
std::string printDocument(const Document& document, const Selection& selection);

// What a command may do besides changing the document.
struct Allowed {
    std::vector<std::string_view> errors = {}; // refuse with one of these messages
    // Have steps that change nothing: true only where new content can be the very one that it replaces.
    bool sameResult = false;
};

// An editor under test with the model of its history. Commands change the editor only through this class,
// which checks each change. After the first problem it does nothing more. Refers to all it is given.
class Session {
public:
    using Time = std::chrono::steady_clock::time_point;

    Session(Editor& tested, const Document& otherDocument, Time& time);

    Editor& editor;
    const Document& other; // where pasted content can come from
    Slice copied, copiedElsewhere;

    // Finds what is wrong with the document after each transaction. Another one than this is for tests.
    std::function<std::vector<Violation>(const Document&)> validator = validate;

    // Fails unless the editor takes it and it changes the document, but for what is allowed.
    void run(const Transaction& transaction, const Allowed& allowed = {});
    void run(const Result<Transaction>& result, const Allowed& allowed = {});
    void select(const Selection& selection);
    void undo() { travel(true); }
    void redo() { travel(false); }
    void takeSnapshot();
    void markSaved();
    void wait(std::chrono::milliseconds pause);

    void note(std::string_view text); // for the report: what exactly the command does
    static std::string describe(const Document& document, const Selection& selection);
    void noteEffect() { hasEffect_ = true; } // for a command that changes neither document nor selection
    void fail(const std::string& message);   // only the first one counts
    void check();                            // whether the editor is where the model is
    // Undoes everything, compares with the start, and redoes everything.
    void unwind();

    const std::optional<std::string>& problem() const { return problem_; }
    std::size_t merged() const { return merged_; } // how many keystrokes were undone with the one before
    bool takeEffect() { return std::exchange(hasEffect_, false); }
    std::vector<std::string> takePlaces() { return std::exchange(places_, {}); } // of placesOf()
    std::string takeNotes() { return std::exchange(notes_, {}); }

private:
    // One transaction, or several that the editor merged.
    struct Entry {
        Document before, after;
        Selection selectionBefore, selectionAfter;
        std::uint64_t stateBefore = 0, stateAfter = 0;
        bool mayJoin = false; // typing that may have been merged with the entry before
    };

    // The last keystroke, while the next one may be merged with it.
    struct Typed {
        Time at;
        Position end; // behind its text; the caret may be further on, behind a combining mark
        bool endsInSpace = false;
    };

    void travel(bool isUndo);
    bool mayJoin(const Transaction& transaction) const;

    Time& now_;
    const Document start_;
    std::vector<Entry> done_, undone_;
    std::uint64_t state_ = 0, lastState_ = 0, saved_ = 0;
    std::optional<std::pair<StateId, std::uint64_t>> snapshot_;
    std::optional<Typed> lastTyped_;
    std::optional<std::string> problem_;
    std::vector<std::string> places_;
    std::string notes_;
    std::size_t merged_ = 0;
    bool hasEffect_ = false;
};

// The date and time that go with a time of the editor's other clock. A run must not depend on when it is.
std::chrono::system_clock::time_point wallTime(Session::Time now);

struct EditCommand {
    std::string name;
    std::uint32_t weight = 1; // how often it is chosen, relative to the others
    std::function<void(Session&, const Choices&)> act;
};
// The table of all commands.
const std::vector<EditCommand>& editCommands();

struct Failure {
    std::uint32_t seed = 0;
    Calls calls;        // the shrunk sequence
    std::string report; // for a developer: seed, sequence and start document
};

// Whether a sequence still fails.
using Fails = std::function<bool(const Calls&)>;
// The shortest and simplest sequence found that still fails, given one that does. Stops trying after `limit`.
Calls shrink(Calls calls, const Fails& fails, std::chrono::milliseconds limit = std::chrono::seconds(20));

// The commands that one seed chooses. The same with every compiler.
class RandomEdits {
public:
    explicit RandomEdits(std::uint32_t seed, std::vector<EditCommand> commands = editCommands());

    // Of the editor to run on, which must be constructed with both: commands let time pass.
    Clock clock() const {
        return [now = now_] { return *now; };
    }
    WallClock wallClock() const {
        return [now = now_] { return wallTime(*now); };
    }
    // Runs `count` random commands, then undoes and redoes everything. On failure it shrinks the sequence,
    // on editors of its own, and returns the report.
    std::optional<Failure> run(Editor& editor, std::size_t count);

    // Runs the calls of a report instead, on an editor with the start document of its seed:
    //     RandomEdits edits(seed);
    //     Editor editor(startDocument(seed), edits.clock(), edits.wallClock());
    //     CHECK(edits.replay(editor, {call("select nearby", {1U, 2U, 3U}), call("enter")}) == std::nullopt);
    // Returns what is wrong.
    std::optional<std::string> replay(Editor& editor, const Calls& calls);

    const Coverage& coverage() const { return coverage_; } // of all runs
    std::size_t merged() const { return merged_; }

private:
    std::uint32_t seed_;
    std::vector<EditCommand> commands_;
    std::shared_ptr<Session::Time> now_ = std::make_shared<Session::Time>();
    Coverage coverage_;
    std::size_t merged_ = 0;
};

// The first and the last seed.
using SeedRange = std::pair<std::uint32_t, std::uint32_t>;
// Reads "<seed>" or "<first>-<last>"; nothing else is a range.
std::optional<SeedRange> seedsFrom(std::string_view text);
// Those in the environment variable DE_PROPERTY_SEEDS, if it is set, or these. Throws std::invalid_argument
// if it is no range.
SeedRange chosenSeeds(SeedRange otherwise);

} // namespace de::test::property
