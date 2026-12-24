#include "ui/controls.h"

#include <QInputMethodEvent>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

Document items() { return styledText({{"", u"one"}, {"", u"two"}, {"", u"three"}, {"", u"text"}}); }

// The level of the item, counted from 1; 0 for a paragraph in no list.
std::uint32_t levelOf(MainWindow& window, std::size_t index) {
    const ParagraphProps look = propsAt(window, index);
    return look.numbering.value_or(NumId{}) == NumId{} ? 0 : look.numberingLevel.value_or(0) + 1;
}

// Two rows of two cells between two paragraphs. The IDs are 1, 2 to 8 for the table, and 9.
Document withTable() {
    const Table cells = table(row(cell(p(u"a")), cell(p(u"bb"))), row(cell(p(u"c")), cell(p(u"d"))));
    return withBody(pages(p()), Numberer(1).list(blocks(p(u"before"), cells, p(u"after"))));
}
Selection allOf(MainWindow& window, std::size_t index) {
    const Ref<Paragraph> found = paragraph(window, index);
    return {{found->id, 0}, {found->id, static_cast<std::uint32_t>(found->text.size())}};
}

} // namespace

class ListsTest : public WindowTest {
    Q_OBJECT

private slots:
    void tabChangesTheLevelAtTheStartOfAnItem() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(3, 2));
        press(window, "numberedList");
        click(window, at(2, 0));
        press(window, Qt::Key_Tab);
        QCOMPARE(levelOf(window, 1), 2U);
        QCOMPARE(textOf(window), QString("one|two|three|text"));
        QCOMPARE(head(window), at(2, 0));
        press(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(levelOf(window, 1), 1U);
        press(window, Qt::Key_Tab, Qt::ShiftModifier); // as some platforms send it; there is no level above
        QCOMPARE(levelOf(window, 1), 1U);
        press(window, "undo"); // each is a step of its own
        QCOMPARE(levelOf(window, 1), 2U);
        for (int i = 0; i < 20; ++i)
            press(window, Qt::Key_Tab);
        QCOMPARE(levelOf(window, 1), 9U);
    }

    void tabMovesAllItemsThatAreSelected() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(3, 2));
        press(window, "bulletList");
        press(window, Qt::Key_Tab);
        for (const std::size_t index : {0U, 1U, 2U})
            QCOMPARE(levelOf(window, index), 2U);
        QCOMPARE(selection(window), (Selection{at(1, 0), at(3, 2)}));
        select(window, at(3, 2), at(2, 0)); // backwards
        press(window, Qt::Key_Tab);
        QCOMPARE(levelOf(window, 0), 2U);
        QCOMPARE(levelOf(window, 1), 3U);
    }

    // Wherever it starts: or else it would take the place of what is selected.
    void tabMovesItemsAlsoFromTheMiddleOfTheFirst() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(3, 2));
        press(window, "bulletList");
        for (const Selection& each : {Selection{at(1, 1), at(3, 2)}, Selection{at(3, 2), at(1, 1)}}) {
            select(window, each.anchor, each.head);
            press(window, Qt::Key_Tab);
            for (const std::size_t index : {0U, 1U, 2U})
                QCOMPARE(levelOf(window, index), 2U);
            press(window, Qt::Key_Backtab, Qt::ShiftModifier);
            for (const std::size_t index : {0U, 1U, 2U})
                QCOMPARE(levelOf(window, index), 1U);
        }
        QCOMPARE(textOf(window), QString("one|two|three|text"));
        select(window, at(1, 1), at(1, 3)); // within one item it is text
        press(window, Qt::Key_Tab);
        QCOMPARE(textOf(window), QString("o\t|two|three|text"));
    }

    void elsewhereTabIsText() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 0));
        press(window, "bulletList");
        click(window, at(1, 1));
        press(window, Qt::Key_Tab); // inside an item
        QCOMPARE(paragraph(window, 0)->text, std::u16string(u"o\tne"));
        QCOMPARE(levelOf(window, 0), 1U);
        press(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(paragraph(window, 0)->text, std::u16string(u"o\tne"));
        click(window, at(4, 0));
        press(window, Qt::Key_Tab); // at the start of a paragraph in no list
        QCOMPARE(paragraph(window, 3)->text, std::u16string(u"\ttext"));
    }

    void tabGoesFromCellToCell() {
        MainWindow window(withTable());
        QVERIFY(isReady(window));
        const Ref<Paragraph> first = paragraph(window, 1);
        select(window, {first->id, 1}, {first->id, 1});
        const Document before = window.session().editor().document();
        press(window, Qt::Key_Tab);
        QCOMPARE(selection(window), allOf(window, 2)); // all of the next one, to type over
        press(window, Qt::Key_Tab);
        QCOMPARE(selection(window), allOf(window, 3)); // in the next row
        press(window, Qt::Key_Backtab, Qt::ShiftModifier);
        QCOMPARE(selection(window), allOf(window, 2));
        press(window, Qt::Key_Backtab, Qt::ShiftModifier);
        press(window, Qt::Key_Backtab, Qt::ShiftModifier); // there is none before
        QCOMPARE(selection(window), allOf(window, 1));
        for (int i = 0; i < 3; ++i)
            press(window, Qt::Key_Tab);
        QCOMPARE(selection(window), allOf(window, 4)); // tables_test.cpp has what comes after the last one
        QVERIFY(window.session().editor().document() == before);
    }

    void anItemInACellChangesItsLevel() {
        MainWindow window(withTable());
        QVERIFY(isReady(window));
        const Ref<Paragraph> first = paragraph(window, 1);
        select(window, {first->id, 0}, {first->id, 0});
        press(window, "numberedList");
        press(window, Qt::Key_Tab);
        QCOMPARE(levelOf(window, 1), 2U);
        select(window, {first->id, 1}, {first->id, 1}); // behind its text
        press(window, Qt::Key_Tab);
        QCOMPARE(selection(window), allOf(window, 2));
        select(window, {first->id, 0}, {paragraph(window, 2)->id, 1}); // two cells
        press(window, Qt::Key_Tab);
        QCOMPARE(levelOf(window, 1), 2U);
        QCOMPARE(selection(window), allOf(window, 3));
    }

    void tabCommitsWhatIsComposed() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        click(window, at(4, 4));
        QInputMethodEvent composing("xy", {});
        QCoreApplication::sendEvent(&window.canvas(), &composing);
        press(window, Qt::Key_Tab);
        QCOMPARE(paragraph(window, 3)->text, std::u16string(u"textxy\t"));
    }

    void aSecondClickTakesItOutOfTheList() {
        MainWindow window(items());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(3, 2));
        clickButton(window, "multilevelList");
        QCOMPARE(levelOf(window, 2), 1U);
        clickButton(window, "numberedList"); // another kind takes its place
        QVERIFY(isOn(window, "numberedList") && !isOn(window, "multilevelList"));
        clickButton(window, "numberedList");
        for (const std::size_t index : {0U, 1U, 2U})
            QCOMPARE(levelOf(window, index), 0U);
        select(window, at(1, 0), at(1, 0));
        press(window, "bulletList");
        select(window, at(1, 0), at(2, 1)); // half of it in a list
        QVERIFY(!isOn(window, "bulletList"));
        press(window, "bulletList");
        QCOMPARE(levelOf(window, 1), 1U);
        QVERIFY(isOn(window, "bulletList"));
    }
};

QTEST_MAIN(ListsTest)
#include "lists_test.moc"
