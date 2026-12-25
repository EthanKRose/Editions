#include "io/docx/story_writer.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

namespace {

// What the reader puts among the properties, although it is beside their element.
constexpr std::string_view gridPath = "w:tblGrid";

ChildPlace placeInTable(std::string_view name) {
    return name == "tblGrid" ? ChildPlace{0, true, false} : ChildPlace{1, false, true};
}

bool isNamed(const OpaqueXml& kept, std::string_view name) {
    const std::string_view xml(kept.xml);
    const std::string_view tag = xml.substr(0, std::min(xml.find_first_of(" \t\r\n/>"), xml.size()));
    return tag.substr(tag.find(':') + 1) == name; // npos + 1 is 0
}

// Takes what belongs to another element out of the kept content of the properties, if there is anything.
template <class P, class IsElement, class IsPath>
UnknownProps takenOut(Ref<P>& props, const IsElement& isElement, const IsPath& isPath) {
    UnknownProps taken;
    if (std::ranges::none_of(props->unknown.elements, isElement) &&
        std::ranges::none_of(props->unknown.attributes, isPath))
        return taken;
    P rest = *props;
    std::ranges::copy_if(props->unknown.elements, std::back_inserter(taken.elements), isElement);
    std::ranges::copy_if(props->unknown.attributes, std::back_inserter(taken.attributes), isPath);
    std::erase_if(rest.unknown.elements, isElement);
    std::erase_if(rest.unknown.attributes, isPath);
    props = std::make_shared<const P>(std::move(rest));
    return taken;
}

// The old properties with the merged cells of now: those are not tracked, and a rejected change leaves them.
template <class P, class... Fields>
Ref<PropsChange<P>> withMergesOf(const Ref<P>& now, const Ref<PropsChange<P>>& change, Fields... fields) {
    if (!change || ((change->old.get()->*fields == now.get()->*fields) && ...))
        return change;
    P old = *change->old;
    ((old.*fields = now.get()->*fields), ...);
    return std::make_shared<const PropsChange<P>>(
        PropsChange<P>{change->info, std::make_shared<const P>(std::move(old))});
}

} // namespace

void StoryWriter::writeTable(const Table& table) {
    Ref<TableProps> props = table.props;
    const UnknownProps ofGrid = takenOut(
        props, [](const OpaqueXml& each) { return isNamed(each, "tblGrid"); },
        [](const UnknownAttribute& each) { return each.element.starts_with(gridPath); });
    out_.start("w:tbl");
    part_.writeProps<TableProps, &tableRules>("tblPr", props, table.propsChange, [] {}, [] {}, true);
    PropDraft around(document_.props, "tbl", &placeInTable);
    PropDraft& grid = around.add("tblGrid", &placeIn<&gridRules>);
    grid.set();
    grid.children(gridRules(), table.grid);
    around.addKept(ofGrid, [](const PropDraft&) { return true; }); // the widths are as they were read
    around.writeChildren(out_, [this](const OpaqueXml& kept) { return part_.xmlOf(kept); });
    std::vector<Ref<OpaqueXml>> shells;
    for (const Ref<Row>& row : table.rows) {
        document_.checkStop();
        setShells(shells, row->shells);
        writeRow(*row);
    }
    setShells(shells, {});
    out_.end();
}

// Neighbours with the same shells are in one content control.
void StoryWriter::setShells(std::vector<Ref<OpaqueXml>>& open, const std::vector<Ref<OpaqueXml>>& wanted) {
    const auto same = static_cast<std::size_t>(std::ranges::mismatch(open, wanted).in1 - open.begin());
    for (; open.size() > same; open.pop_back())
        part_.endShell();
    for (; open.size() < wanted.size(); open.push_back(wanted[open.size()]))
        part_.startShell(*wanted[open.size()]);
}

void StoryWriter::writeRow(const Row& row) {
    Ref<RowProps> props = row.props;
    const UnknownProps exceptions = takenOut(
        props, [](const OpaqueXml& each) { return isNamed(each, "tblPrEx"); },
        [](const UnknownAttribute& /*each*/) { return false; });
    out_.start("w:tr");
    for (const OpaqueXml& each : exceptions.elements)
        part_.raw(each);
    part_.writeProps<RowProps, &rowRules>(
        "trPr", props, withMergesOf(props, row.propsChange, &RowProps::gridBefore, &RowProps::gridAfter),
        [] {}, [&] { writeMarks(row.marks, "w:ins", "w:del"); });
    std::vector<Ref<OpaqueXml>> shells;
    for (const Ref<Cell>& cell : row.cells) {
        setShells(shells, cell->shells);
        writeCell(*cell);
    }
    setShells(shells, {});
    out_.end();
}

void StoryWriter::writeCell(const Cell& cell) {
    Ref<RevisionMarks> marks = cell.marks;
    if (marks && marks->inserted && marks->deleted) { // the schema has a place for one (CT_TcPrInner)
        document_.add(LossSeverity::Approximated, LossCode::UnsupportedValue, "w:cellIns w:cellDel");
        marks = std::make_shared<const RevisionMarks>(RevisionMarks{{}, marks->deleted, {}});
    }
    out_.start("w:tc");
    part_.writeProps<CellProps, &cellRules>(
        "tcPr", cell.props,
        withMergesOf(cell.props, cell.propsChange, &CellProps::gridSpan, &CellProps::verticalMerge), [] {},
        [&] { writeMarks(marks, "w:cellIns", "w:cellDel"); });
    write(cell.children);
    out_.end();
}

} // namespace de
