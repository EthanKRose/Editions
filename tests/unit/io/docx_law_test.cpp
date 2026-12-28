#include "property/generator.h"
#include "property/start_document.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"

#include <catch2/catch_template_test_macros.hpp>

#include <cstdint>
#include <string>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

constexpr std::uint32_t parts = 8; // the seeds are shared out among so many test cases, which run in parallel

// Those of one part, or those in DE_PROPERTY_SEEDS.
std::pair<std::uint32_t, std::uint32_t> seedsOf(std::uint32_t part) {
    constexpr std::uint32_t size = DE_PROPERTY_SEQUENCES / parts;
    const auto [first, last] = property::chosenSeeds({part * size, (part + 1) * size - 1});
    return {first, last + 1};
}

} // namespace

TEMPLATE_TEST_CASE_SIG("docx law: a random document that is written and read again is the same", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const auto [first, last] = seedsOf(part);
    for (std::uint32_t seed = first; seed < last; ++seed) {
        CAPTURE(seed);
        const Document document = docx_law::savable(
            seed % 2 == 0 ? property::startDocument(seed) : property::startDocumentWithSections(seed));
        REQUIRE(validate(document).empty());
        const Written written = write(document);
        CHECK(linesOf(written.report) == std::vector<std::string>());
        CHECK(verified(document, written.file) == "");
        const ImportResult again = read(written.file);
        for (const LossItem& each : again.report.items)
            CHECK(each.severity == LossSeverity::Preserved);
        REQUIRE(differenceOf(docx_law::canonical(document), docx_law::canonical(again.document)) == "");
    }
}

TEMPLATE_TEST_CASE_SIG("docx law: a document with fields in pieces passes the check, and settles", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const auto [first, last] = seedsOf(part);
    for (std::uint32_t seed = first; seed < last; ++seed) {
        CAPTURE(seed);
        const Document document = docx_law::savable(property::startDocument(seed), true);
        const Written once = write(document);
        CHECK(verified(document, once.file) == "");
        const Document again = read(once.file).document;
        const Written twice = write(again);
        CHECK(verified(again, twice.file) == "");
        const Document third = read(twice.file).document;
        // Not the second one: that can have half of a move whose other half is in what is only kept now.
        const Document fourth = read(write(third).file).document;
        REQUIRE(differenceOf(docx_law::canonical(third), docx_law::canonical(fourth)) == "");
    }
}

// So the writer meets what commands make, and not only what the generator of documents does.
TEMPLATE_TEST_CASE_SIG("docx law: a randomly edited document is the same when it is read again", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const auto [first, last] = seedsOf(part);
    for (std::uint32_t seed = first; seed < last; ++seed) {
        CAPTURE(seed);
        property::RandomEdits edits(seed);
        Editor editor(property::startDocument(seed), edits.clock(), edits.wallClock());
        editor.setTracking(seed % 2 == 0);
        editor.setAuthor(u"Ann");
        const auto failure = edits.run(editor, 30);
        INFO((failure ? failure->report : std::string()));
        REQUIRE_FALSE(failure);
        const Document document = docx_law::savable(editor.document());
        REQUIRE(validate(document).empty());
        const Written written = write(document);
        CHECK(linesOf(written.report) == std::vector<std::string>());
        const ImportResult again = read(written.file);
        for (const LossItem& each : again.report.items)
            CHECK(each.severity == LossSeverity::Preserved);
        REQUIRE(differenceOf(docx_law::canonical(document), docx_law::canonical(again.document)) == "");
    }
}
