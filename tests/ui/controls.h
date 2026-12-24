#pragma once

#include "app/action_registry.h"
#include "app/format_toolbar.h"
#include "app/main_window.h"
#include "core/commands/format.h"
#include "core/style/default_document.h"
#include "core/style/resolver.h"
#include "ui/editing.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QMenu>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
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

// The control of a dialog or bar with this accessible name.
template <class Widget> Widget& field(QWidget& parent, const char* name) {
    const QList<Widget*> all = parent.findChildren<Widget*>();
    const auto found = std::ranges::find(all, QString::fromUtf8(name), &Widget::accessibleName);
    if (found == all.end())
        qFatal("no control %s", name);
    return **found;
}
// A button or a box to check, by what stands on it.
inline void click(QWidget& parent, const char* text) {
    const QList<QAbstractButton*> all = parent.findChildren<QAbstractButton*>();
    const auto found = std::ranges::find(all, QString::fromUtf8(text), [](const QAbstractButton* each) {
        return each->text().remove(QChar('&'));
    });
    QVERIFY2(found != all.end() && (*found)->isEnabled(), text);
    (*found)->click();
}
// New text for the old, as a person types it.
inline void fill(QWidget& parent, const char* name, const QString& text) {
    auto& line = field<QLineEdit>(parent, name);
    line.setFocus();
    line.selectAll();
    QTest::keyClick(&line, Qt::Key_Delete);
    QTest::keyClicks(&line, text);
}
inline void choose(QWidget& parent, const char* name, const QString& choice) {
    auto& box = field<QComboBox>(parent, name);
    const int index = box.findText(choice);
    QVERIFY2(index >= 0, qPrintable(choice));
    box.setCurrentIndex(index);
    Q_EMIT box.activated(index);
}
// Does something with the dialog that the action opens, by its key. False if none came.
template <class Dialog, class Act> bool inDialog(MainWindow& window, const char* action, const Act& act) {
    bool wasThere = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<Dialog*>(QApplication::activeModalWidget());
        wasThere = dialog != nullptr;
        if (dialog) {
            dialog->activateWindow();
            wasThere = QTest::qWaitFor([&] { return dialog->isActiveWindow(); });
            act(*dialog);
        }
        if (QWidget* open = QApplication::activeModalWidget()) // a check has failed
            open->close();
    });
    press(window, action);
    // A desktop gives the focus back to the window behind a dialog; the offscreen platform does not.
    window.activateWindow();
    return QTest::qWaitForWindowActive(&window) && wasThere;
}

} // namespace de::test
