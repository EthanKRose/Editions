#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Internal to the reader and the writer of Markdown: what a file has beside its text.

// How long the front matter at the start of a file is: from a line ---, without an empty line behind it, to
// the next line --- or ..., with the empty lines behind that. 0: there is none.
std::size_t frontMatterIn(std::string_view file);

// Which markup of other programs a line of a paragraph begins, if a save changes it by joining the lines: a
// footnote, an alert, a block between ::: or a formula. Null: none.
const char16_t* foreignBlock(std::string_view line);
// Whether the line has a formula between dollar signs that reading or a save changes.
bool changesFormula(std::string_view line);

// Finds the definitions of links, as in "[a]: address", which md4c does not tell about. The source must
// outlive it.
class LinkDefinitions {
public:
    explicit LinkDefinitions(std::string_view source);

    // What md4c gives to its callbacks; only what points into the source counts.
    void sawText(std::string_view text) { mark(text, &Line::isText); }
    void sawAddress(std::string_view address) { mark(address, &Line::isUsed); }

    // After reading: those that nothing uses, each on lines of its own. `isComplete` is false if some cannot
    // be kept.
    std::string unused(bool& isComplete) const;
    // Whether one of a footnote was taken for that of a link.
    bool isNoteUsed() const;

private:
    struct Line { // one that begins like a definition
        std::size_t start = 0, end = 0;
        bool isText = false, isUsed = false;
    };
    void mark(std::string_view piece, bool Line::* as);

    std::string_view source_;
    std::vector<Line> lines_; // by their place
};

} // namespace de
