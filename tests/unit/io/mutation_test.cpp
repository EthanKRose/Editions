#include "fuzz/fuzz_entries.h"
#include "fuzz/seeds.h"
#include "support/xml.h"

#include <catch2/catch_template_test_macros.hpp>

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
                                                 "mc:",
                                                 "**",
                                                 "_",
                                                 "`",
                                                 "\n",
                                                 "\n\n",
                                                 "    ",
                                                 "- ",
                                                 "|",
                                                 "](",
                                                 "[a]: b\n",
                                                 "---\n",
                                                 "\\"};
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

struct Span {
    std::size_t start = 0, size = 0;
};

// The elements of well-formed XML without comments, each with all that is in it.
std::vector<Span> elementsOf(std::string_view xml) {
    std::vector<Span> result;
    std::vector<std::size_t> open;
    for (std::size_t at = xml.find('<'); at != std::string_view::npos; at = xml.find('<', at + 1)) {
        const std::size_t end = xml.find('>', at) + 1;
        if (xml[at + 1] == '/') {
            result.push_back({open.back(), end - open.back()});
            open.pop_back();
        } else if (xml[end - 2] == '/') {
            result.push_back({at, end - at});
        } else {
            open.push_back(at);
        }
    }
    return result;
}

// One to four changes after which it is still XML: an element taken out, put before or into another one, or
// another value of an attribute.
std::string rearranged(std::string input, Random& random) {
    static const std::vector<std::string> values{
        "0", "-1", "1", "2", "2147483648", "99999999999999999999", "", "x", "restart", "50%", "h1", "A", "C"};
    for (std::size_t round = 0; round <= random() % 4; ++round) {
        const std::vector<Span> elements = elementsOf(input);
        const Span one = elements[random() % elements.size()];
        const Span other = elements[random() % elements.size()];
        const std::string piece = input.substr(one.start, one.size);
        const std::size_t inside = input.find('>', other.start);
        const std::size_t value = input.find("=\"", one.start);
        switch (random() % 4) {
        case 0:
            if (one.size < input.size() / 4) // not one of the roots
                input.erase(one.start, one.size);
            break;
        case 1:
            if (piece.size() < 5000)
                input.insert(other.start, piece);
            break;
        case 2:
            if (piece.size() < 5000 && input[inside - 1] != '/')
                input.insert(inside + 1, piece);
            break;
        default:
            if (value < one.start + one.size)
                input.replace(value + 2, input.find('"', value + 2) - value - 2,
                              values[random() % values.size()]);
        }
    }
    return input;
}

template <class Entry, class Change>
void tryChanges(const std::vector<std::string>& fixtures, Entry entry, Change change, std::uint32_t part = 0,
                int parts = 1) {
    constexpr std::uint32_t seed = 20261224;
    Random random(seed + part); // NOLINT(bugprone-random-generator-seed): tests are deterministic
    for (const std::string& fixture : fixtures)
        entry(bytesOf(fixture));
    for (int i = 0; i < 2000 / parts; ++i) {
        const std::string input = change(fixtures[static_cast<std::size_t>(i) % fixtures.size()], random);
        CAPTURE(i);
        REQUIRE_NOTHROW(entry(bytesOf(input)));
    }
}

} // namespace

TEST_CASE("randomly changed packages are refused or come back whole") {
    tryChanges(fuzz::zipSeeds(), fuzz::zip, changed);
}

TEST_CASE("randomly changed descriptions of a package are refused or come back whole") {
    tryChanges(fuzz::descriptionSeeds(), fuzz::description, changed);
}

TEST_CASE("randomly changed XML is refused or comes back whole") {
    tryChanges(fuzz::xmlSeeds(), fuzz::xml, changed);
}

// Each of these is written and read again too, so they are shared out among test cases that run in parallel.
constexpr int docxParts = 8;

TEMPLATE_TEST_CASE_SIG("randomly changed parts of a .docx file are refused or give a valid document", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    tryChanges(fuzz::docxSeeds(), fuzz::docx, changed, part, docxParts);
}

TEMPLATE_TEST_CASE_SIG("a .docx file with elements and values in wrong places gives a valid document", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    tryChanges(fuzz::docxSeeds(), fuzz::docx, rearranged, part, docxParts);
}

TEST_CASE("randomly changed text files are refused or stay the same") {
    tryChanges(fuzz::textSeeds(), fuzz::text, changed);
}

TEST_CASE("randomly changed Markdown files stay the same once they are written") {
    tryChanges(fuzz::markdownSeeds(), fuzz::markdown, changed);
}

TEST_CASE("randomly changed RTF files are refused or stay the same once they are written") {
    tryChanges(fuzz::rtfSeeds(), fuzz::rtf, changed);
}
