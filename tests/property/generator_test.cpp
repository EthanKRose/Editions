#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "property/generator.h"
#include "property/start_document.h"
#include "support/build.h"
#include "support/notation.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>

// Proof that the generator finds what is wrong, on correct code with faults that are put in here.
namespace de::test::property {

namespace {

constexpr std::uint32_t firstTestSeed = 20261222;

std::optional<Failure> runSeed(std::uint32_t seed, const std::vector<EditCommand>& commands) {
    RandomEdits edits(seed, commands);
    Editor editor(startDocument(seed), edits.clock(), edits.wallClock());
    return edits.run(editor, 100);
}

// A session on a small document, with the caret where the notation has it.
struct Bench {
    explicit Bench(std::u16string_view text)
        : marked(parse(text)), editor(marked.document, [this] { return now; }),
          session(editor, marked.document, now) {
        REQUIRE(editor.setSelection(marked.selection).ok());
    }

    void type(std::u16string_view text) { session.run(insertText(editor.context(), text)); }
    std::string problem() const { return session.problem().value_or("none"); }

    Session::Time now;
    Marked marked;
    Editor editor;
    Session session;
};

// All commands of M1.8 with their weights then. Named, so that a new command does not change what the seeds
// below do.
constexpr std::array commandsOfM18{std::pair{"move the caret", 12U},
                                   std::pair{"move by a cluster", 4U},
                                   std::pair{"select in a paragraph", 8U},
                                   std::pair{"select nearby", 10U},
                                   std::pair{"select far", 2U},
                                   std::pair{"select everything", 2U},
                                   std::pair{"move into an inline control", 5U},
                                   std::pair{"type", 8U},
                                   std::pair{"type keys", 5U},
                                   std::pair{"input method", 4U},
                                   std::pair{"backspace", 5U},
                                   std::pair{"delete", 3U},
                                   std::pair{"delete the word before", 2U},
                                   std::pair{"delete the word after", 2U},
                                   std::pair{"delete over a merged row", 5U},
                                   std::pair{"enter", 7U},
                                   std::pair{"format text", 5U},
                                   std::pair{"format paragraphs", 4U},
                                   std::pair{"style", 4U},
                                   std::pair{"set list", 3U},
                                   std::pair{"start list", 3U},
                                   std::pair{"list level", 4U},
                                   std::pair{"copy", 5U},
                                   std::pair{"paste", 6U},
                                   std::pair{"copy from another document", 5U},
                                   std::pair{"paste from another document", 6U},
                                   std::pair{"undo", 5U},
                                   std::pair{"redo", 5U},
                                   std::pair{"save snapshot", 2U},
                                   std::pair{"mark saved", 3U},
                                   std::pair{"wait", 2U}};

// The hash of everything that some seeds do with these commands, each as likely as the others.
class Hash {
public:
    void add(std::string_view text) {
        for (const char each : text)
            value_ = (value_ ^ static_cast<unsigned char>(each)) * 1099511628211U; // FNV-1a
    }
    std::uint64_t value() const { return value_; }

private:
    std::uint64_t value_ = 14695981039346656037U;
};

} // namespace

TEST_CASE("shrinking keeps only the calls that matter and their simplest arguments") {
    Calls calls(150);
    for (std::size_t i = 0; i < calls.size(); ++i)
        calls[i] = {i, {4'000'000'000U, 77U, 3'000'000'000U}};
    // Two calls fail together, if one still has an argument that is not small.
    const Calls shortest = shrink(calls, [](const Calls& each) {
        const auto first = std::ranges::find(each, std::size_t{31}, &Call::command);
        return first != each.end() && first->arguments[2] >= 0x10000000U &&
               std::find_if(first, each.end(), [](const Call& call) { return call.command == 118; }) !=
                   each.end();
    });
    REQUIRE(shortest.size() == 2);
    CHECK(shortest[0].command == 31);
    CHECK(shortest[0].arguments[0] == 0);
    CHECK(shortest[0].arguments[1] == 0);
    CHECK(shortest[0].arguments[2] >= 0x10000000U);
    CHECK(shortest[0].arguments[2] < 0x20000000U);
    CHECK(shortest[1].command == 118);
    CHECK(shortest[1].arguments == std::array<std::uint32_t, 3>{});
}

TEST_CASE("a wrong edit is reported with its seed and a short sequence") {
    std::vector<EditCommand> commands;
    commands.reserve(commandsOfM18.size() + 1);
    for (const auto& [name, weight] : commandsOfM18)
        commands.push_back({name, weight, editCommands().at(call(name).command).act});
    std::string expected;
    SECTION("one that leaves a cell without a paragraph at its end") {
        expected = "the editor refused the transaction";
        commands.push_back(
            {"wrong delete", 20, [](Session& session, const Choices& /*choices*/) {
                 const Document& document = session.editor.document();
                 const auto path = findNode(document, session.editor.selection().head.block);
                 if (path->levels.size() < 2 || !std::holds_alternative<Ref<Cell>>(path->levels[1].node))
                     return;
                 const Ref<Cell>& cell = std::get<Ref<Cell>>(path->levels[1].node);
                 Transaction wrong;
                 wrong.steps = {ReplaceChildren{cell->id, cell->children.size() - 1, 1, {}, {}}};
                 session.run(wrong);
             }});
    }
    SECTION("one that the editor makes, but not as the model says") {
        expected = "the document is not the one that the last change gave";
        commands.push_back({"wrong typing", 20, [](Session& session, const Choices& /*choices*/) {
                                const Selection& selection = session.editor.selection();
                                if (selection.anchor.block == selection.head.block)
                                    return;
                                session.run(insertText(session.editor.context(), u"a"));
                                REQUIRE(session.editor.run(insertText(session.editor.context(), u"b")).ok());
                            }});
    }

    std::size_t found = 0;
    for (std::uint32_t seed = firstTestSeed; seed < firstTestSeed + 20; ++seed) {
        const std::optional<Failure> failure = runSeed(seed, commands);
        if (!failure)
            continue;
        ++found;
        INFO(failure->report);
        CHECK(failure->seed == seed);
        CHECK(failure->calls.size() <= 3);
        CHECK(failure->calls.back().command == commands.size() - 1);
        CHECK(failure->report.starts_with("seed " + std::to_string(seed)));
        CHECK(failure->report.find(expected) != std::string::npos);
        CHECK(failure->report.find("does not fail when it is run again") == std::string::npos);

        // The calls can be run again as data.
        CHECK(failure->report.find("call(\"" + commands.back().name + "\", {") != std::string::npos);
        RandomEdits edits(seed, commands);
        Editor editor(startDocument(seed), edits.clock(), edits.wallClock());
        const std::optional<std::string> again = edits.replay(editor, failure->calls);
        REQUIRE(again);
        CHECK(failure->report.find(again.value_or("no problem")) != std::string::npos);
    }
    CHECK(found >= 8);
}

TEST_CASE("a fault that only undoing everything shows is found") {
    // The editor gets two entries that the model does not know, and that change nothing together.
    const std::vector<EditCommand> commands{
        {"type", 1,
         [](Session& session, const Choices&) { session.run(insertText(session.editor.context(), u"x")); }},
        {"hidden", 1, [](Session& session, const Choices&) {
             if (!session.editor.undoLabel()) // the label would tell
                 return;
             REQUIRE(session.editor.run(insertText(session.editor.context(), u"a")).ok());
             REQUIRE(session.editor.run(deleteSelection(session.editor.context(), DeleteUnit::GraphemeBefore))
                         .ok());
         }}};
    RandomEdits edits(1, commands);
    Editor editor(parse(u"{^}").document, edits.clock());
    const std::optional<Failure> failure = edits.run(editor, 20);
    REQUIRE(failure);
    const Failure found = failure.value_or(Failure{});
    INFO(found.report);
    CHECK(found.report.find("undoing all 20 commands: undo did not give the earlier") != std::string::npos);
    CHECK(found.calls.size() == 2);
}

TEST_CASE("a redo that gives another document is found") {
    Bench bench(u"{^}");
    bench.type(u"x");
    bench.session.undo();
    // Behind the back of the model, another edit is the one to redo.
    REQUIRE(bench.editor.run(insertText(bench.editor.context(), u"y")).ok());
    REQUIRE(bench.editor.undo());
    bench.session.check();
    REQUIRE(bench.problem() == "none");
    bench.session.redo();
    CHECK(bench.problem() == "redo did not give the later document");
}

TEST_CASE("keystrokes that were merged but should not be are found") {
    const Document document = parse(u"{^}").document;
    Session::Time now;
    Editor editor(document, [] { return Session::Time(); }); // for the editor, no time passes
    Session session(editor, document, now);
    session.run(insertText(editor.context(), u"x"));
    session.wait(std::chrono::seconds(1));
    session.run(insertText(editor.context(), u"y"));
    REQUIRE_FALSE(session.problem());
    session.undo();
    CHECK(session.problem() == "undo did not give the earlier document");
}

TEST_CASE("merged typing that comes back to an earlier state is no fault") {
    Bench bench(u"{ak^}");
    // An input method puts "a" in place of both, and the next key makes it what it was, caret included.
    const BlockId block = bench.editor.selection().head.block;
    bench.session.run(insertText(bench.editor.context(), u"a", TextRange{{block, 0}, {block, 2}}));
    bench.type(u"k");
    REQUIRE(bench.editor.document() == parse(u"{ak^}").document);
    bench.type(u"k");
    for (int i = 0; i < 3; ++i)
        bench.session.undo();
    CHECK(bench.problem() == "none");
    CHECK(print(bench.editor.document(), bench.editor.selection()) == "{ak^}");
}

TEST_CASE("a document that is not valid is found after the transaction") {
    Bench bench(u"{^}");
    CHECK_FALSE(bench.session.validator(Document()).empty()); // it has no body
    // The editor refuses what is really wrong, so something right is called wrong here.
    bench.session.validator = [](const Document& document) {
        std::vector<Violation> result;
        if (paragraphsOf(document).begin()->second->text == u"xy")
            result.push_back({2, {1}, "no xy"});
        return result;
    };
    bench.type(u"x");
    REQUIRE(bench.problem() == "none");
    bench.type(u"y");
    CHECK(bench.problem().find("rule 2, block 1: no xy") != std::string::npos);
}

TEST_CASE("a wrong modified flag is found") {
    Bench bench(u"{^}");
    bench.type(u"x");
    SECTION("saved, but the model does not know") {
        bench.editor.markSaved(bench.editor.takeSaveSnapshot().state);
        bench.session.check();
        CHECK(bench.problem() == "not modified, though another version was saved");
    }
    SECTION("not saved, though the model thinks so") {
        bench.session.takeSnapshot();
        bench.session.markSaved();
        REQUIRE(bench.problem() == "none");
        bench.editor.markSaved({1});
        bench.session.check();
        CHECK(bench.problem() == "modified, though this version was saved");
    }
}

TEST_CASE("steps that change nothing are found unless the command allows them") {
    Bench bench(u"{^}");
    const Ref<Paragraph> paragraph = paragraphsOf(bench.editor.document()).begin()->second;
    Transaction same;
    same.steps = {SetBlockAttrs{paragraph->id, ParagraphAttrs{paragraph->props, {}, paragraph->mark}}};
    same.label = UndoLabel::ParagraphSplit;
    SECTION("allowed") {
        bench.session.run(same, {.errors = {}, .sameResult = true});
        CHECK(bench.problem() == "none");
    }
    SECTION("not allowed") {
        bench.session.run(same);
        CHECK(bench.problem() == "a transaction with steps changed nothing");
    }
}

TEST_CASE("only edits count for the places that a sequence reached") {
    Bench bench(u"T({a^}) {b}");
    bench.session.select({bench.marked.selection.head, bench.marked.selection.head});
    bench.session.takeSnapshot();
    CHECK(bench.session.takePlaces().empty());
    bench.type(u"x");
    CHECK(bench.session.takePlaces() == std::vector<std::string>{"body", "cell"});

    const auto deleted = [](std::u16string_view text, bool isMerged) {
        Marked marked = parse(text);
        if (isMerged)
            marked.document = withBody(
                marked.document, withLists(body(marked.document), {}, [](BlockList list, BlockId /*parent*/) {
                    if (!std::holds_alternative<Ref<Table>>(list.at(0)))
                        return list;
                    Table table = get<Table>(list, 0);
                    Row row = *table.rows.at(0);
                    Cell cell = *row.cells.at(0);
                    cell.props = ref(only(&CellProps::verticalMerge, VerticalMerge::Start));
                    row.cells.at(0) = ref(std::move(cell));
                    table.rows.at(0) = ref(std::move(row));
                    return list.replace(0, ref(std::move(table)));
                }));
        const std::vector<std::string> places =
            placesOf(marked.document, marked.selection, UndoLabel::Deletion);
        return std::pair(std::ranges::count(places, "deletion across an edge"),
                         std::ranges::count(places, "deletion over merged rows"));
    };
    CHECK(deleted(u"{a[} {]b}", false) == std::pair<std::ptrdiff_t, std::ptrdiff_t>{0, 0});
    CHECK(deleted(u"T({a} | {b[c}) {]d}", false) == std::pair<std::ptrdiff_t, std::ptrdiff_t>{1, 0});
    CHECK(deleted(u"T({a} | {b[c}) {]d}", true) == std::pair<std::ptrdiff_t, std::ptrdiff_t>{1, 1});
    CHECK(deleted(u"T({[a} {b]} | {c}) {d}", true) == std::pair<std::ptrdiff_t, std::ptrdiff_t>{0, 0});
    CHECK(deleted(u"T({a} | {b} / {c[} | {d]}) {d}", true) ==
          std::pair<std::ptrdiff_t, std::ptrdiff_t>{1, 0});
    CHECK(deleted(u"T({a} | {b}) {[c} W({d]})", true) == std::pair<std::ptrdiff_t, std::ptrdiff_t>{1, 0});
}

TEST_CASE("a call names its command") {
    const Call made = call("enter", {1U, 2U, 3U});
    CHECK(editCommands().at(made.command).name == "enter");
    CHECK(made.arguments == std::array<std::uint32_t, 3>{1U, 2U, 3U});
    CHECK_THROWS_AS(call("no such command"), std::invalid_argument);
}

TEST_CASE("only a seed or a range in order is accepted") {
    CHECK(seedsFrom("20261222") == SeedRange{20261222U, 20261222U});
    CHECK(seedsFrom("3-9") == SeedRange{3U, 9U});
    CHECK(seedsFrom("0-4294967295") == SeedRange{0U, 4294967295U});
    for (const char* wrong : {"", "-", "9-3", "20261222x", "x", "3-", "-3", "3-9-12", "3 - 9", " 3", "+3",
                              "3-x", "4294967296", "3-4294967296", "0x10"}) {
        INFO('"' << wrong << '"');
        CHECK_FALSE(seedsFrom(wrong).has_value());
    }
}

// What a seed does is the same with every compiler and library. The commands are named, each with the same
// weight, so that new ones and other weights do not change the numbers.
TEST_CASE("a seed gives the same report everywhere") {
    std::vector<EditCommand> commands;
    for (const char* name : {"select nearby", "type", "enter", "backspace"})
        commands.push_back({name, 1, editCommands().at(call(name).command).act});
    commands.push_back({"never right", 1, [](Session& session, const Choices&) {
                            if (session.editor.undoLabel())
                                session.fail("on purpose");
                        }});
    Hash hash;
    for (std::uint32_t seed = firstTestSeed; seed < firstTestSeed + 10; ++seed) {
        const std::optional<Failure> failure = runSeed(seed, commands);
        const std::string report = failure ? failure->report : std::string();
        REQUIRE_FALSE(report.empty());
        hash.add(report);
    }
    CHECK(hash.value() == 15651554452969524211U);
}

TEST_CASE("a seed gives the same documents everywhere, with every command of M1.8") {
    Hash hash;
    std::vector<EditCommand> commands;
    for (const auto& each : commandsOfM18) {
        const char* const name = each.first;
        const auto act = editCommands().at(call(name).command).act;
        commands.push_back({name, 1, [act, &hash](Session& session, const Choices& choices) {
                                act(session, choices);
                                hash.add(
                                    printDocument(session.editor.document(), session.editor.selection()));
                            }});
    }
    for (std::uint32_t seed = firstTestSeed; seed < firstTestSeed + 20; ++seed) {
        const std::optional<Failure> failure = runSeed(seed, commands);
        INFO((failure ? failure->report : std::string()));
        REQUIRE_FALSE(failure);
    }
    CHECK(hash.value() == 18384601498699256490U);
}

} // namespace de::test::property
