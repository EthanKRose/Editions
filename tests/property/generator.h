#pragma once

#include "core/commands/slice.h"
#include "core/edit/editor.h"
#include "core/model/document.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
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

// How often each command changed something, by the kind of container that the caret was in.
using Coverage = std::map<std::string, std::map<std::string, std::size_t>>;

// The kinds of containers around a place: of its story, and all that it is nested in.
std::vector<std::string> containersOf(const Document& document, Position at);

// All paragraphs of one story in reading order. Held by the document.
struct StoryText {
    const Story* story = nullptr;
    std::vector<const Paragraph*> paragraphs = {};
};
std::vector<StoryText> storyTexts(const Document& document);

// An editor under test with the model of its history. Commands change the editor only through this class,
// which checks each change. After the first problem it does nothing more. Refers to all it is given.
class Session {
public:
    using Time = std::chrono::steady_clock::time_point;

    Session(Editor& tested, const Document& otherDocument, Time& time);

    Editor& editor;
    const Document& other; // where pasted content can come from
    Slice copied, copiedElsewhere;

    // Fails unless the editor takes it, or the command refused with one of these messages.
    void run(const Transaction& transaction);
    void run(const Result<Transaction>& result, std::initializer_list<std::string_view> expected = {});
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
    std::string takeNotes() { return std::exchange(notes_, {}); }

private:
    // One transaction, or several that the editor merged.
    struct Entry {
        Document before, after;
        Selection selectionBefore, selectionAfter;
        std::uint64_t stateBefore = 0, stateAfter = 0;
        bool mayJoin = false; // typing that may have been merged with the entry before
    };

    void travel(bool isUndo);

    Time& now_;
    const Document start_;
    std::vector<Entry> done_, undone_;
    std::uint64_t state_ = 0, lastState_ = 0, saved_ = 0;
    std::optional<std::pair<StateId, std::uint64_t>> snapshot_;
    std::optional<Time> lastTyped_; // set while the next keystroke may be merged
    std::optional<std::string> problem_;
    std::string notes_;
    std::size_t merged_ = 0;
    bool hasEffect_ = false;
};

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

    // Of the editor to run on, which must be constructed with it: commands let time pass.
    Clock clock() const {
        return [now = now_] { return *now; };
    }
    // Runs `count` random commands, then undoes and redoes everything. On failure it shrinks the sequence,
    // on editors of its own, and returns the report.
    std::optional<Failure> run(Editor& editor, std::size_t count);

    const Coverage& coverage() const { return coverage_; } // of all runs
    std::size_t merged() const { return merged_; }

private:
    std::uint32_t seed_;
    std::vector<EditCommand> commands_;
    std::shared_ptr<Session::Time> now_ = std::make_shared<Session::Time>();
    Coverage coverage_;
    std::size_t merged_ = 0;
};

} // namespace de::test::property
