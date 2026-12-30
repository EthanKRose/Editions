#include "property/generator.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"
#include "support/mixed.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>

#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

TEMPLATE_TEST_CASE_SIG("docx: columns, footnotes, merged cells and pictures in one document are saved", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3) {
    const property::SeedRange seeds = property::chosenSeeds({1, 100});
    for (std::uint64_t each = std::uint64_t{seeds.first} + part; each <= seeds.second; each += 4) {
        const auto seed = static_cast<std::uint32_t>(each);
        CAPTURE(seed);
        std::mt19937 random(seed);
        Document mixed = mixedDocument(seed, random);
        mixed.anchors =
            ref(AnchorTable()); // they stayed where the text was before notes and pictures came in
        const Document document = docx_law::savable(std::move(mixed));
        REQUIRE(validate(document).empty());
        const Written written = write(document);
        CHECK(linesOf(written.report) == std::vector<std::string>());
        CHECK(verified(document, written.file) == "");
        const Document again = read(written.file).document;
        REQUIRE(differenceOf(docx_law::canonical(document), docx_law::canonical(again)) == "");
        // And so are its pages, with their notes.
        REQUIRE(notesIn(again) == notesIn(document));
    }
}
