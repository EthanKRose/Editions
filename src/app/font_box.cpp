#include "app/font_box.h"

#include <QFocusEvent>
#include <QFontDatabase>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QStringList>

namespace de {

FontBox::FontBox(QWidget* parent) : QComboBox(parent) {
    setEditable(true);
    setInsertPolicy(QComboBox::NoInsert);
    setAccessibleName(tr("Font"));
    lineEdit()->setMaxLength(100);
}

void FontBox::fill() {
    if (count() > 0)
        return;
    const QString shown = currentText();
    const QSignalBlocker noSignals(this);
    QStringList names;
    for (const QString& each : QFontDatabase::families())
        if (!QFontDatabase::isPrivateFamily(each))
            names += each;
    addItems(names);
    setCurrentIndex(findText(shown, Qt::MatchFixedString));
    setEditText(shown);
}

void FontBox::showPopup() {
    fill();
    QComboBox::showPopup();
}

void FontBox::focusInEvent(QFocusEvent* event) {
    fill();
    QComboBox::focusInEvent(event);
}

} // namespace de
