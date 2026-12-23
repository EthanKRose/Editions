#include "core/commands/table_format.h"
#include "core/commands/tables.h"
#include "property/command_tools.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace de::test::property {

namespace {

// --- Tables

void formatTable(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, TablePropsPatch>> patches{
        {"centre", TablePropsPatch().set(&TableProps::alignment, Alignment::Center)},
        {"no alignment", TablePropsPatch().clear(&TableProps::alignment)},
        {"border", TablePropsPatch().set(&TableProps::borderTop, Border{BorderStyle::Double, 8, 0, {}})}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyTableProps(session.editor.context(), patch));
}

void formatRows(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, RowPropsPatch>> patches{
        {"header", RowPropsPatch().set(&RowProps::repeatAsHeader, true)},
        {"no header", RowPropsPatch().clear(&RowProps::repeatAsHeader)},
        {"in one piece", RowPropsPatch().set(&RowProps::cantSplit, true)}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyRowProps(session.editor.context(), patch));
}

void formatCells(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, CellPropsPatch>> patches{
        {"grey",
         CellPropsPatch().set(&CellProps::shading, Shading{ShadingPattern::Clear, 0, {}, {false, 0x808080}})},
        {"no shading", CellPropsPatch().clear(&CellProps::shading)},
        {"bottom", CellPropsPatch().set(&CellProps::verticalAlignment, VerticalAlignment::Bottom)}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyCellProps(session.editor.context(), patch));
}

// Not tracked, unlike the rest of a table's formatting: rejecting never touches widths.
void resizeTable(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const TableWidth width{WidthKind::Percent, static_cast<Emu>(1000 * (1 + choices.pick(2, 5)))};
    session.run(applyTableProps(session.editor.context(), TablePropsPatch().set(&TableProps::width, width)));
}

void dragColumns(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const EditContext context = session.editor.context();
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return;
    std::vector<Emu> widths(area->table->grid.size());
    for (Emu& width : widths)
        width = fromPoints(static_cast<double>(1 + choices.pick(2, 200)));
    session.run(setColumnWidths(context, widths));
}

} // namespace

std::vector<EditCommand> layoutCommands() {
    return {{"format a table", 3, formatTable},
            {"format rows", 3, formatRows},
            {"format cells", 3, formatCells},
            {"table width", 3, resizeTable},
            {"column widths", 3, dragColumns}};
}

} // namespace de::test::property
