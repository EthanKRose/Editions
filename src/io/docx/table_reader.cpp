#include "core/commands/tables.h"
#include "io/docx/property_rules.h"
#include "io/docx/revision_reader.h"
#include "io/docx/story_reader.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace de {

namespace {

std::uint64_t spanOf(const Cell& cell) { return std::max(cell.props->gridSpan.value_or(1), 1U); }

// Whether older files hide the cell behind the one before it: w:hMerge without "restart".
struct HorizontalMerge {
    bool starts = false, goesOn = false;
};
HorizontalMerge mergeOf(const XmlElement& cell) {
    const XmlElement props = cell.child(wordUri, "tcPr");
    const XmlElement merge = props ? props.child(wordUri, "hMerge") : XmlElement();
    if (!merge)
        return {};
    const bool starts = merge.attribute(wordUri, "val") == "restart";
    return {starts, !starts};
}

// Whether all that is in the cell is one paragraph with nothing in it.
bool isEmpty(const XmlElement& cell) {
    std::size_t paragraphs = 0;
    for (XmlElement child = cell.firstChild(); child; child = child.next()) {
        if (child.is(wordUri, "tcPr"))
            continue;
        if (!child.is(wordUri, "p"))
            return false;
        ++paragraphs;
        for (XmlElement inside = child.firstChild(); inside; inside = inside.next())
            if (!inside.is(wordUri, "pPr"))
                return false;
    }
    return paragraphs <= 1;
}

} // namespace

Block StoryReader::readTable(const XmlElement& element, Place place) {
    checkDepth(place.depth + 1);
    reportAttributes(element, document_);
    Table table;
    table.id = document_.newBlock();
    const XmlElement look = element.child(wordUri, "tblPr");
    TableProps props = *readProps(look, part_, tableRules(), {"tblPrChange"});
    table.propsChange = readChange(look, "tblPrChange", part_, tableRules());
    if (const XmlElement grid = element.child(wordUri, "tblGrid")) {
        PropElement columns(grid, part_, props.unknown, "w:tblGrid");
        columns.children(gridRules(), table.grid);
        columns.finish();
    }
    table.props = std::make_shared<const TableProps>(std::move(props));

    TableParts parts{{place.depth + 1, false}, {}, {}};
    readRows(childrenOf(element), parts, element);
    if (parts.rows.empty())
        return opaqueBlock(element);
    table.rows = std::move(parts.rows);
    return repaired(std::move(table));
}

Ref<Table> StoryReader::repaired(Table table) {
    // Before the repair makes a column for each number in the file.
    const std::size_t mostColumns = document_.limits.document.tableColumns;
    std::uint64_t width = table.grid.size();
    for (const Ref<Row>& row : table.rows) {
        std::uint64_t used =
            std::uint64_t{row->props->gridBefore.value_or(0)} + row->props->gridAfter.value_or(0);
        for (const Ref<Cell>& cell : row->cells)
            used += spanOf(*cell);
        width = std::max(width, used);
    }
    if (width > mostColumns)
        document_.refuse("columns of a table", mostColumns);
    document_.gridColumns += static_cast<std::size_t>(width);
    if (document_.gridColumns > document_.limits.xmlNodes) // as if each had an element of its own
        document_.refuse("columns of all tables", document_.limits.xmlNodes);

    const auto before = std::make_shared<const Table>(std::move(table));
    Ref<Table> result = repairTable(before);
    if (result == before)
        return result;
    const auto report = [&](std::string_view name) {
        document_.add(LossSeverity::Approximated, LossCode::Repaired, name);
    };
    if (result->grid.size() != before->grid.size())
        report("w:tblGrid");
    for (std::size_t row = 0; row < result->rows.size(); ++row) {
        for (std::size_t i = 0; i < result->rows[row]->cells.size(); ++i) {
            const CellProps& old = *before->rows[row]->cells[i]->props;
            const CellProps& now = *result->rows[row]->cells[i]->props;
            if (old.verticalMerge != now.verticalMerge)
                report("w:vMerge");
            if (old.gridSpan != now.gridSpan)
                report("w:gridSpan");
        }
    }
    return result;
}

// All that wraps around rows or cells: read() gets what is in it, and `count` says how many of them there
// are.
template <class Read, class Count>
void StoryReader::readShell(const XmlElement& element, std::vector<Ref<OpaqueXml>>& shells, const Read& read,
                            const Count& count) {
    checkDepth(shells.size() + 1);
    const WrapperParts parts = partsOf(element);
    const auto shell = std::make_shared<OpaqueXml>(); // held by what is in it before it is known itself
    shells.push_back(shell);
    const std::size_t before = count();
    read(parts.children);
    shells.pop_back();
    if (count() == before)
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, element.name());
    else
        *shell = shellOf(element, parts, part_);
}

// What is neither a row nor a cell.
void StoryReader::readBetween(const XmlElement& element) {
    if (isMarker(element))
        readMarker(element, true);
    else if (!isPassing(element))
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, element.name());
}

void StoryReader::readRows(const std::vector<XmlElement>& elements, TableParts& table,
                           const XmlElement& owner) {
    std::size_t props = 0;
    std::size_t grids = 0;
    for (const XmlElement& element : elements) {
        document_.checkStop();
        const bool isProps = element.is(wordUri, "tblPr");
        const bool isGrid = element.is(wordUri, "tblGrid");
        if (element.is(wordUri, "tr"))
            readRow(element, table);
        else if (isWrapper(element, false))
            readShell(
                element, table.shells,
                [&](const std::vector<XmlElement>& inside) { readRows(inside, table, element); },
                [&] { return table.rows.size(); });
        else if (!(isProps && owner.is(wordUri, "tbl") && ++props == 1) &&
                 !(isGrid && owner.is(wordUri, "tbl") && ++grids == 1))
            readBetween(element);
    }
}

void StoryReader::readRow(const XmlElement& element, TableParts& table) {
    reportAttributes(element, document_);
    Row row;
    row.id = document_.newBlock();
    row.shells = table.shells;
    const XmlElement look = element.child(wordUri, "trPr");
    row.props = readProps(look, part_, rowRules(), {"ins", "del", "trPrChange"});
    row.propsChange = readChange(look, "trPrChange", part_, rowRules());
    row.marks = readMarks(look, "ins", "del");
    if (const XmlElement exception = element.child(wordUri, "tblPrEx")) {
        RowProps props = *row.props;
        props.unknown.elements.push_back(opaqueOf(exception, part_));
        document_.add(LossSeverity::Preserved, LossCode::NotShown, exception.name());
        row.props = std::make_shared<const RowProps>(std::move(props));
    }
    RowParts parts{table.inCell, {}, {}, false};
    readCells(childrenOf(element), parts, element);
    if (parts.cells.empty()) {
        document_.add(LossSeverity::Approximated, LossCode::Repaired, element.name());
        return;
    }
    for (Cell& cell : parts.cells)
        row.cells.push_back(std::make_shared<const Cell>(std::move(cell)));
    table.rows.push_back(std::make_shared<const Row>(std::move(row)));
}

void StoryReader::readCells(const std::vector<XmlElement>& elements, RowParts& row, const XmlElement& owner) {
    std::size_t props = 0;
    std::size_t exceptions = 0;
    for (const XmlElement& element : elements) {
        const bool isProps = element.is(wordUri, "trPr");
        const bool isException = element.is(wordUri, "tblPrEx");
        if (element.is(wordUri, "tc"))
            readCell(element, row);
        else if (isWrapper(element, false))
            readShell(
                element, row.shells,
                [&](const std::vector<XmlElement>& inside) { readCells(inside, row, element); },
                [&] { return row.cells.size(); });
        else if (!(isProps && owner.is(wordUri, "tr") && ++props == 1) &&
                 !(isException && owner.is(wordUri, "tr") && ++exceptions == 1))
            readBetween(element);
    }
}

void StoryReader::readCell(const XmlElement& element, RowParts& row) {
    document_.checkStop();
    reportAttributes(element, document_);
    const HorizontalMerge merge = mergeOf(element);
    const bool joins = merge.goesOn && row.isMerging;
    row.isMerging = merge.starts || joins;
    // A part of the cell before it. What it holds was hidden, and is put behind the text of that cell.
    const bool isHidden = joins && isEmpty(element);
    if (merge.goesOn && !isHidden)
        document_.add(LossSeverity::Approximated, LossCode::Repaired, "w:hMerge");
    if (isHidden) {
        for (const XmlElement& child : childrenOf(element)) {
            if (!child.is(wordUri, "p"))
                continue;
            reportAttributes(child, document_);
            const ParagraphLook look = readLook(child.child(wordUri, "pPr"), row.inCell);
            reportUnknown(look.props->unknown, document_);
            reportUnknown(look.mark->unknown, document_);
            if (look.change || readParagraphEnd(child))
                document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:hMerge w:pPrChange");
        }
    }

    Cell cell;
    if (!joins)
        cell.id = document_.newBlock();
    const XmlElement look = element.child(wordUri, "tcPr");
    cell.props = readProps(look, part_, cellRules(), {"cellIns", "cellDel", "tcPrChange"});
    cell.propsChange = readChange(look, "tcPrChange", part_, cellRules());
    cell.marks = readMarks(look, "cellIns", "cellDel");
    cell.shells = row.shells;
    std::vector<Block> blocks;
    if (!isHidden) {
        std::vector<XmlElement> inside = childrenOf(element);
        // Kept as something unknown, a second w:tcPr would be the first of a cell that has nothing to write.
        for (std::size_t more = std::erase_if(inside, [](const auto& e) { return e.is(wordUri, "tcPr"); });
             more > 1; --more)
            document_.add(LossSeverity::Approximated, LossCode::Repeated, "w:tcPr");
        blocks = readBlocks(inside, row.inCell, element);
    }
    if (!joins) {
        cell.children = BlockList(blocks);
        row.cells.push_back(std::move(cell));
        return;
    }

    reportUnknown(cell.props->unknown, document_); // the one before it has its own
    if (cell.marks || cell.propsChange)
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:hMerge w:tcPrChange");
    Cell& first = row.cells.back();
    if (cell.shells != first.shells) // what wraps around one of the two only
        document_.add(LossSeverity::Lost, LossCode::UnknownElement, "w:hMerge");
    CellProps props = *first.props;
    const std::uint64_t span = spanOf(first) + spanOf(cell);
    if (span > document_.limits.document.tableColumns)
        document_.refuse("columns of a table", document_.limits.document.tableColumns);
    props.gridSpan = static_cast<std::uint32_t>(span);
    const auto& width = cell.props->width;
    if (props.width && width && props.width->kind == width->kind)
        props.width->value += width->value;
    first.props = std::make_shared<const CellProps>(std::move(props));
    first.children = first.children.insert(first.children.size(), blocks);
}

} // namespace de
