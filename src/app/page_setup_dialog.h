#pragma once

#include "app/dialog_fields.h"
#include "core/commands/sections.h"
#include "core/edit/editor.h"

#include <cstddef>
#include <optional>
#include <utility>

namespace de {

// The size, the direction and the margins of the pages: of the sections with the selection, or of all.
class PageSetupDialog : public FieldDialog {
    Q_OBJECT

public:
    // `section`: the one that is meant, if the selection does not say it (see applySectionProps()).
    PageSetupDialog(const EditContext& context, std::optional<std::size_t> section, QWidget* parent);
    void accept() override; // or says why the pages cannot be like that

    // What the user has changed, as one undo step.
    Transaction change(const EditContext& context) const;

private:
    using Size = std::pair<Emu, Emu>; // width and height
    struct Length {                   // a margin, or the distance of a header
        std::optional<Emu> SectionProps::* which;
        NumberField* field;
    };

    Length addLength(const QString& name, std::optional<Emu> SectionProps::* which);
    std::optional<Size> size() const; // empty: mixed or not right
    void choosePaper();
    void turn();
    void showSize(const Size& size); // in the fields
    void showPaper();                // of the size in the fields, and the direction
    SectionScope scope() const;
    SectionPropsPatch patch() const;

    EditContext context_; // of the time when the dialog was opened
    std::optional<std::size_t> section_;
    SectionProps look_;
    ChoiceBox *scope_ = nullptr, *paper_ = nullptr, *direction_ = nullptr;
    NumberField *width_ = nullptr, *height_ = nullptr;
    std::optional<Size> exact_; // of what the fields show rounded
    bool isSizeChosen_ = false;
    std::vector<Length> lengths_;
};

} // namespace de
