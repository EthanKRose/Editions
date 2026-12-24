#include "fuzz/fuzz_entries.h"
#include "fuzz/seeds.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <vector>

// The entries of the fuzz targets with random changes of good input, on every system and in every run.

namespace {

using Random = std::mt19937;

std::size_t below(Random& random, std::size_t end) { return end == 0 ? 0 : random() % end; }

// One to four changes: another byte, a number that is often at a border, a piece cut out, copied or moved.
std::string changed(std::string input, Random& random) {
    static const std::vector<std::string> pieces{std::string(4, '\xFF'),
                                                 std::string(4, '\0'),
                                                 "PK\x01\x02",
                                                 "PK\x05\x06",
                                                 "<",
                                                 "&#0;",
                                                 "&#x26;",
                                                 "&#13;",
                                                 "\r",
                                                 "<!DOCTYPE ",
                                                 "<![CDATA[]]>",
                                                 "xmlns:w=\"x\"",
                                                 "<a><a><a>",
                                                 "../",
                                                 "\"",
                                                 "mc:"};
    for (std::size_t round = 0; round <= random() % 4; ++round) {
        const std::size_t at = below(random, input.size());
        const std::size_t length = below(random, std::min<std::size_t>(input.size() - at, 40) + 1);
        switch (random() % 6) {
        case 0:
            if (!input.empty())
                input[at] = static_cast<char>(static_cast<unsigned char>(random() % 256));
            break;
        case 1:
            if (!input.empty())
                input[at] = static_cast<char>(static_cast<unsigned char>(input[at]) ^ (1U << random() % 8));
            break;
        case 2:
            input.erase(at, length);
            break;
        case 3:
            input.insert(below(random, input.size()), input.substr(at, length));
            break;
        case 4: {
            const std::string& piece = pieces[random() % pieces.size()];
            input.replace(at, random() % 2 == 0 ? 0 : piece.size(), piece);
            break;
        }
        default:
            if (random() % 8 == 0)
                input.resize(at);
        }
    }
    return input;
}

template <class Entry> void tryChanges(const std::vector<std::string>& fixtures, Entry entry) {
    constexpr std::uint32_t seed = 20261224;
    Random random(seed); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (const std::string& fixture : fixtures)
        entry(bytesOf(fixture));
    for (int i = 0; i < 2000; ++i) {
        const std::string input = changed(fixtures[static_cast<std::size_t>(i) % fixtures.size()], random);
        CAPTURE(i);
        REQUIRE_NOTHROW(entry(bytesOf(input)));
    }
}

} // namespace

TEST_CASE("randomly changed packages are refused or come back whole") {
    tryChanges(fuzz::zipSeeds(), fuzz::zip);
}

TEST_CASE("randomly changed descriptions of a package are refused or come back whole") {
    tryChanges(fuzz::descriptionSeeds(), fuzz::description);
}

TEST_CASE("randomly changed XML is refused or comes back whole") { tryChanges(fuzz::xmlSeeds(), fuzz::xml); }
