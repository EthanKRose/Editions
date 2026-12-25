#pragma once

#include <cstddef>
#include <cstdint>

namespace de {

// Of one picture, which is one media part of a document.
inline constexpr std::size_t mostImageBytes = std::size_t{256} * 1024 * 1024;

// How far commands and importers let a document grow (SPEC 5.5, 8.6). Whoever nests blocks, adds columns or
// inserts an image checks it at that moment and refuses. A plain value.
struct DocumentLimits {
    std::size_t blocks =
        1'000'000; // of all stories: paragraphs, tables, rows, cells, wrappers, opaque blocks
    std::size_t inlines = 5'000'000; // of all stories: runs, objects in the text, and marks of changes
    std::size_t blockNesting = 32;   // tables, content controls and contents lists inside one another
    std::size_t fieldNesting = 32;   // fields in the saved results of others
    std::size_t styleChain = 64;     // styles that are based on one another
    std::size_t tableColumns = 1024;
    std::uint64_t imagePixels = 100'000'000; // width times height
    // Plain text from the clipboard, which no file limit holds back: units, those of one paragraph, and
    // paragraphs.
    std::size_t pastedText = 2'000'000;
    std::size_t pastedParagraph = 200'000;
    std::size_t pastedParagraphs = 200'000;
    std::size_t replacedText = 20'000'000; // units that one "replace all" adds
};

} // namespace de
