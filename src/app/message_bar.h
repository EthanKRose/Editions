#pragma once

#include <QFrame>

#include <functional>
#include <utility>
#include <vector>

class QHBoxLayout;
class QLabel;
class QPushButton;

namespace de {

// A line above the pages that says something about the document, with buttons. It stays until a button closes
// it or hide() is called. Escape in it goes back to the text.
class MessageBar : public QFrame {
    Q_OBJECT

public:
    using Button = std::pair<QString, std::function<void()>>;

    // The name is for screen readers, such as "About this file".
    explicit MessageBar(const QString& name, QWidget* parent = nullptr);

    // In the place of what it said before.
    void say(const QString& text, const std::vector<Button>& buttons);
    QString text() const;

Q_SIGNALS:
    void left(); // the focus should go to the text

protected:
    void hideEvent(QHideEvent* event) override;

private:
    QLabel* text_;
    QHBoxLayout* row_;
    std::vector<QPushButton*> buttons_;
};

} // namespace de
