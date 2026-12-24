#pragma once

#include "core/commands/find.h"
#include "core/model/document.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace de {

// All matches of a search in one version of a document, and which paragraphs they are in. Immutable once
// shared. Making it takes time in proportion to the document.
struct FoundText {
    struct Place {
        Ref<Paragraph> paragraph;         // null for one in a note, which no page shows yet
        std::size_t first = 0, count = 0; // of its matches in `all`
    };

    std::vector<TextMatch> all; // in the order of findAll()
    std::unordered_map<BlockId, Place> places;

    // As long as `goesOn` holds, which is asked at each paragraph. After that it is of no use.
    FoundText(const Document& document, const TextQuery& query, const std::function<bool()>& goesOn = {});

    std::span<const TextMatch> in(const Place& place) const {
        return std::span(all).subspan(place.first, place.count);
    }
    bool isInNote(const TextMatch& match) const { return !places.at(match.from.block).paragraph; }
    // The index of the match that is exactly this, in either direction.
    std::optional<std::size_t> indexOf(const Selection& selection) const;
};

} // namespace de
