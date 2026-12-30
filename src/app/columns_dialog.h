#pragma once

#include "app/dialog_fields.h"
#include "core/commands/sections.h"
#include "core/edit/editor.h"

#include <cstddef>
#include <optional>
#include <vector>

class QTableWidget;

namespace de {

// The columns of the sections with the selection, or of all. It begins with those of the section with the
// caret, or of `section`.
class ColumnsDialog : public FieldDialog {
    Q_OBJECT

public:
    ColumnsDialog(const EditContext& context, std::optional<std::size_t> section, QWidget* parent);
    void accept() override; // or says why the columns cannot be like that

    // As one undo step; no steps if the user has not touched anything.
    Result<Transaction> change(const EditContext& context) const;

private:
    std::vector<Column> equalWidths() const; // of the number and space that are shown
    std::vector<Column> ownWidths() const;   // as the table shows them
    void showWidths();                       // of shown_
    void takeCount();                        // equal columns, if their number is another one now
    void enable();                           // the fields that mean something now

    EditContext context_; // of the time when the dialog was opened
    std::optional<std::size_t> section_;
    SectionColumns now_;        // of the section that is shown
    Emu textWidth_ = 0;         // of that section
    std::vector<Column> shown_; // what the table was filled with, exact
    NumberField *count_ = nullptr, *spacing_ = nullptr;
    CheckField *equal_ = nullptr, *line_ = nullptr;
    QTableWidget* widths_ = nullptr;
    ChoiceBox* scope_ = nullptr;
};

} // namespace de
