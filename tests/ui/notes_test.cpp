// Work with the text of footnotes on their pages.
#include "ui/editing.h"

#include <QScrollBar>

#include <chrono>

#include <cstdint>
#include <optional>
#include <utility>

using namespace de;
using namespace de::test;

class NotesTest : public WindowTest {
    Q_OBJECT

private slots:
    void aClickInANoteTypesThere() {
        Document document = doc(p({r(u"word"), obj(NoteRef{{20}, false})}), p(u"end"));
        Paragraph inNote = p(u"a note");
        inNote.id = {90};
        document = withStory(document, Story{{20}, StoryKind::Footnote, blocks(inNote), {}, {}, true});
        document.finalSection = pages(p()).finalSection;
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        const Position middle{{90}, 1};
        click(window, middle);
        QCOMPARE(head(window), middle);
        QVERIFY(showsCaret(window));
        type(window, "ny");
        const auto note = [&window] {
            const Ref<Story> story = window.session().editor().document().stories->find({20});
            return QString::fromStdU16String(get<Paragraph>(story->blocks, 0).text);
        };
        QCOMPARE(note(), QString("any note"));
        press(window, "undo");
        QCOMPARE(note(), QString("a note"));
        QCOMPARE(head(window), middle);
        doubleClick(window, {{90}, 4});
        QCOMPARE(selection(window), (Selection{{{90}, 2}, {{90}, 6}}));
        // The mouse goes up into the text, and the selection stays in the note.
        const QPointF from = pointAt(window, middle), to = pointAt(window, at(1, 3));
        send(window, QEvent::MouseButtonPress, from, 200'000);
        send(window, QEvent::MouseMove, to, 200'100);
        send(window, QEvent::MouseButtonRelease, to, 200'200);
        QCOMPARE(selection(window).anchor, middle);
        QCOMPARE(head(window).block, BlockId{90});
        // And the other way.
        send(window, QEvent::MouseButtonPress, to, 300'000);
        send(window, QEvent::MouseMove, from, 300'100);
        send(window, QEvent::MouseButtonRelease, from, 300'200);
        QCOMPARE(selection(window).anchor.block, BlockId{1});
        QCOMPARE(head(window).block, BlockId{2});
        click(window, at(2, 1));
        QCOMPARE(head(window), at(2, 1));
    }

    void aNewNoteHasTheCaretAndGivesItBack() {
        MainWindow window(text({u"word", u"end"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 4));
        press(window, "insertFootnote");
        QVERIFY(showsCaret(window));
        const Position inNote = head(window);
        QCOMPARE(inNote.offset, 1U); // behind the space that keeps it apart from its number
        type(window, "new");
        QVERIFY(showsCaret(window));
        QCOMPARE(head(window), (Position{inNote.block, 4}));
        const auto crossed = [&window](const Position& from) {
            return Geometry(window.session().layout().state()).acrossNote(from).value_or(Caret{}).position;
        };
        QCOMPARE(crossed(head(window)), at(1, 5));
        QCOMPARE(crossed(at(1, 5)), inNote);
        press(window, Qt::Key_Escape);
        QCOMPARE(head(window), at(1, 5));
        QVERIFY(showsCaret(window));
        press(window, "deleteFootnote");
        QCOMPARE(head(window), at(1, 4));
        QVERIFY(showsCaret(window));
    }

    void aNewNoteShowsItsCaretBeforeAllPagesAreThere() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 3000; ++i) {
            Paragraph each = p(u"text");
            each.id = {i};
            list.push_back(block(std::move(each)));
        }
        tools.clock = [] { return std::chrono::steady_clock::time_point(); };
        MainWindow window(withBody(pages(p()), BlockList(list)), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QVERIFY(window.session().editor().setSelection({at(2000, 4), at(2000, 4)}).ok());
        press(window, "insertFootnote");
        QVERIFY(!window.session().layout().state().isComplete());
        QVERIFY(showsCaret(window));
        type(window, "new");
        QVERIFY(showsCaret(window));
        const Caret inNote{head(window), Affinity::Before};
        QCOMPARE(inNote.position.offset, 4U);
        press(window, Qt::Key_Escape);
        QCOMPARE(head(window), at(2000, 5));
        QVERIFY(showsCaret(window));
        // An edit far before it leaves only the first pages.
        QVERIFY(window.session().editor().setSelection({at(1, 4), at(1, 4)}).ok());
        window.canvas().verticalScrollBar()->setValue(0);
        type(window, "x");
        LayoutController& layout = window.session().layout();
        const auto place = [&] { return Geometry(layout.state()).caretRect(inNote); };
        QVERIFY(!place());
        layout.ensureLaidOut(inNote.position);
        QVERIFY(place());
        QVERIFY(!layout.state().isComplete());
    }

    void theViewFollowsTheCaretInALongNote() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        tools.clock = [] { return std::chrono::steady_clock::time_point(); };
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 3000; ++i) {
            Paragraph each = p(u"text");
            each.id = {i};
            list.push_back(block(std::move(each)));
        }
        MainWindow window(withBody(pages(p()), BlockList(list)), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        window.canvas().setZoom(4);
        click(window, at(1, 4));
        press(window, "insertFootnote");
        const auto isCaretInView = [&window] {
            const QRect caret = window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRect();
            return caret.height() > 0 && window.canvas().viewport()->rect().contains(caret);
        };
        QVERIFY(isCaretInView());
        for (int i = 0; i < 14; ++i) {
            press(window, Qt::Key_Return);
            QVERIFY2(isCaretInView(), qPrintable(QString::number(i)));
            type(window, "a");
            QVERIFY2(isCaretInView(), qPrintable(QString::number(i)));
            QVERIFY(showsCaret(window));
        }
        const Geometry geometry(window.session().layout().state());
        const std::optional<PageRect> place = geometry.caretRect(window.canvas().caret());
        QVERIFY(place && place->page > 2); // five lines are on a page
        QVERIFY(!window.session().layout().state().isComplete());
    }
};

QTEST_MAIN(NotesTest)
#include "notes_test.moc"
