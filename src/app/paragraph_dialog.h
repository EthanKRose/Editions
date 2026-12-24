#pragma once

#include "app/dialog_fields.h"
#include "core/base/result.h"
#include "core/commands/format.h"
#include "core/commands/props_patch.h"
#include "core/edit/editor.h"
#include "core/model/document.h"

#include <optional>

namespace de {

class BordersPage;
class LookPreview;
class TabStopsPage;

// Asks for the indents, spacing, tab stops, borders and shading of paragraphs. Changes no document: the
// caller uses the answers once it is accepted. They have only what the user has changed.
class ParagraphDialog : public FieldDialog {
    Q_OBJECT

public:
    // Begins with this look. The document is for the preview.
    ParagraphDialog(const Document& document, const TextLook& look, QWidget* parent = nullptr);
    void accept() override;

    Result<Transaction> change(const EditContext& context) const; // for what is selected
    ParagraphProps applied(const ParagraphProps& props) const;    // to those of a style

private:
    QWidget* makeSpacing();
    void showSample();
    ParagraphPropsPatch patch() const; // but for the side, the tab stops and parts of mixed borders
    Transaction changeMixedBorders(const EditContext& context) const;
    std::optional<PageSide> side() const;

    TextLook look_;
    ChoiceBox* alignment_ = nullptr;
    NumberField *before_ = nullptr, *after_ = nullptr, *firstLine_ = nullptr; // indents
    NumberField *above_ = nullptr, *below_ = nullptr;
    CheckField* isTight_ = nullptr;
    ChoiceBox* rule_ = nullptr;
    NumberField* spacing_ = nullptr;
    CheckField *keepsNext_ = nullptr, *keepsLines_ = nullptr, *startsPage_ = nullptr, *keepsPairs_ = nullptr;
    TabStopsPage* tabs_ = nullptr;
    BordersPage* borders_ = nullptr;
    LookPreview* preview_ = nullptr;
};

} // namespace de
