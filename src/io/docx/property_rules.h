#pragma once

#include "core/model/document.h"
#include "core/model/properties.h"
#include "core/style/numbering.h"
#include "core/style/stylesheet.h"
#include "io/docx/prop_element.h"

#include <span>

namespace de {

// For each element with properties, its children in the order of the schema: what the reader takes from them,
// and where a writer puts them. "Direct" children only; those of w:pBdr and its like have tables of their
// own, for the same struct.

std::span<const ChildRule<RunProps>> runRules();                   // w:rPr
std::span<const ChildRule<ParagraphProps>> paragraphRules();       // w:pPr
std::span<const ChildRule<ParagraphProps>> paragraphNumberRules(); // w:numPr
std::span<const ChildRule<ParagraphProps>> paragraphBorderRules(); // w:pBdr
std::span<const ChildRule<ParagraphProps>> tabRules();             // w:tabs

// All of the element. Runs share objects that are equal; a paragraph look does as well.
RunProps readRunProps(const XmlElement& element, PartReading& part);
ParagraphProps readParagraphProps(const XmlElement& element, PartReading& part);
Ref<RunProps> sharedRunProps(const XmlElement& element, PartReading& part); // none: no properties

} // namespace de
