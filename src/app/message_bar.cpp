#include "app/message_bar.h"

#include <QAccessible>
#include <QAccessibleAnnouncementEvent>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>

namespace de {

MessageBar::MessageBar(const QString& name, QWidget* parent)
    : QFrame(parent), text_(new QLabel), row_(new QHBoxLayout(this)) {
    setAccessibleName(name);
    setFrameShape(QFrame::StyledPanel);
    text_->setWordWrap(true);
    text_->setTextFormat(Qt::PlainText); // it can have the name of a file
    row_->setContentsMargins(8, 6, 8, 6);
    row_->addWidget(text_, 1);
    auto* escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &MessageBar::left);
    hide();
}

void MessageBar::say(const QString& text, const std::vector<Button>& buttons) {
    for (QPushButton* old : buttons_) { // one of them may be what is being pressed
        row_->removeWidget(old);
        old->hide();
        old->deleteLater();
    }
    buttons_.clear();
    text_->setText(text);
    for (const auto& [name, act] : buttons) {
        auto* button = new QPushButton(name);
        connect(button, &QPushButton::clicked, this, act);
        row_->addWidget(button);
        buttons_.push_back(button);
    }
    show();
    QAccessibleAnnouncementEvent announcement(this, text);
    QAccessible::updateAccessibility(&announcement);
}

QString MessageBar::text() const { return text_->text(); }

void MessageBar::hideEvent(QHideEvent* event) {
    if (!event->spontaneous() && window()->isVisible())
        Q_EMIT left();
    QFrame::hideEvent(event);
}

} // namespace de
