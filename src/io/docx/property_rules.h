#pragma once

#include "core/model/document.h"
#include "core/model/properties.h"
#include "core/style/numbering.h"
#include "core/style/stylesheet.h"
#include "io/docx/prop_element.h"

#include <span>
#include <vector>

namespace de {

// For each element with properties, its children in the order of the schema: what the reader takes from them,
// and where a writer puts them. The children of w:pBdr and its like have tables of their own, for the struct
// of the element around them.

std::span<const ChildRule<RunProps>> runRules(); // w:rPr

std::span<const ChildRule<ParagraphProps>> paragraphRules();       // w:pPr
std::span<const ChildRule<ParagraphProps>> paragraphNumberRules(); // w:numPr
std::span<const ChildRule<ParagraphProps>> paragraphBorderRules(); // w:pBdr
std::span<const ChildRule<std::vector<TabStop>>> tabRules();       // w:tabs

std::span<const ChildRule<std::vector<Emu>>> gridRules();  // w:tblGrid
std::span<const ChildRule<TableProps>> tableRules();       // w:tblPr
std::span<const ChildRule<TableProps>> tableBorderRules(); // w:tblBorders
std::span<const ChildRule<TableProps>> tableMarginRules(); // w:tblCellMar
std::span<const ChildRule<RowProps>> rowRules();           // w:trPr
std::span<const ChildRule<CellProps>> cellRules();         // w:tcPr
std::span<const ChildRule<CellProps>> cellBorderRules();   // w:tcBorders
std::span<const ChildRule<CellProps>> cellMarginRules();   // w:tcMar

std::span<const ChildRule<Style>> styleRules();                 // w:style
std::span<const ChildRule<TablePartStyle>> tablePartRules();    // w:tblStylePr
std::span<const ChildRule<StyleSheet>> styleSheetRules();       // w:styles
std::span<const ChildRule<StyleSheet>> defaultRules();          // w:docDefaults
std::span<const ChildRule<StyleSheet>> defaultRunRules();       // w:rPrDefault
std::span<const ChildRule<StyleSheet>> defaultParagraphRules(); // w:pPrDefault
std::span<const ChildRule<Numbering>> numberingRules();         // w:numbering
std::span<const ChildRule<AbstractNumbering>> abstractRules();  // w:abstractNum
std::span<const ChildRule<NumberingLevel>> levelRules();        // w:lvl
std::span<const ChildRule<NumberingInstance>> instanceRules();  // w:num
std::span<const ChildRule<LevelOverride>> levelOverrideRules(); // w:lvlOverride

std::span<const ChildRule<DocSettings>> documentRules(); // w:document: DocSettings::unknown is about that
std::span<const ChildRule<SectionProps>> sectionRules(); // w:sectPr
std::span<const ChildRule<std::vector<Column>>> columnRules(); // w:cols
std::span<const ChildRule<NoteNumbering>> noteRules();         // w:footnotePr

// All of one element. Nothing gives the empty properties. Tracked changes stay among what is unknown.
Ref<ParagraphProps> readParagraphProps(const XmlElement& element, PartReading& part);
Ref<RunProps> readRunProps(const XmlElement& element, PartReading& part);
// With the tracked change. The same objects for elements with the same XML in one part.
RunLook readRunLook(const XmlElement& element, PartReading& part);
Ref<TableProps> readTableProps(const XmlElement& element, PartReading& part);
Ref<RowProps> readRowProps(const XmlElement& element, PartReading& part);
Ref<CellProps> readCellProps(const XmlElement& element, PartReading& part);
// With its tracked change, and its headers and footers, which become stories.
Ref<SectionProps> readSectionProps(const XmlElement& element, PartReading& part);

// Those of a whole part, with the repairs of SPEC 8.3. Both also tell the DocxReading which styles and lists
// there are; the lists come first.
Numbering readNumbering(const XmlElement& root, PartReading& part);
StyleSheet readStyles(const XmlElement& root, PartReading& part);
// Only what we own. The rest stays in the part, so it is not reported.
DocSettings readSettings(const XmlElement& root, PartReading& part);

} // namespace de
