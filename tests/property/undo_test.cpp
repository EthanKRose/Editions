#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "core/model/validate.h"
#include "property/generator.h"
#include "property/start_document.h"
#include "support/build.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iostream>
#include <map>
#include <random>
#include <sstream>
#include <string>

// Random edits against the model in generator.h.
namespace de::test::property {

namespace {

constexpr std::uint32_t firstSeed = 20261222;

std::size_t lengthOf(std::uint32_t seed) { return 20 + std::mt19937(seed)() % 181; }

std::optional<Failure> runSeed(std::uint32_t seed, const std::vector<EditCommand>& commands) {
    RandomEdits edits(seed, commands);
    Editor editor(startDocument(seed), edits.clock());
    return edits.run(editor, lengthOf(seed));
}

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
    std::vector<EditCommand> commands = editCommands();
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
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 20; ++seed) {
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
    }
    CHECK(found >= 8);
}

// The seed of a sequence decides everything, so its hash is the same with every compiler and library. The
// table is a small one, so that new commands do not change the number.
TEST_CASE("a seed gives the same document and the same edits everywhere") {
    std::vector<EditCommand> commands;
    for (const EditCommand& each : editCommands())
        if (each.name == "select nearby" || each.name == "type" || each.name == "enter" ||
            each.name == "backspace")
            commands.push_back(each);
    commands.push_back({"never right", 5, [](Session& session, const Choices& /*choices*/) {
                            if (session.editor.undoLabel())
                                session.fail("on purpose");
                        }});
    std::uint64_t hash = 14695981039346656037U; // FNV-1a
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 10; ++seed) {
        const std::optional<Failure> failure = runSeed(seed, commands);
        const std::string report = failure ? failure->report : std::string();
        REQUIRE_FALSE(report.empty());
        for (const char each : report)
            hash = (hash ^ static_cast<unsigned char>(each)) * 1099511628211U;
    }
    CHECK(hash == 4905707621037090514U);
}

// DE_PROPERTY_SEEDS=<seed> or <first>-<last> runs those seeds instead. The seeds are dealt out to the parts,
// so `ctest -R property` runs a range in parallel.
TEMPLATE_TEST_CASE_SIG("random edits stay valid and can all be undone and redone", "", ((int part), part), 0,
                       1, 2, 3, 4, 5, 6, 7) {
    constexpr std::uint32_t parts = 8;
    std::uint32_t first = firstSeed;
    std::uint32_t last = firstSeed + DE_PROPERTY_SEQUENCES - 1;
    if (const char* given = std::getenv("DE_PROPERTY_SEEDS")) {
        const std::string text = given;
        const std::size_t dash = text.find('-');
        first = static_cast<std::uint32_t>(std::stoul(text));
        last =
            dash == std::string::npos ? first : static_cast<std::uint32_t>(std::stoul(text.substr(dash + 1)));
    }

    Coverage coverage;
    std::size_t merged = 0;
    std::size_t sequences = 0;
    for (std::uint32_t seed = first + static_cast<std::uint32_t>(part); seed >= first && seed <= last;
         seed += parts) {
        INFO("seed " << seed); // also printed when an assertion or a sanitizer stops the program
        RandomEdits edits(seed);
        const Document start = startDocument(seed);
        REQUIRE(validate(start).empty());
        Editor editor(start, edits.clock());
        if (const std::optional<Failure> failure = edits.run(editor, lengthOf(seed))) {
            std::cerr << failure->report; // Catch2 would break the lines
            FAIL("seed " << seed << " failed, see above");
        }
        for (const auto& [command, counts] : edits.coverage())
            for (const auto& [container, count] : counts)
                coverage[command][container] += count;
        merged += edits.merged();
        ++sequences;
    }

    std::map<std::string, std::size_t> containers;
    std::ostringstream table;
    for (const EditCommand& command : editCommands()) {
        table << command.name << ":";
        for (const auto& [container, count] : coverage[command.name]) {
            containers[container] += count;
            table << " " << container << " " << count << ",";
        }
        table << "\n";
    }
    for (const auto& [container, count] : containers)
        table << container << " " << count << "\n";
    table << "merged " << merged << ", sequences " << sequences << "\n";
    INFO(table.str());  // shown by the option -s
    if (sequences < 20) // a few seeds, asked for by hand, need not reach everything
        return;
    for (const EditCommand& command : editCommands()) {
        INFO("the command \"" << command.name << "\" hardly ever changed anything");
        CHECK(coverage[command.name]["all"] >= sequences / 2);
    }
    for (const char* container : {"body", "header", "footnote", "comment", "cell", "merged cell",
                                  "nested table", "content control", "contents list", "inline control"}) {
        INFO("edits hardly ever happened in: " << container);
        CHECK(containers[container] >= sequences);
    }
    CHECK(merged >= sequences);
}

} // namespace de::test::property
