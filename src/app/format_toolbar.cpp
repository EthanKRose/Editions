#include "app/format_toolbar.h"

#include "app/action_registry.h"
#include "app/document_session.h"
#include "app/font_box.h"
#include "app/format_choices.h"
#include "app/icons.h"
#include "app/number_text.h"
#include "app/page_canvas.h"
#include "app/table_size.h"
#include "core/commands/tables.h"
#include "core/text/legal_text.h"
#include "platform/page_painter.h"

#include <QAction>
#include <QComboBox>
#include <QEvent>
#include <QFocusEvent>
#include <QLineEdit>
#include <QMenu>
#include <QShortcut>
#include <QSignalBlocker>
#include <QToolButton>
#include <QWidgetAction>

#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

namespace de {

FormatToolbar::FormatToolbar(ActionRegistry& actions, DocumentSession& session, PageCanvas& canvas,
                             QWidget* parent)
    : QToolBar(tr("Formatting"), parent), actions_(actions), session_(session), canvas_(canvas),
      style_(new QComboBox(this)), font_(new FontBox(this)), size_(new QComboBox(this)) {
    setMovable(false);
    setIconSize({20, 20});
    setContextMenuPolicy(Qt::PreventContextMenu); // whose only entry would hide it for good

    style_->setObjectName("style");
    style_->setAccessibleName(tr("Style"));
    style_->setToolTip(tr("Style"));
    style_->setFixedWidth(140);
    connect(style_, &QComboBox::activated, this, &FormatToolbar::applyStyle);
    font_->setObjectName("font");
    font_->setToolTip(tr("Font"));
    font_->setFixedWidth(150);
    connect(font_, &QComboBox::activated, this, &FormatToolbar::applyFont);
    connect(font_->lineEdit(), &QLineEdit::returnPressed, this, &FormatToolbar::applyFont);
    size_->setObjectName("size");
    size_->setAccessibleName(tr("Font size"));
    size_->setToolTip(tr("Font size in points"));
    size_->setEditable(true);
    size_->setInsertPolicy(QComboBox::NoInsert);
    size_->setCompleter(nullptr); // which would make 11 of 1
    size_->setFixedWidth(64);
    for (const int points : {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 32, 36, 48, 72})
        size_->addItem(QString::number(points));
    size_->lineEdit()->setMaxLength(40);
    connect(size_, &QComboBox::activated, this, &FormatToolbar::applySize);
    connect(size_->lineEdit(), &QLineEdit::returnPressed, this, &FormatToolbar::applySize);
    for (QComboBox* each : {style_, static_cast<QComboBox*>(font_), size_}) {
        addWidget(each);
        each->installEventFilter(this);
    }

    const auto addGroup = [&](std::initializer_list<const char*> ids) {
        addSeparator();
        for (const char* id : ids) {
            QAction* action = actions.action(id);
            addAction(action);
            if (const QMenu* menu = action->menu()) {
                qobject_cast<QToolButton*>(widgetForAction(action))->setPopupMode(QToolButton::InstantPopup);
                connect(menu, &QMenu::triggered, &canvas, [&canvas] { canvas.setFocus(); });
            }
        }
    };
    addGroup({"copyFormat", "clearFormat"});
    addGroup({"bold", "italic", "underline", "textColor", "highlight"});
    addGroup({"alignLeft", "alignCenter", "alignRight", "justify", "lineSpacing"});
    addGroup({"bulletList", "numberedList", "multilevelList", "indentLess", "indentMore"});
    addGroup({"insertImage"});
    addTableButton();
    widgetForAction(actions.action("copyFormat"))->installEventFilter(this);

    auto* escape = new QShortcut(Qt::Key_Escape, this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &FormatToolbar::leave);
    connect(this, &QToolBar::actionTriggered, this, &FormatToolbar::leave); // after the action itself
    connect(&actions, &ActionRegistry::refreshed, this, &FormatToolbar::refresh);
    refresh();
}

// Squares for a small table, and the dialog for any other. No menu of the registry, because the menu bar of
// macOS shows no widgets.
void FormatToolbar::addTableButton() {
    auto* button = new QToolButton(this);
    button->setObjectName("table");
    button->setIcon(iconOf("insertTable"));
    button->setAccessibleName(tr("Insert table"));
    button->setToolTip(tr("Insert table"));
    button->setPopupMode(QToolButton::InstantPopup);
    button->setFocusPolicy(Qt::TabFocus);
    auto* menu = new QMenu(button);
    menu->setAccessibleName(tr("Insert table"));
    auto* grid = new TableSizeGrid(menu);
    auto* squares = new QWidgetAction(menu);
    squares->setText(tr("Table size"));
    squares->setDefaultWidget(grid);
    menu->addAction(squares);
    menu->addAction(tr("&Other Size…"), this, [this] { actions_.action("insertTable")->trigger(); });
    button->setMenu(menu);
    addWidget(button);
    connect(menu, &QMenu::aboutToShow, grid, [grid] {
        grid->reset();
        grid->setFocus();
    });
    connect(grid, &TableSizeGrid::chosen, this, [this, menu](std::size_t rows, std::size_t columns) {
        menu->close();
        canvas_.run([&](const EditContext& context) { return insertTable(context, rows, columns); });
        leave();
    });
}

void FormatToolbar::takeFocus() { style_->setFocus(Qt::ShortcutFocusReason); }

void FormatToolbar::leave() { canvas_.setFocus(); }

bool FormatToolbar::eventFilter(QObject* watched, QEvent* event) {
    auto* box = qobject_cast<QComboBox*>(watched);
    if (box && event->type() == QEvent::FocusOut &&
        static_cast<const QFocusEvent*>(event)->reason() != Qt::PopupFocusReason)
        showText(*box); // before Qt takes what was typed without Enter
    if (event->type() == QEvent::MouseButtonDblClick && qobject_cast<QToolButton*>(watched)) {
        canvas_.pickFormat(true); // the first click has picked it for once
        return true;
    }
    return QToolBar::eventFilter(watched, event);
}

// ---- What it shows ----

void FormatToolbar::showText(QComboBox& box) {
    if (&box == style_) {
        shownStyle_.reset();
        showStyles();
        return;
    }
    const RunProps& look = actions_.look().text;
    const QString text = &box == size_ ? (look.size ? numberText(toPoints(*look.size)) : QString())
                                       : QString::fromStdU16String(look.fontAscii.value_or(std::u16string()));
    if (box.currentText() == text)
        return;
    const QSignalBlocker noSignals(box);
    box.setCurrentIndex(box.findText(text, Qt::MatchFixedString));
    box.setEditText(text);
}

void FormatToolbar::refresh() {
    for (QComboBox* box : {static_cast<QComboBox*>(font_), size_})
        if (!box->hasFocus())
            showText(*box);
    showStyles();
    showColors();
}

void FormatToolbar::showStyles() {
    const Ref<StyleSheet>& sheet = session_.editor().document().styles;
    const std::optional<StyleId>& now = actions_.look().paragraph.style;
    if (shownStyle_ && shownStyle_->sheet == sheet && shownStyle_->style == now)
        return;
    shownStyle_ = Shown{sheet, now};
    const QSignalBlocker noSignals(style_);
    style_->clear();
    for (const StyleKind kind : {StyleKind::Paragraph, StyleKind::Character}) {
        if (kind == StyleKind::Character)
            style_->insertSeparator(style_->count());
        for (const Ref<Style>& each : sheet->styles) {
            const bool isOffered = !each->hidden && (each->quickStyle || each->custom || each->isDefault);
            if (each->kind == kind && (isOffered || each->id == now))
                style_->addItem(nameOf(*each), QString::fromStdString(each->id));
        }
    }
    style_->setCurrentIndex(now ? style_->findData(QString::fromStdString(*now)) : -1);
}

// The buttons show the colors of the text.
void FormatToolbar::showColors() {
    const RunProps& text = actions_.look().text;
    if (text.color != shownColor_ || !shownColor_) {
        shownColor_ = text.color;
        const QColor shown = !text.color             ? QColor()
                             : text.color->automatic ? Qt::black
                                                     : toQColor(*text.color);
        actions_.action("textColor")->setIcon(iconOf("textColor", shown));
    }
    if (text.highlight != shownHighlight_ || !shownHighlight_) {
        shownHighlight_ = text.highlight;
        actions_.action("highlight")
            ->setIcon(iconOf("highlight", highlightColor(text.highlight.value_or(Highlight::None))));
    }
}

// ---- What it does ----

void FormatToolbar::applyStyle(int index) {
    const StyleId id = style_->itemData(index).toString().toStdString();
    canvas_.run([&id](const EditContext& context) { return de::applyStyle(context, id); },
                canvas_.caret().affinity);
    leave();
}

void FormatToolbar::applyFont() {
    const int known = font_->findText(font_->currentText().trimmed(), Qt::MatchFixedString);
    const QString typed = known >= 0 ? font_->itemText(known) : font_->currentText().trimmed();
    const std::u16string name = legalText(typed.toStdU16String());
    if (!name.empty())
        canvas_.run([&name](const EditContext& context) { return applyRunProps(context, fontPatch(name)); },
                    canvas_.caret().affinity);
    leave();
}

void FormatToolbar::applySize() {
    const std::optional<double> points = numberFrom(size_->currentText());
    if (!points || *points < leastFontSize || *points > mostFontSize) {
        Q_EMIT message(tr("The size must be a number from %1 to %2.").arg(leastFontSize).arg(mostFontSize));
        return;
    }
    const Emu size = fontSize(*points);
    canvas_.run([size](const EditContext& context) { return applyRunProps(context, sizePatch(size)); },
                canvas_.caret().affinity);
    leave();
}

} // namespace de
