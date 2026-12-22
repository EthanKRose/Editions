#pragma once

#include "core/model/ids.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Named styles with their .docx IDs and names (SPEC 4.4). Data only. Equality is deep.

enum class StyleKind : std::uint8_t { Paragraph, Character, Table, Numbering };

enum class TablePart : std::uint8_t {
    WholeTable,
    FirstRow,
    LastRow,
    FirstColumn,
    LastColumn,
    OddRows,
    EvenRows,
    OddColumns,
    EvenColumns,
    TopLeftCell,
    TopRightCell,
    BottomLeftCell,
    BottomRightCell
};

// Formatting that a table style gives to one part of the table.
struct TablePartStyle {
    TablePart part = TablePart::WholeTable;
    Ref<ParagraphProps> paragraph = emptyOf<ParagraphProps>();
    Ref<RunProps> run = emptyOf<RunProps>();
    Ref<TableProps> table = emptyOf<TableProps>();
    Ref<RowProps> row = emptyOf<RowProps>();
    Ref<CellProps> cell = emptyOf<CellProps>();
    UnknownProps unknown;
};
bool operator==(const TablePartStyle&, const TablePartStyle&);

struct Style {
    StyleId id;
    StyleKind kind = StyleKind::Paragraph;
    std::u16string name;
    std::optional<StyleId> basedOn, next;
    std::optional<StyleId> link; // the character style paired with a paragraph style, and back
    bool isDefault = false;      // of its kind
    bool custom = false;         // made by a user
    bool hidden = false;
    bool quickStyle = false; // offered in the style gallery
    std::optional<std::int32_t> priority;
    Ref<ParagraphProps> paragraph = emptyOf<ParagraphProps>();
    Ref<RunProps> run = emptyOf<RunProps>();
    Ref<TableProps> table = emptyOf<TableProps>();
    Ref<RowProps> row = emptyOf<RowProps>();
    Ref<CellProps> cell = emptyOf<CellProps>();
    std::vector<TablePartStyle> parts;
    UnknownProps unknown;
};
bool operator==(const Style&, const Style&);

struct StyleSheet {
    Ref<ParagraphProps> defaultParagraph = emptyOf<ParagraphProps>(); // document defaults, below every style
    Ref<RunProps> defaultRun = emptyOf<RunProps>();
    std::vector<Ref<Style>> styles; // in file order
    UnknownProps unknown;           // latent styles

    Ref<Style> find(std::string_view id) const; // null if there is none. Linear.
};
bool operator==(const StyleSheet&, const StyleSheet&);

} // namespace de
