#pragma once

#include "app/dialog_fields.h"
#include "core/base/result.h"
#include "core/commands/cell_borders.h"
#include "core/commands/table_format.h"
#include "core/commands/tables.h"
#include "core/edit/editor.h"

#include <array>
#include <optional>
#include <vector>

namespace de {

class BordersPage;

// The table with the selection, and the rows, columns and cells of it that are touched.
class TableDialog : public FieldDialog {
    Q_OBJECT

public:
    // Only with the selection in a table, which is `area`. Its columns are shown as wide as `columns` says.
    TableDialog(const EditContext& context, const TableArea& area, std::vector<Emu> columns, QWidget* parent);

    // What the user has changed, as one undo step.
    Result<Transaction> change(const EditContext& context) const;

private:
    QWidget* makeTable();
    QWidget* makeRows();
    QWidget* makeCells();
    BordersPage* makeBorders(const AreaBorders& now);
    std::array<std::optional<Border> AreaBorders::*, 6> lines() const;
    std::vector<Emu> widths() const; // of all columns, or none if the user has not changed them

    TableArea area_;
    TableAreaLook look_;
    bool isRightToLeft_;
    std::vector<Emu> columns_, least_; // widths as they are, and as they may be
    NumberField *width_ = nullptr, *columnWidth_ = nullptr, *height_ = nullptr;
    ChoiceBox* alignment_ = nullptr;
    ValueBox<HeightRule>* rule_ = nullptr;
    CheckField *splits_ = nullptr, *repeats_ = nullptr;
    ValueBox<VerticalAlignment>* vertical_ = nullptr;
    BordersPage* borders_ = nullptr;
};

} // namespace de
