#pragma once

#include <QComboBox>

class QFocusEvent;

namespace de {

// A field for the name of a font, with a list of those that are installed. The list comes with the first
// focus, because asking the system for it takes long. Names are shown in the font of the window: to load
// every font takes seconds. A name that is not installed is taken as well: another computer may have it.
class FontBox : public QComboBox {
    Q_OBJECT

public:
    explicit FontBox(QWidget* parent = nullptr);

    void showPopup() override;

protected:
    void focusInEvent(QFocusEvent* event) override;

private:
    void fill();
};

} // namespace de
