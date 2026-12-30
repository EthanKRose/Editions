#pragma once

#include "property/start_document.h"
#include "support/columns.h"
#include "support/floats.h"
#include "support/headers.h"
#include "support/notes.h"
#include "support/pages.h"
#include "support/random_tables.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <random>
#include <string>

// Random documents in which sections, columns, footnotes, merged cells, headers and pictures meet.
namespace de::test {

// With all of them.
inline Document mixedDocument(std::uint32_t seed, std::mt19937& random) {
    Document result = withLayout(property::startDocument(seed), random);
    result = withRandomColumns(onWidePages(withMergedTables(result, random), random), random);
    result = withRandomNotes(withRandomHeaders(result, random), random);
    return withRandomFloats(result, 2, random);
}

// The document after an edit of one of these kinds, or of the text.
inline Document withMixedChange(const Document& document, std::mt19937& random) {
    const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
    switch (pick(8)) {
    case 0:
        return withChangedTable(document, random);
    case 1:
        return withChangedNotes(document, random);
    case 2:
        return withOtherColumns(document, random);
    case 3:
        return onWidePages(document, random);
    case 4: { // text
        const Paragraphs all = paragraphsOf(document);
        auto one = all.begin();
        std::advance(one, pick(all.size()));
        const std::u16string added(1 + pick(60), pick(5) == 0 ? u'\n' : u'd');
        return withBody(document, withParagraph(body(document), one->first, [&](Paragraph& each) {
                            each.text += added;
                            if (each.runs.empty())
                                each.runs = p(added).runs;
                            else
                                each.runs.back().end += static_cast<std::uint32_t>(added.size());
                        }));
    }
    default:
        return withRandomFloats(document, 8, random);
    }
}

} // namespace de::test
