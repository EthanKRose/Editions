#pragma once

#include "app/action_registry.h"
#include "app/format_toolbar.h"
#include "app/main_window.h"
#include "core/commands/format.h"
#include "core/style/default_document.h"
#include "core/style/resolver.h"
#include "ui/editing.h"

#include <QAccessible>
#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QMenu>
#include <QTest>
#include <QToolButton>

#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

// What the tests of the toolbar, the dialogs and the bars share.
namespace de::test {

inline QAction* actionOf(MainWindow& window, const char* id) {
    for (const ActionRegistry::Entry& entry : window.registry().entries())
        if (entry.id == QLatin1String(id))
            return entry.action;
    qWarning("no action %s", id);
    return nullptr;
}
inline bool isOn(MainWindow& window, const char* id) { return actionOf(window, id)->isChecked(); }

inline QToolButton* buttonOf(MainWindow& window, const char* id) {
    return qobject_cast<QToolButton*>(window.toolbar().widgetForAction(actionOf(window, id)));
}
inline void clickButton(MainWindow& window, const char* id) {
    QTest::mouseClick(buttonOf(window, id), Qt::LeftButton);
}
inline QComboBox& boxOf(MainWindow& window, const char* name) {
    return *window.toolbar().findChild<QComboBox*>(QLatin1String(name));
}
// Types into a box as a person does: a click, new text for the old, and Enter.
inline void enterInto(MainWindow& window, const char* name, const QString& text) {
    QLineEdit& field = *boxOf(window, name).lineEdit();
    QTest::mouseClick(&field, Qt::LeftButton);
    field.selectAll();
    QTest::keyClick(&field, Qt::Key_Delete);
    QTest::keyClicks(&field, text);
    QTest::keyClick(&field, Qt::Key_Return);
}

// The choice with this text in the menu of a button.
inline QAction* choiceOf(MainWindow& window, const char* id, const QString& text) {
    for (QAction* each : actionOf(window, id)->menu()->actions())
        if (each->text().remove(QChar('&')) == text)
            return each;
    qWarning("no choice %s", qPrintable(text));
    return nullptr;
}

// Paragraphs in the styles of a new document, with the IDs 1, 2, ...
inline Document styledText(std::initializer_list<std::pair<std::string, std::u16string>> paragraphs) {
    std::vector<Block> list;
    for (const auto& [style, text] : paragraphs) {
        Paragraph made = p(text);
        made.id = {list.size() + 1};
        if (!style.empty())
            made.props = ref(only(&ParagraphProps::style, style));
        list.push_back(block(std::move(made)));
    }
    return withBody(defaultDocument(PageSize::A4), BlockList(list));
}

inline void select(MainWindow& window, Position anchor, Position head) {
    QVERIFY(window.session().editor().setSelection({anchor, head}).ok());
    Q_EMIT window.canvas().viewChanged();
}
inline TextLook lookNow(MainWindow& window) { return textLookOf(window.session().editor().context()); }
// The effective look of the character at a place.
inline RunProps lookAt(MainWindow& window, std::size_t index, std::uint32_t offset) {
    const Ref<Paragraph> found = paragraph(window, index);
    const auto run = std::ranges::upper_bound(found->runs, offset, {}, &Run::end);
    return *StyleResolver().run(window.session().editor().document(), found->props, run->props);
}
inline ParagraphProps propsAt(MainWindow& window, std::size_t index) {
    return *StyleResolver().paragraph(window.session().editor().document(), paragraph(window, index)->props);
}

} // namespace de::test
