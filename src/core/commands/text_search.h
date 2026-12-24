#pragma once

#include "core/commands/find.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Internal to find.cpp and replace.cpp.
namespace de {

// The text of a paragraph as a person sees it. A picture, note or break is an object character in it.
struct SeenText {
    std::u16string text;
    // For each unit the offset in the paragraph of the character, or of the field, that shows it.
    std::vector<std::uint32_t> offsets;
    std::vector<bool> isFixed; // for each unit: it is what a field shows
};

// A match as units of the seen text.
struct SeenMatch {
    std::size_t from = 0, to = 0;
    bool isReplaceable = true;
};
TextMatch matchIn(const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match);

using VisitMatches =
    std::function<void(const Story&, const Paragraph&, const SeenText&, const std::vector<SeenMatch>&)>;
// Calls it for each paragraph with matches, in the order of find.h. Asks at each paragraph whether to go on,
// if there is something to ask, and is false if not.
bool eachMatch(const Document& document, const TextQuery& query, const VisitMatches& visit,
               const std::function<bool()>& goesOn = {});

} // namespace de
