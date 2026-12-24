#pragma once

#include "app/dialog_fields.h"
#include "core/commands/format.h"
#include "core/commands/props_patch.h"
#include "core/model/document.h"

namespace de {

class FontBox;
class LookPreview;

// Asks how text should look. Changes no document: the caller reads the patch once it is accepted.
class FontDialog : public FieldDialog {
    Q_OBJECT

public:
    // Begins with this look. The document is for the preview.
    FontDialog(const Document& document, const TextLook& look, QWidget* parent = nullptr);

    RunPropsPatch patch() const; // only what the user has changed

private:
    void showSample();

    TextLook look_;
    FontBox* font_;
    NumberField* size_;
    CheckField *bold_, *italic_, *strike_, *caps_, *smallCaps_;
    ValueBox<UnderlineStyle>* underline_;
    ValueBox<VerticalPosition>* position_;
    ColorBox* color_;
    ValueBox<Highlight>* highlight_;
    LookPreview* preview_;
};

} // namespace de
