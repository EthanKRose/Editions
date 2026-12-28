#pragma once

#include "io/rtf/rtf_reading.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace de {

// Internal to the RTF reader: what the words do, in three files.

using RtfWords = std::unordered_map<std::string_view, RtfWord>;
void addTextWords(RtfWords& words);       // characters and paragraphs
void addTableWords(RtfWords& words);      // rows and cells
void addDefinitionWords(RtfWords& words); // fonts, colors, styles and lists

namespace rtf {

using R = RtfReading;
using N = std::optional<int>;
using Place = R::Place;
using LookField = RtfLook::Field;
using ParagraphField = RtfParagraph::Field;

inline constexpr int mostTwips = 22 * 1440;
inline constexpr int mostEdge = 4 * mostTwips; // of cells
inline constexpr int mostHalfPoints = 2 * 1638;
inline constexpr int mostStart = 0x7FFFFFFF;

template <Place place> void enter(R& r, N /*n*/) { r.enter(place); }

// A handler for each word of a table of names, made from its index.
template <template <std::size_t> class Handler, class Names, std::size_t... i>
void addAll(RtfWords& words, const Names& names, std::index_sequence<i...> /*all*/) {
    (words.emplace(names[i].word, &Handler<i>::run), ...);
}

} // namespace rtf

} // namespace de
