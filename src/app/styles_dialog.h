#pragma once

#include "app/dialog_fields.h"
#include "app/one_step.h"
#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/document.h"

#include <optional>
#include <string>
#include <vector>

class QListWidget;
class QPushButton;

namespace de {

class LookPreview;

// Makes, changes and deletes the paragraph and character styles. Works on a copy of the document: what the
// user has done there is what change() does to the document, once the dialog is accepted.
class StylesDialog : public FieldDialog {
    Q_OBJECT

public:
    // `chosen` is the one to begin with, if there is such a style.
    StylesDialog(const EditContext& context, const StyleId& chosen, QWidget* parent = nullptr);
    void accept() override;

    Result<Transaction> change(const EditContext& context) const { return inOneStep(context, commands_); }

private:
    Ref<Style> current() const; // null if there is none
    void showList(const StyleId& chosen);
    void showStyle(); // in the fields
    // Does it to the copy. If that is refused, it says so and changes nothing.
    bool run(const Command& command, QWidget* field);
    bool changeTo(const Style& style, QWidget* field); // the current one
    bool takeName();
    void create(StyleKind kind);
    void remove();
    void askForFont();
    void askForParagraph();

    Document document_;
    Selection selection_; // stays the same
    std::vector<Command> commands_;
    IdSource ids_;
    QListWidget* list_;
    QLineEdit* name_;
    QComboBox *base_, *next_;
    QPushButton *font_, *paragraph_, *delete_;
    LookPreview* preview_;
};

} // namespace de
