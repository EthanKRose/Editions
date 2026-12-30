#pragma once

#include "app/dialog_fields.h"
#include "core/base/result.h"
#include "core/base/units.h"
#include "core/commands/images.h"
#include "core/edit/editor.h"
#include "core/model/inline.h"

#include <QDialog>
#include <QLocale>
#include <QString>

#include <optional>

class QCheckBox;
class QDoubleSpinBox;
class QPlainTextEdit;

namespace de {

// Asks for the size, the alternative text, the wrapping and the position of a picture. Changes no document:
// the caller runs change() once it is accepted. Its widgets belong to it through Qt's parent-child system.
class ImageDialog : public FieldDialog {
    Q_OBJECT

public:
    // Lengths are in the unit that is usual in the locale.
    ImageDialog(Emu width, Emu height, const QString& text, const QLocale& locale = QLocale::system(),
                QWidget* parent = nullptr, const ImageLayout& layout = {});

    // For the selected picture, what the user has changed, as one undo step. `place` is where it is on the
    // page, see wrapImage().
    Result<Transaction> change(const EditContext& context, const std::optional<ImagePlace>& place = {}) const;

    // Exactly those that were given, as long as nobody has changed them.
    Emu imageWidth() const { return width_; }
    Emu imageHeight() const { return height_; }
    QString text() const;

private:
    void lock(); // or not, with the proportions of now
    void resizeTo(bool isWidth, double value);

    Emu width_, height_;
    double unit_;      // in Emu
    double ratio_ = 0; // the height for a width of 1; 0: they are independent
    QDoubleSpinBox* across_;
    QDoubleSpinBox* down_;
    QCheckBox* lock_;
    QPlainTextEdit* text_;
    ChoiceBox* wrap_ = nullptr; // the first one is "in the line", then the modes
    NumberField *fromLeft_ = nullptr, *fromTop_ = nullptr;
};

} // namespace de
