#pragma once

#include "core/base/units.h"

#include <QDialog>
#include <QLocale>
#include <QString>

class QCheckBox;
class QDoubleSpinBox;
class QPlainTextEdit;

namespace de {

// Asks for the size and the alternative text of a picture. Changes no document: the caller reads the answers
// once it is accepted. Its widgets belong to it through Qt's parent-child system.
class ImageDialog : public QDialog {
    Q_OBJECT

public:
    // Lengths are in the unit that is usual in the locale.
    ImageDialog(Emu width, Emu height, const QString& text, const QLocale& locale = QLocale::system(),
                QWidget* parent = nullptr);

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
};

} // namespace de
