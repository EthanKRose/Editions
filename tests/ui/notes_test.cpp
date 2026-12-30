// Work with the text of footnotes on their pages.
#include "ui/editing.h"

#include <cstdint>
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
};

QTEST_MAIN(NotesTest)
#include "notes_test.moc"
