#include "core/derived/field_values.h"
#include "core/model/validate.h"
#include "property/generator.h"
#include "property/start_document.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <sstream>
#include <string>

// Random edits against the model in generator.h.
namespace de::test::property {

namespace {

constexpr std::uint32_t firstSeed = 20261222;

std::size_t lengthOf(std::uint32_t seed) { return 20 + std::mt19937(seed)() % 181; }

// Whether both give the same value to every place where one could be.
bool haveSameValues(const Document& document, const FieldValues& a, const FieldValues& b) {
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            for (std::uint32_t i = 0; i < paragraph->text.size(); ++i) {
                const FieldValue* one = a.find(paragraph->id, i);
                const FieldValue* other = b.find(paragraph->id, i);
                if (!one != !other || (one && *one != *other))
                    return false;
            }
    return true;
}

} // namespace

// DE_PROPERTY_SEEDS=<seed> or <first>-<last> runs those seeds instead. The seeds are dealt out to the parts,
// so `ctest -R property` runs a range in parallel.
TEMPLATE_TEST_CASE_SIG("random edits stay valid and can all be undone and redone", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    constexpr std::uint32_t parts = 8;
    const SeedRange seeds = chosenSeeds({firstSeed, firstSeed + DE_PROPERTY_SEQUENCES - 1});

    Coverage coverage;
    std::size_t merged = 0;
    std::size_t sequences = 0;
    for (std::uint64_t next = std::uint64_t{seeds.first} + part; next <= seeds.second; next += parts) {
        const auto seed = static_cast<std::uint32_t>(next);
        INFO("seed " << seed); // also printed when an assertion or a sanitizer stops the program
        RandomEdits edits(seed);
        const Document start = startDocument(seed);
        REQUIRE(validate(start).empty());
        Editor editor(start, edits.clock(), edits.wallClock());
        // Field values that were kept from change to change are those that a new start gives.
        FieldValues values = computeFieldValues(start);
        bool areSame = true;
        const Subscription observer = editor.onChange([&](const Change& change) {
            values = computeFieldValues(change.after, values);
            areSame = areSame && haveSameValues(change.after, values, computeFieldValues(change.after));
        });
        if (const std::optional<Failure> failure = edits.run(editor, lengthOf(seed))) {
            std::cerr << failure->report; // Catch2 would break the lines
            FAIL("seed " << seed << " failed, see above");
        }
        CHECK(areSame);
        for (const auto& [command, counts] : edits.coverage())
            for (const auto& [container, count] : counts)
                coverage[command][container] += count;
        merged += edits.merged();
        ++sequences;
    }

    std::map<std::string, std::size_t> places;
    std::ostringstream table;
    for (const EditCommand& command : editCommands()) {
        table << command.name << ":";
        for (const auto& [place, count] : coverage[command.name]) {
            places[place] += count;
            table << " " << place << " " << count << ",";
        }
        table << "\n";
    }
    table << "merged " << merged << ", sequences " << sequences << "\n";
    INFO(table.str());  // shown by the option -s
    if (sequences < 20) // a few seeds, asked for by hand, need not reach everything
        return;
    for (const EditCommand& command : editCommands()) {
        INFO("the command \"" << command.name << "\" hardly ever did anything");
        CHECK(coverage[command.name]["effects"] >= sequences / 2);
    }
    for (const char* command : {"paste", "paste from another document", "insert a table", "insert rows",
                                "delete rows", "insert columns", "delete columns"}) {
        INFO("the command \"" << command << "\" hardly ever did anything with tracking on");
        CHECK(coverage[command]["tracked effects"] >= sequences / 4);
    }
    for (const char* place : {"body", "header", "footnote", "comment", "cell", "merged cell", "nested table",
                              "content control", "contents list", "inline control"}) {
        INFO("the document was hardly ever changed in: " << place);
        CHECK(places[place] >= sequences);
    }
    for (const char* place : {"deletion across an edge", "deletion over merged rows"}) {
        INFO("hardly ever: " << place);
        CHECK(places[place] >= sequences / 2);
    }
    CHECK(merged >= sequences);
}

} // namespace de::test::property
