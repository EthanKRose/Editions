#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/commands/props_patch.h"
#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace de {

// Sections, their headers and footers, and page breaks (SPEC 4.2, 5.5). See text.h for what holds for all
// commands. A section has a number, from 0, in reading order.

struct SectionEnd {
    BlockId paragraph;       // the last one of the section; 0 for the last section, which the body ends
    Ref<SectionProps> props; // never null
};
// All sections of the body, at least one.
std::vector<SectionEnd> sectionsOf(const Document& document);

// The section of a place: for one in a note that with the reference to it, and for one in a header or footer
// the first that names that. The last section if there is none.
std::size_t sectionAt(const Document& document, Position at);

using SectionPropsPatch = PropsPatch<SectionProps>;
enum class SectionScope : std::uint8_t { Selected, Document };

// Changes the sections that the selection touches, or all. It does not change which headers and footers they
// have: that is for the commands below. The selection stays. Tracked as SPEC 6.4 says.
//
// With the scope Selected, `section` says which one is meant instead. Give it for a place in a header or
// footer that several sections show: the selection does not say on whose page the user is.
Transaction applySectionProps(const EditContext& context, const SectionPropsPatch& patch, SectionScope scope,
                              std::optional<std::size_t> section = {});

// The same with other changes for each section: `changed` gives its new properties.
Transaction applySectionProps(const EditContext& context,
                              const std::function<SectionProps(const SectionProps&)>& changed,
                              SectionScope scope, std::optional<std::size_t> section = {});

// What these sections share, empty where they differ or say nothing. Without headers, footers and notes.
SectionProps sectionLookOf(const EditContext& context, SectionScope scope,
                           std::optional<std::size_t> section = {});

// Whether the document has other headers and footers for even pages. Not tracked.
Transaction setEvenAndOddHeaders(const EditContext& context, bool areDifferent);

// Puts a page break in the place of the selection, with the caret behind it. Refuses a place in a table and
// outside the body.
Result<Transaction> insertPageBreak(const EditContext& context);
// The same for a column. In a section with one column, or in the last one, it ends the page.
Result<Transaction> insertColumnBreak(const EditContext& context);

// Ends the paragraph at the selection as Enter does, but never a list, and with it the section: what comes
// behind it starts as `start` says. The text before keeps the section it had. What follows has the same
// properties, headers and footers, but its page numbers go on. Refuses a place where no section may end: in a
// table, a contents list or an inline content control, and outside the body.
Result<Transaction> insertSectionBreak(const EditContext& context,
                                       SectionStart start = SectionStart::NextPage);

// The most columns of a section, as in Word, and how narrow one may be.
inline constexpr std::uint32_t mostSectionColumns = 45;
inline constexpr Emu narrowestColumn = fromPoints(36);

struct SectionColumns {
    std::uint32_t count = 1;
    std::optional<Emu> spacing = {};  // between columns of equal width; empty: half an inch
    bool hasLine = false;             // between them
    std::vector<Column> unequal = {}; // set: replaces count and spacing; the last one needs no space
};
// Gives the sections that applySectionProps() would change these columns. Not tracked (SPEC 6.4): rejecting
// an older change of a section keeps them. Refuses no or too many columns, and those that do not fit between
// the margins of each of the sections.
Result<Transaction> setColumns(const EditContext& context, const SectionColumns& columns, SectionScope scope,
                               std::optional<std::size_t> section = {});

// The pages of a section that a header or footer is for: First if SectionProps::differentFirstPage is on,
// Even if DocSettings::evenAndOddHeaders is, and Default for all others.
enum class PagePart : std::uint8_t { Default, First, Even };

// The story that the section shows there: its own, or else that of the section before. `kind` is
// StoryKind::Header or StoryKind::Footer. Nothing if there is none, or no such section.
std::optional<StoryId> headerFooterOf(const Document& document, std::size_t section, StoryKind kind,
                                      PagePart part);
// Whether the section shows there what the section before it does.
bool isLinkedToPrevious(const Document& document, std::size_t section, StoryKind kind, PagePart part);

struct HeaderFooterEdit {
    StoryId story;           // in the document after the transaction
    Transaction transaction; // puts the caret at the start of the story; no steps if the section has its own
};
// Gives the section a story of its own there, if it has none: a copy of the one it shows, as if all tracked
// changes in that were accepted, or a new one with an empty paragraph in the style named "header" or
// "footer". The next sections go on showing what this one does as far as they are linked. Not tracked.
//
// To edit a linked story without making a copy, only select it: headerFooterOf() names it.
Result<HeaderFooterEdit> editHeaderFooter(const EditContext& context, std::size_t section, StoryKind kind,
                                          PagePart part);
// Lets the section show what the one before it does, and the first section nothing. Goes for the next
// sections too as far as they are linked. A story that no section names any more is removed, and a selection
// in it goes to the story that is shown now, or to the start of the body. Not tracked.
Result<Transaction> linkHeaderFooter(const EditContext& context, std::size_t section, StoryKind kind,
                                     PagePart part);

} // namespace de
