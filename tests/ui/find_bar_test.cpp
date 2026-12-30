#include "app/find_bar.h"
#include "app/found_text.h"
#include "core/commands/find.h"
#include "core/commands/text.h"
#include "platform/background_job.h"
#include "support/fields.h"
#include "ui/controls.h"

#include <QElapsedTimer>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>

#include <cstdint>
#include <string>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

QString status(MainWindow& window) { return window.findBar().findChild<QLabel*>("status")->text(); }
QString note(MainWindow& window) { return window.findBar().findChild<QLabel*>("note")->text(); }

void open(MainWindow& window, const char* action = "find") { press(window, action); }
// Types the text to find and waits until the count is there.
void look(MainWindow& window, const QString& text, const QString& count) {
    fill(window.findBar(), "Find", text);
    QTRY_COMPARE(status(window), count);
}
void key(QWidget& bar, const char* field, Qt::Key pressed, Qt::KeyboardModifiers modifiers = {}) {
    QTest::keyClick(&de::test::field<QLineEdit>(bar, field), pressed, modifiers);
}

bool canClick(MainWindow& window, const char* text) {
    for (const QPushButton* each : window.findBar().findChildren<QPushButton*>())
        if (each->text() == QLatin1String(text))
            return each->isEnabled();
    return false;
}

// Whether the paper behind this letter has another color than white; between the letters, so not ink.
bool isMarked(MainWindow& window, Position position) {
    const QRectF place = placeOf(window, {position, Affinity::After});
    if (place.isNull())
        return false;
    return colorAt(shown(window), {place.x() + 1.5, place.top() + 1.5}) != QColor(Qt::white);
}

// "cat" once in the text, once in the value of a field, and once in a note.
Document withFieldAndNote() {
    Document document = doc(
        p({r(u"a cat "), field(FieldKind::Unknown, u" X ", {}, u"cat"), r(u" "), obj(NoteRef{{20}, false})}),
        p(u"end"));
    Paragraph inNote = p(u"cat");
    inNote.id = {90};
    document = withStory(document, Story{{20}, StoryKind::Footnote, blocks(inNote), {}});
    document.finalSection = pages(p()).finalSection;
    return document;
}

} // namespace

class FindBarTest : public WindowTest {
    Q_OBJECT

private slots:
    void itOpensAndClosesByKey() {
        MainWindow window(text({u"cat dog cat"}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(!window.findBar().isVisible());
        open(window);
        QVERIFY(window.findBar().isVisible());
        QVERIFY(field<QLineEdit>(window.findBar(), "Find").hasFocus());
        QVERIFY(!field<QLineEdit>(window.findBar(), "Replace with").isVisible());
        open(window, "replace");
        QVERIFY(field<QLineEdit>(window.findBar(), "Replace with").isVisible());
        key(window.findBar(), "Find", Qt::Key_Escape);
        QVERIFY(!window.findBar().isVisible());
        QVERIFY(window.canvas().hasFocus());
        QVERIFY(!window.session().editor().isModified());
    }

    void escapeInTheTextClosesItToo() {
        MainWindow window(text({u"cat dog cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        window.canvas().setFocus();
        press(window, Qt::Key_Escape);
        QVERIFY(!window.findBar().isVisible());
    }

    void allControlsHaveNames() {
        MainWindow window(text({u"cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        int count = 0;
        for (QWidget* each : window.findBar().findChildren<QWidget*>())
            if (each->focusPolicy() & Qt::TabFocus) {
                ++count;
                QVERIFY2(!QAccessible::queryAccessibleInterface(each)->text(QAccessible::Name).isEmpty(),
                         each->metaObject()->className());
            }
        QCOMPARE(count, 9);
        window.resize(window.minimumSizeHint());
        QVERIFY(window.width() <= 800);
        QVERIFY(field<QLineEdit>(window.findBar(), "Find").width() >= 100);
    }

    // ---- Finding ----

    void theMatchesAreCountedAndVisited() {
        MainWindow window(text({u"cat dog cat", u"Cat"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 5));
        open(window);
        look(window, "cat", "3 matches");
        QCOMPARE(selection(window), (Selection{at(1, 5), at(1, 5)})); // typing moves nothing
        key(window.findBar(), "Find", Qt::Key_Return);
        QCOMPARE(selection(window), (Selection{at(1, 8), at(1, 11)}));
        QCOMPARE(status(window), QString("2 of 3"));
        key(window.findBar(), "Find", Qt::Key_Return);
        QCOMPARE(selection(window), (Selection{at(2, 0), at(2, 3)}));
        key(window.findBar(), "Find", Qt::Key_Return); // and around
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
        key(window.findBar(), "Find", Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(2, 0), at(2, 3)}));
        click(window.findBar(), "Previous");
        QCOMPARE(selection(window), (Selection{at(1, 8), at(1, 11)}));
        click(window.findBar(), "Next");
        QCOMPARE(status(window), QString("3 of 3"));
        key(window.findBar(), "Find", Qt::Key_Escape);
        QCOMPARE(selection(window), (Selection{at(2, 0), at(2, 3)})); // the match stays selected
        QVERIFY(!window.session().editor().isModified());
    }

    void oneAndNone() {
        MainWindow window(text({u"cat dog"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "1 match");
        look(window, "cow", "No matches");
        key(window.findBar(), "Find", Qt::Key_Return);
        QCOMPARE(head(window), at(1, 0));
        look(window, "", "");
        QVERIFY(!canClick(window, "Next"));
    }

    void caseAndWholeWords() {
        MainWindow window(text({u"cat Cat cats"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "3 matches");
        click(window.findBar(), "Match case");
        QTRY_COMPARE(status(window), QString("2 matches"));
        click(window.findBar(), "Whole words");
        QTRY_COMPARE(status(window), QString("1 match"));
    }

    void theKeysWorkInTheText() {
        MainWindow window(text({u"cat dog cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "2 matches");
        key(window.findBar(), "Find", Qt::Key_Escape);
        press(window, "findNext"); // opens it again with the same text
        QVERIFY(window.findBar().isVisible());
        QTRY_COMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
        window.canvas().setFocus();
        press(window, "findNext");
        QTRY_COMPARE(selection(window), (Selection{at(1, 8), at(1, 11)}));
        press(window, "findPrevious");
        QTRY_COMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
        QVERIFY(window.canvas().hasFocus());
    }

    void aSelectedWordIsTaken() {
        MainWindow window(text({u"cat dog cat", u"cat"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 8), at(1, 11));
        open(window);
        QCOMPARE(field<QLineEdit>(window.findBar(), "Find").text(), QString("cat"));
        QTRY_COMPARE(status(window), QString("2 of 3"));
        key(window.findBar(), "Find", Qt::Key_Escape);
        select(window, at(1, 4), at(2, 1)); // two paragraphs are no text to find
        open(window);
        QCOMPARE(field<QLineEdit>(window.findBar(), "Find").text(), QString("cat"));
    }

    void whatIsComposedIsCommittedFirst() {
        MainWindow window(text({u"dog"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        QInputMethodEvent composing("cat", {});
        QCoreApplication::sendEvent(&window.canvas(), &composing);
        open(window);
        QCOMPARE(textOf(window), QString("dogcat"));
        look(window, "cat", "1 match");
    }

    void aMatchFarDownComesIntoView() {
        Document document = manyPages(60);
        std::vector<Block> list(body(document).begin(), body(document).end());
        Paragraph last = p(u"cat");
        last.id = {1000};
        list.push_back(block(std::move(last)));
        MainWindow window(withBody(document, BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "1 match");
        key(window.findBar(), "Find", Qt::Key_Return);
        QVERIFY(isVisible(window, at(1000, 3)));
    }

    // ---- Marks ----

    void matchesAreMarkedOnVisiblePages() {
        MainWindow window(text({u"cat dog cat", u"dog"}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(!isMarked(window, at(1, 0)));
        open(window);
        look(window, "cat", "2 matches");
        QTRY_VERIFY(isMarked(window, at(1, 1)));
        QVERIFY(isMarked(window, at(1, 9)));
        QVERIFY(!isMarked(window, at(1, 5)) && !isMarked(window, at(2, 1)));
        key(window.findBar(), "Find", Qt::Key_Escape);
        QVERIFY(!isMarked(window, at(1, 1)));
    }

    void marksFollowEditsAndUndo() {
        MainWindow window(text({u"dog", u"cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "1 match");
        window.canvas().setFocus();
        click(window, at(1, 0));
        type(window, "cat ");
        QTRY_COMPARE(status(window), QString("2 matches"));
        QTRY_VERIFY(isMarked(window, at(1, 1)) && isMarked(window, at(2, 1)));
        QVERIFY(!isMarked(window, at(1, 5)));
        press(window, "undo");
        QTRY_COMPARE(status(window), QString("1 match"));
        QTRY_VERIFY(isMarked(window, at(2, 1)));
        QVERIFY(!isMarked(window, at(1, 1)));
    }

    // Before the next search is done, a mark is only where the text is still the same.
    void marksOfChangedTextAreGoneAtOnce() {
        MainWindow window(text({u"cat", u"cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "2 matches");
        QCOMPARE(window.canvas().markedCount(), 2U);
        select(window, at(1, 0), at(1, 0));
        QVERIFY(window.canvas().run([](const EditContext& context) { return insertText(context, u"dog "); }));
        QCOMPARE(window.canvas().markedCount(), 1U);
        QTRY_COMPARE(window.canvas().markedCount(), 2U);
    }

    // Hundreds of matches in one paragraph over many pages: only those that are seen cost anything.
    void onlyVisibleMatchesAreMarked() {
        std::u16string many;
        for (int i = 0; i < 20'000; ++i)
            many += u"cat ";
        MainWindow window(text({many}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "20000 matches");
        QTRY_VERIFY(isMarked(window, at(1, 1)));
        QVERIFY(window.canvas().markedCount() > 0);
        QVERIFY(window.canvas().markedCount() < 1000);
        window.canvas().verticalScrollBar()->setValue(window.canvas().verticalScrollBar()->maximum());
        QVERIFY(window.canvas().markedCount() > 0);
        QVERIFY(window.canvas().markedCount() < 1000);
    }

    // ---- Replacing ----

    void oneIsReplacedAndTheNextShown() {
        MainWindow window(text({u"cat dog cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        look(window, "cat", "2 matches");
        fill(window.findBar(), "Replace with", "cow");
        click(window.findBar(), "Replace"); // nothing is chosen yet: shows the first
        QTRY_COMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
        QCOMPARE(textOf(window), QString("cat dog cat"));
        key(window.findBar(), "Replace with", Qt::Key_Return);
        QCOMPARE(textOf(window), QString("cow dog cat"));
        QTRY_COMPARE(selection(window), (Selection{at(1, 8), at(1, 11)}));
        click(window.findBar(), "Replace");
        QCOMPARE(textOf(window), QString("cow dog cow"));
        QTRY_COMPARE(status(window), QString("No matches"));
        window.canvas().undo();
        QCOMPARE(textOf(window), QString("cow dog cat"));
    }

    void replaceAllIsOneStepAndSaysWhatIsLeft() {
        MainWindow window(withFieldAndNote(), fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        look(window, "cat", "3 matches");
        fill(window.findBar(), "Replace with", "cow");
        click(window.findBar(), "Replace All");
        QCOMPARE(note(window),
                 QString("Replaced 2 matches. 1 match is in a field or contents list and was left."));
        QTRY_COMPARE(status(window), QString("1 match"));
        QCOMPARE(note(window), // is still there
                 QString("Replaced 2 matches. 1 match is in a field or contents list and was left."));
        window.canvas().undo();
        QVERIFY(!window.session().editor().undoLabel()); // one step
        QTRY_COMPARE(status(window), QString("3 matches"));
        QCOMPARE(note(window), QString());
        look(window, "zebra", "No matches");
        click(window.findBar(), "Replace All");
        QCOMPARE(note(window), QString("Nothing was replaced."));
        QVERIFY(!window.session().editor().undoLabel());
    }

    void aMatchInAFieldIsFoundButNotReplaced() {
        MainWindow window(withFieldAndNote(), fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        look(window, "cat", "3 matches");
        fill(window.findBar(), "Replace with", "cow");
        click(window.findBar(), "Next");
        QCOMPARE(note(window), QString());
        QVERIFY(canClick(window, "Replace"));
        click(window.findBar(), "Next");
        QCOMPARE(status(window), QString("2 of 3"));
        QCOMPARE(note(window),
                 QString("This match is in a field or contents list, so it cannot be replaced."));
        QVERIFY(!canClick(window, "Replace"));
        key(window.findBar(), "Replace with", Qt::Key_Return); // goes past it, and replaces nothing
        QVERIFY(!window.session().editor().isModified());
    }

    void aMatchInANoteIsShown() {
        MainWindow window(withFieldAndNote(), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "3 matches");
        for (int i = 0; i < 3; ++i)
            click(window.findBar(), "Next");
        QCOMPARE(status(window), QString("3 of 3"));
        QCOMPARE(note(window), QString());
        QCOMPARE(selection(window).anchor, (Position{{90}, 0}));
        QCOMPARE(selection(window).head, (Position{{90}, 3}));
    }

    void aMatchInANoteThatNoPageShowsIsTold() {
        Piece reference = obj(NoteRef{{20}, false});
        reference.run.props = ref(only(&RunProps::hidden, true));
        Document document = withFieldAndNote();
        document = withBody(document, blocks([&reference] {
                                Paragraph each = p({r(u"a cat and a cat "), reference});
                                each.id = {1};
                                return each;
                            }()));
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "3 matches");
        click(window.findBar(), "Next");
        click(window.findBar(), "Next");
        const Selection before = selection(window);
        click(window.findBar(), "Next");
        QCOMPARE(status(window), QString("3 of 3"));
        QCOMPARE(note(window), QString("This match is in a note that no page shows."));
        QCOMPARE(selection(window), before); // or typing would go where nobody sees it
        click(window.findBar(), "Next");     // goes on from there
        QCOMPARE(status(window), QString("1 of 3"));
        QCOMPARE(note(window), QString());
    }

    // Two pages of 3000 matches each.
    void aPageHasALimitOfMarks() {
        std::vector<Block> lines;
        for (std::uint64_t id = 1; id <= 60; ++id) {
            Paragraph line = p(std::u16string(100, u'a'));
            line.id = {id};
            lines.push_back(block(std::move(line)));
        }
        Document document = withBody(pages(p()), BlockList(lines));
        document.finalSection = ref(section(500, 300));
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        QCOMPARE(window.session().layout().pages().size(), std::size_t{2});
        window.canvas().setZoom(PageCanvas::minZoom); // both are visible
        open(window);
        look(window, "a", "6000 matches");
        QCOMPARE(window.canvas().markedCount(), std::size_t{4000});
    }

    void aMatchInAHeaderIsShown() {
        Document document = manyPages(3);
        Paragraph inHeader = p(u"cat");
        inHeader.id = {90};
        document = withStory(document, Story{{20}, StoryKind::Header, blocks(inHeader), {}});
        SectionProps section = *document.finalSection;
        section.headerDefault = StoryId{20};
        section.pageHeight = pt(200);
        section.marginTop = section.marginBottom = pt(40);
        section.marginHeader = pt(5);
        document.finalSection = ref(section);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        look(window, "cat", "1 match");
        click(window.findBar(), "Next");
        QCOMPARE(selection(window), (Selection{at(90, 0), at(90, 3)}));
        QCOMPARE(note(window), QString());
        QCOMPARE(window.canvas().markedCount(), window.session().layout().pages().size()); // all are visible
        fill(window.findBar(), "Replace with", "cow");
        click(window.findBar(), "Replace");
        const Ref<Story> story = window.session().editor().document().stories->find({20});
        QCOMPARE(get<Paragraph>(story->blocks, 0).text, std::u16string(u"cow"));
    }

    void aMatchInAHeaderWithoutRoomIsNotShown() {
        Document document = manyPages(3); // on pages that are too low for a header
        Paragraph inHeader = p(u"cat");
        inHeader.id = {90};
        document = withStory(document, Story{{20}, StoryKind::Header, blocks(inHeader), {}});
        SectionProps section = *document.finalSection;
        section.headerDefault = StoryId{20};
        document.finalSection = ref(section);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        open(window);
        look(window, "cat", "1 match");
        click(window.findBar(), "Next");
        QCOMPARE(head(window), at(1, 0));
        QCOMPARE(note(window), QString("This match is in a part of a header or footer that no page shows."));
    }

    void replacingWithTheSameTextGoesOn() {
        MainWindow window(text({u"cat cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window, "replace");
        look(window, "cat", "2 matches");
        fill(window.findBar(), "Replace with", "cat");
        click(window.findBar(), "Next");
        click(window.findBar(), "Replace");
        QTRY_COMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        QVERIFY(!window.session().editor().isModified());
    }

    void enterPressesTheButtonWithTheFocus() {
        MainWindow window(text({u"cat dog cat"}), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        fill(window.findBar(), "Find", "cat");
        QTRY_COMPARE(status(window), QString("2 matches"));
        const auto enter = [&](const char* name) {
            for (QPushButton* each : window.findBar().findChildren<QPushButton*>())
                if (each->text() == QLatin1String(name)) {
                    each->setFocus();
                    QTest::keyClick(each, Qt::Key_Return);
                }
        };
        enter("Next");
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
        enter("Previous");
        QCOMPARE(selection(window), (Selection{at(1, 8), at(1, 11)}));
        enter("Close");
        QVERIFY(window.findBar().isHidden());
    }

    // ---- Time ----

    void enterCountsOnlyForWhatWasTypedThen() {
        MainWindow window(manyPages(400), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        auto& find = field<QLineEdit>(window.findBar(), "Find");
        QTest::keyClick(&find, 'l');
        QTest::keyClick(&find, Qt::Key_Return); // before the result is there
        QTest::keyClick(&find, 'i');
        QTRY_COMPARE(status(window), QString("2000 matches"));
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 0)}));
    }

    // Compared with a whole search on the same machine.
    void whatIsNotWantedAnyMoreIsNotSearchedToTheEnd() {
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 10'000; ++i) {
            Paragraph each = p(std::u16string(1000, u'a'));
            each.id = {i};
            list.push_back(block(std::move(each)));
        }
        const Document document = withBody(pages(p()), BlockList(list));
        QElapsedTimer timer;
        timer.start();
        const FoundText all(document, {u"b"});
        const qint64 whole = timer.nsecsElapsed();
        MainWindow window(document, fakeTools());
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window)); // not for the layout, which takes longer
        open(window);
        timer.start();
        for (const char* each : {"b", "c", "d"}) // each one ends the one before
            field<QLineEdit>(window.findBar(), "Find").setText(each);
        QVERIFY(window.findBar().findChild<BackgroundJob*>()->isRunning());
        window.findBar().dismiss();
        // Without the pauses of QTRY_VERIFY, which are long beside a fast search.
        while (window.findBar().findChild<BackgroundJob*>()->isRunning() && timer.elapsed() < 10'000)
            QCoreApplication::processEvents();
        QVERIFY(!window.findBar().findChild<BackgroundJob*>()->isRunning());
        QVERIFY2(timer.nsecsElapsed() < whole / 2, qPrintable(QString::number(whole)));
    }

    void typingDoesNotWaitForTheSearch() {
        MainWindow window(manyPages(400), fakeTools());
        QVERIFY(isReady(window));
        open(window);
        auto& find = field<QLineEdit>(window.findBar(), "Find");
        for (const char letter : {'l', 'i', 'n', 'e'}) // the last one wins
            QTest::keyClick(&find, letter);
        QTRY_COMPARE(status(window), QString("2000 matches"));
        QTest::keyClick(&find, 'x');
        QTest::keyClick(&find, Qt::Key_Return); // before the result is there
        QTRY_COMPARE(status(window), QString("No matches"));
        QTest::keyClick(&find, Qt::Key_Backspace);
        QTest::keyClick(&find, Qt::Key_Return);
        QTRY_COMPARE(selection(window), (Selection{at(1, 0), at(1, 4)}));
    }

    void theWindowCanCloseWhileItSearches() {
        for (int i = 0; i < 5; ++i) {
            MainWindow window(manyPages(400), fakeTools());
            QVERIFY(isReady(window));
            open(window);
            fill(window.findBar(), "Find", "line");
        }
    }
};

QTEST_MAIN(FindBarTest)
#include "find_bar_test.moc"
