#pragma once

#include "app/dialog_fields.h"
#include "core/commands/sections.h"
#include "core/edit/editor.h"

#include <cstddef>
#include <cstdint>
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
    struct Length { // a margin, or the distance of a header
        std::optional<Emu> SectionProps::* which;
        NumberField* field;
    };

    Length addLength(const QString& name, std::optional<Emu> SectionProps::* which);
    // What the user does to the size, in this order, to that of each section.
    struct SizeStep {
        enum class Kind : std::uint8_t { Width, Height, Turn } kind = Kind::Turn;
        Emu length = 0;           // of Width and Height
        bool isLandscape = false; // of Turn
    };

    // The common size after what the user did. A side is empty as long as it is mixed.
    std::pair<std::optional<Emu>, std::optional<Emu>> size() const;
    void choosePaper();
    void turn();
    void takeLength(SizeStep::Kind kind, const NumberField& field); // that was typed
    void showSize();                                                // in the fields
    void showPaper();                                               // of the size, and the direction
    SectionScope scope() const;
    SectionProps changed(SectionProps section) const;

    EditContext context_; // of the time when the dialog was opened
    std::optional<std::size_t> section_;
    SectionProps look_;
    ChoiceBox *scope_ = nullptr, *paper_ = nullptr, *direction_ = nullptr;
    NumberField *width_ = nullptr, *height_ = nullptr;
    std::vector<SizeStep> sizeSteps_;
    std::vector<Length> lengths_;
};

} // namespace de
