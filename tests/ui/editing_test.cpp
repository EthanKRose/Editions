#include "app/action_registry.h"
#include "app/main_window.h"
#include "app/page_canvas.h"
#include "core/commands/text.h"
#include "core/style/resolver.h"
#include "layout/geometry.h"
#include "ui/window_test.h"

#include <QAction>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPalette>
#include <QScopeGuard>
#include <QScrollBar>
#include <QStatusBar>
#include <QStyleHints>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// The text of the body, with a bar between paragraphs.
QString textOf(MainWindow& window) {
    QString result;
    for (const Leaf& leaf : Leaves(window.session().editor().document()).all)
        if (leaf.paragraph)
            result += (result.isNull() ? QString("") : QString("|")) +
                      QString::fromStdU16String((*leaf.paragraph)->text);
    return result;
}

Document text(std::initializer_list<std::u16string> paragraphs) {
    std::vector<Block> list;
    for (const std::u16string& each : paragraphs) {
        Paragraph made = p(each);
        made.id = {list.size() + 1};
        list.push_back(block(std::move(made)));
    }
    return withBody(pages(p()), BlockList(list));
}

Position at(std::uint64_t paragraph, std::uint32_t offset) { return {{paragraph}, offset}; }

// Presses the keys that this platform has for something. False if it has none.
bool press(MainWindow& window, QKeySequence::StandardKey key) {
    const QList<QKeySequence> keys = QKeySequence::keyBindings(key);
    if (keys.isEmpty())
        return false;
    QTest::keyClick(&window.canvas(), keys.front()[0].key(), keys.front()[0].keyboardModifiers());
    return true;
}
void press(MainWindow& window, Qt::Key key, Qt::KeyboardModifiers modifiers = {}) {
    QTest::keyClick(&window.canvas(), key, modifiers);
}
void press(MainWindow& window, const char* action) {
    for (const ActionRegistry::Entry& entry : window.registry().entries())
        if (entry.id == QLatin1String(action)) {
            const QKeyCombination keys = entry.action->shortcuts().front()[0];
            QTest::keyClick(&window.canvas(), keys.key(), keys.keyboardModifiers());
            return;
        }
    QFAIL(action);
}
void type(MainWindow& window, const QString& typed) { QTest::keyClicks(&window.canvas(), typed); }

const Selection& selection(MainWindow& window) { return window.session().editor().selection(); }
Position head(MainWindow& window) { return selection(window).head; }

// Where a caret is in the viewport; empty if it is nowhere.
QRectF placeOf(MainWindow& window, const Caret& caret) {
    const auto found = Geometry(window.session().layout().state()).caretRect(caret);
    if (!found)
        return {};
    const double scale = window.canvas().zoom() * 96 / 72;
    const QPointF corner = window.canvas().pageRect(found->page).topLeft();
    return {corner + QPointF(toPoints(found->rect.x), toPoints(found->rect.y)) * scale,
            QSizeF(1, toPoints(found->rect.height) * scale)};
}
// A point just behind this place in the text: in the left half of the letter there.
QPoint pointAt(MainWindow& window, Position position) {
    const QRectF place = placeOf(window, {position, Affinity::After});
    return (place.center() + QPointF(1, 0)).toPoint();
}
void click(MainWindow& window, Position position, Qt::KeyboardModifiers modifiers = {}) {
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, modifiers, pointAt(window, position));
}
// With a time of its own, so that no pause of the machine counts.
void send(MainWindow& window, QEvent::Type type, QPointF place, std::uint64_t time) {
    const bool isMove = type == QEvent::MouseMove, isRelease = type == QEvent::MouseButtonRelease;
    QMouseEvent event(type, place, window.canvas().viewport()->mapToGlobal(place),
                      isMove ? Qt::NoButton : Qt::LeftButton, isRelease ? Qt::NoButton : Qt::LeftButton, {});
    event.setTimestamp(time);
    QCoreApplication::sendEvent(window.canvas().viewport(), &event);
}
void doubleClick(MainWindow& window, Position position, bool isHeld = false) {
    const QPoint place = pointAt(window, position);
    send(window, QEvent::MouseButtonPress, place, 1000);
    send(window, QEvent::MouseButtonRelease, place, 1010);
    send(window, QEvent::MouseButtonDblClick, place, 1020);
    if (!isHeld)
        send(window, QEvent::MouseButtonRelease, place, 1030);
}

QImage shown(MainWindow& window) {
    return window.canvas().viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
}
QColor colorAt(const QImage& image, QPointF place) {
    return image.pixelColor((place * image.devicePixelRatio()).toPoint());
}
// Whether the caret is painted at its place, all the way down.
bool showsCaret(MainWindow& window) {
    const QRectF place = placeOf(window, window.canvas().caret());
    if (place.isNull())
        return false;
    const QImage image = shown(window);
    for (const double part : {0.1, 0.5, 0.9})
        if (colorAt(image, {std::round(place.x()) + 0.1, place.top() + place.height() * part}) != Qt::black)
            return false;
    return true;
}

bool isVisible(MainWindow& window, Position position) {
    const QRectF place = placeOf(window, {position, Affinity::Before});
    return !place.isNull() && window.canvas().viewport()->rect().toRectF().contains(place);
}

Ref<Paragraph> paragraph(MainWindow& window, std::size_t index) {
    return *Leaves(window.session().editor().document()).all.at(index).paragraph;
}

} // namespace

class EditingTest : public WindowTest {
    Q_OBJECT

private slots:
    // ---- Typing ----

    void typedTextIsInTheDocumentAndOneUndoStep() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        type(window, "Hello world");
        QCOMPARE(textOf(window), QString("Hello world"));
        QCOMPARE(head(window), at(1, 11));
        press(window, "undo");
        // Words may be steps of their own (SPEC 5.3); in the end nothing is left.
        while (window.session().editor().undoLabel())
            press(window, "undo");
        QCOMPARE(textOf(window), QString(""));
        press(window, "redo");
        QVERIFY(textOf(window).startsWith("Hello"));
    }

    void enterAndShiftEnter() {
        MainWindow window(text({u"onetwo"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        press(window, Qt::Key_Return);
        QCOMPARE(textOf(window), QString("one|two"));
        QCOMPARE(head(window).offset, 0U);
        press(window, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(textOf(window), QString("one|\ntwo"));
        QCOMPARE(head(window).offset, 1U);
        press(window, Qt::Key_Enter, Qt::KeypadModifier);
        QCOMPARE(textOf(window), QString("one|\n|two"));
    }

    void backspaceAndDelete() {
        MainWindow window(text({u"one two", u"e\u0301three four"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        press(window, Qt::Key_Backspace);
        QCOMPARE(textOf(window), QString::fromUtf16(u"on two|e\u0301three four"));
        press(window, Qt::Key_Delete);
        QCOMPARE(textOf(window), QString::fromUtf16(u"ontwo|e\u0301three four"));
        press(window, Qt::Key_Backspace, Qt::ShiftModifier);
        QCOMPARE(textOf(window), QString::fromUtf16(u"otwo|e\u0301three four"));
        click(window, at(2, 0));
        press(window, Qt::Key_Delete); // a whole grapheme
        QCOMPARE(textOf(window), QString("otwo|three four"));
        press(window, Qt::Key_Backspace); // the paragraph end
        QCOMPARE(textOf(window), QString("otwothree four"));
        QCOMPARE(head(window), at(1, 4));
    }

    void wordsAreDeleted() {
        MainWindow window(text({u"one two three four"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 8));
        QVERIFY(press(window, QKeySequence::DeleteStartOfWord));
        QCOMPARE(textOf(window), QString("one three four"));
        QVERIFY(press(window, QKeySequence::DeleteEndOfWord));
        QCOMPARE(textOf(window), QString("one  four"));
    }

    void typingReplacesTheSelection() {
        MainWindow window(text({u"one", u"two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        click(window, at(3, 2), Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(1, 1), at(3, 2)}));
        type(window, "X");
        QCOMPARE(textOf(window), QString("oXree"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one|two|three"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(3, 2)}));
        press(window, Qt::Key_Backspace);
        QCOMPARE(textOf(window), QString("oree"));
    }

    void onlyTextIsTyped() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        press(window, Qt::Key_Tab);
        QCOMPARE(textOf(window), QString("\t"));
        QVERIFY(window.canvas().hasFocus());
        for (const Qt::KeyboardModifier modifier : {Qt::ControlModifier, Qt::MetaModifier}) {
            QKeyEvent event(QEvent::KeyPress, Qt::Key_D, modifier, "d");
            QCoreApplication::sendEvent(&window.canvas(), &event);
        }
        for (const Qt::Key key : {Qt::Key_Escape, Qt::Key_F5, Qt::Key_Insert, Qt::Key_Backtab})
            press(window, key);
        QCOMPARE(textOf(window), QString("\t"));
        // Two units, and characters that are typed with AltGr, which Windows reports so.
        QKeyEvent emoji(QEvent::KeyPress, 0, {}, QString::fromUtf16(u"\U0001F600"));
        QCoreApplication::sendEvent(&window.canvas(), &emoji);
        QKeyEvent at(QEvent::KeyPress, Qt::Key_At, Qt::ControlModifier | Qt::AltModifier, "@");
#ifndef Q_OS_MACOS
        QCoreApplication::sendEvent(&window.canvas(), &at);
        QCOMPARE(textOf(window), QString::fromUtf16(u"\t\U0001F600@"));
#else
        QKeyEvent option(QEvent::KeyPress, Qt::Key_Aring, Qt::AltModifier, QString::fromUtf16(u"\u00E5"));
        QCoreApplication::sendEvent(&window.canvas(), &at); // Command and Option are no text
        QCoreApplication::sendEvent(&window.canvas(), &option);
        QCOMPARE(textOf(window), QString::fromUtf16(u"\t\U0001F600\u00E5"));
#endif
    }

    void aRefusedCommandSaysWhyAndChangesNothing() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        const auto changes = window.session().editor().onChange([&window](const Change&) {
            type(window, "y"); // no edits while observers are told
        });
        type(window, "x");
        QCOMPARE(textOf(window), QString("oxne"));
        QVERIFY2(window.statusBar()->currentMessage().isEmpty(),
                 qPrintable(window.statusBar()->currentMessage())); // the outer one has worked, and is later
        QString last;
        connect(&window.canvas(), &PageCanvas::message, this, [&last](const QString& text) {
            if (!text.isEmpty())
                last = text;
        });
        type(window, "z");
        QCOMPARE(textOf(window), QString("oxzne"));
        QCOMPARE(last, QString("Nothing was changed: no edits while observers are told."));
        window.canvas().run([](const EditContext&) -> Transaction { throw std::bad_alloc(); });
        QCOMPARE(window.statusBar()->currentMessage(), QString("Nothing was changed: out of memory."));
        QCOMPARE(textOf(window), QString("oxzne"));
    }

    // ---- Movement ----

    void movementKeys_data() {
        QTest::addColumn<int>("move");
        QTest::addColumn<int>("select");
        QTest::addColumn<int>("paragraph");
        QTest::addColumn<int>("offset");
        // From offset 5 of the second paragraph.
        const auto row = [](const char* name, QKeySequence::StandardKey move,
                            QKeySequence::StandardKey select, int paragraph, int offset) {
            QTest::newRow(name) << static_cast<int>(move) << static_cast<int>(select) << paragraph << offset;
        };
        row("left", QKeySequence::MoveToPreviousChar, QKeySequence::SelectPreviousChar, 2, 4);
        row("right", QKeySequence::MoveToNextChar, QKeySequence::SelectNextChar, 2, 6);
        row("word left", QKeySequence::MoveToPreviousWord, QKeySequence::SelectPreviousWord, 2, 4);
        row("word right", QKeySequence::MoveToNextWord, QKeySequence::SelectNextWord, 2, 7);
        row("up", QKeySequence::MoveToPreviousLine, QKeySequence::SelectPreviousLine, 1, 5);
        row("down", QKeySequence::MoveToNextLine, QKeySequence::SelectNextLine, 3, 5);
        row("line start", QKeySequence::MoveToStartOfLine, QKeySequence::SelectStartOfLine, 2, 0);
        row("line end", QKeySequence::MoveToEndOfLine, QKeySequence::SelectEndOfLine, 2, 13);
        row("start", QKeySequence::MoveToStartOfDocument, QKeySequence::SelectStartOfDocument, 1, 0);
        row("end", QKeySequence::MoveToEndOfDocument, QKeySequence::SelectEndOfDocument, 3, 10);
    }
    void movementKeys() {
        QFETCH(int, move);
        QFETCH(int, select);
        QFETCH(int, paragraph);
        QFETCH(int, offset);
        MainWindow window(text({u"first line", u"two six eight", u"third line"}), fakeTools());
        QVERIFY(isReady(window));
        const Position goal = at(static_cast<std::uint64_t>(paragraph), static_cast<std::uint32_t>(offset));
        click(window, at(2, 5));
        QCOMPARE(selection(window), (Selection{at(2, 5), at(2, 5)}));
        QVERIFY(press(window, static_cast<QKeySequence::StandardKey>(select)));
        QCOMPARE(selection(window), (Selection{at(2, 5), goal}));
        click(window, at(2, 5));
        QVERIFY(press(window, static_cast<QKeySequence::StandardKey>(move)));
        QCOMPARE(selection(window), (Selection{goal, goal}));
    }

    void leftAndRightFirstCollapseASelection() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        for (const bool isBackwards : {false, true}) {
            const auto select = [&] {
                click(window, at(1, isBackwards ? 5 : 2));
                click(window, at(1, isBackwards ? 2 : 5), Qt::ShiftModifier);
            };
            select();
            press(window, Qt::Key_Left);
            QCOMPARE(selection(window), (Selection{at(1, 2), at(1, 2)}));
            select();
            press(window, Qt::Key_Right);
            QCOMPARE(selection(window), (Selection{at(1, 5), at(1, 5)}));
        }
    }

    void arrowsFollowTheScreenInRightToLeftText() {
        Document document = text({u"\u05D0\u05D1\u05D2\u05D3"});
        document = withBody(document, withParagraph(body(document), {1}, [](Paragraph& each) {
                                each.props = ref(only(&ParagraphProps::rightToLeft, true));
                            }));
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        press(window, Qt::Key_Left);
        QCOMPARE(head(window), at(1, 1));
        press(window, Qt::Key_Left);
        press(window, Qt::Key_Left, Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(1, 2), at(1, 3)}));
        press(window, Qt::Key_Right);
        QCOMPARE(selection(window), (Selection{at(1, 2), at(1, 2)}));
        press(window, Qt::Key_Right);
        QCOMPARE(head(window), at(1, 1));
        press(window, Qt::Key_Backspace);
        QCOMPARE(textOf(window), QString::fromUtf16(u"\u05D1\u05D2\u05D3"));
    }

    void upAndDownKeepTheirHorizontalPlace() {
        MainWindow window(text({u"long line here", u"ab", u"long line here"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 9));
        press(window, Qt::Key_Down);
        QCOMPARE(head(window), at(2, 2));
        press(window, Qt::Key_Down, Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(2, 2), at(3, 9)}));
        press(window, Qt::Key_Up);
        press(window, Qt::Key_Left); // forgets it
        QCOMPARE(head(window), at(2, 1));
        press(window, Qt::Key_Down);
        QCOMPARE(head(window), at(3, 1));
        click(window, at(1, 9));
        press(window, Qt::Key_Down);
        type(window, "c"); // so does typing
        press(window, Qt::Key_Down);
        QCOMPARE(head(window), at(3, 3));
    }

    void theEndOfAWrappedLineIsNotTheStartOfTheNext() {
        // 20 letters fit on a line.
        MainWindow window(text({u"aaaaaaaaaabbbbbbbbbbcccccc"}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(press(window, QKeySequence::MoveToEndOfLine));
        QCOMPARE(window.canvas().caret(), (Caret{at(1, 20), Affinity::Before}));
        const double top = placeOf(window, window.canvas().caret()).top();
        QVERIFY(showsCaret(window));
        QVERIFY(press(window, QKeySequence::MoveToEndOfLine));
        QCOMPARE(head(window), at(1, 20));
        press(window, Qt::Key_Down);
        QVERIFY(press(window, QKeySequence::MoveToStartOfLine));
        QCOMPARE(window.canvas().caret(), (Caret{at(1, 20), Affinity::After}));
        QVERIFY(placeOf(window, window.canvas().caret()).top() > top);
        QVERIFY(showsCaret(window));
    }

    void theCaretStaysBesideWhatIsTyped() {
        MainWindow window(text({u"aaaaaaaaaa bbbbbbbb"}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(press(window, QKeySequence::MoveToEndOfLine));
        type(window, "bcc"); // the first ends the line
        QCOMPARE(head(window), at(1, 22));
        press(window, Qt::Key_Return, Qt::ShiftModifier);
        const Caret caret = window.canvas().caret();
        QVERIFY(placeOf(window, caret).top() > placeOf(window, {at(1, 22), Affinity::Before}).top());
        QVERIFY(showsCaret(window));
    }

    void pageKeysGoOneViewOnward() {
        MainWindow window(manyPages(60), fakeTools());
        QVERIFY(isReady(window));
        const PageCanvas& canvas = window.canvas();
        click(window, at(2, 1));
        const QRectF before = placeOf(window, canvas.caret());
        QVERIFY(press(window, QKeySequence::MoveToNextPage));
        QCOMPARE(canvas.verticalScrollBar()->value(), canvas.verticalScrollBar()->pageStep());
        const QRectF after = placeOf(window, canvas.caret());
        QVERIFY(std::abs(after.top() - before.top()) < 60); // a gap between pages has no lines
        QCOMPARE(after.left(), before.left());
        const Position there = head(window);
        QVERIFY(press(window, QKeySequence::SelectPreviousPage));
        QCOMPARE(canvas.verticalScrollBar()->value(), 0);
        QCOMPARE(selection(window).anchor, there);
        QVERIFY(head(window).block.value <= 4);
        for (int i = 0; i < 20; ++i)
            QVERIFY(press(window, QKeySequence::MoveToNextPage));
        QCOMPARE(head(window), at(300, 1));
        QVERIFY(isVisible(window, head(window)));
    }

    void selectAll() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QCOMPARE(selection(window), (Selection{at(1, 0), at(150, 4)}));
        QCOMPARE(window.canvas().verticalScrollBar()->value(), 0);
        type(window, "x");
        QCOMPARE(textOf(window), QString("x"));
    }

    // ---- Mouse ----

    void aClickPutsTheCaretWhereItIs() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        for (const double zoom : {1.0, 2.0, 0.5}) {
            window.canvas().setZoom(zoom);
            for (const Position position : {at(3, 2), at(7, 0), at(12, 4)}) {
                click(window, position);
                QCOMPARE(selection(window), (Selection{position, position}));
            }
        }
        // Beside the pages, too.
        QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, {}, QPoint(2, 2));
        QCOMPARE(head(window), at(1, 0));
        QTest::mouseClick(window.canvas().viewport(), Qt::RightButton, {}, pointAt(window, at(3, 2)));
        QCOMPARE(head(window), at(1, 0));
    }

    void aDragSelectsInBothDirections() {
        MainWindow window(text({u"one two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        send(window, QEvent::MouseButtonPress, pointAt(window, at(1, 4)), 1000);
        send(window, QEvent::MouseMove, pointAt(window, at(2, 3)), 1010);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(2, 3)}));
        send(window, QEvent::MouseMove, pointAt(window, at(1, 1)), 1020);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 1)}));
        send(window, QEvent::MouseButtonRelease, pointAt(window, at(1, 1)), 1030);
        send(window, QEvent::MouseMove, pointAt(window, at(2, 3)), 1040);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 1)}));
    }

    void aDragOutOfTheWindowScrolls() {
        MainWindow window(manyPages(15), fakeTools());
        QVERIFY(isReady(window));
        const QScrollBar& bar = *window.canvas().verticalScrollBar();
        send(window, QEvent::MouseButtonPress, pointAt(window, at(2, 1)), 1000);
        const QPointF below(600, window.canvas().viewport()->height() + 200);
        send(window, QEvent::MouseMove, below, 1010);
        QTRY_COMPARE(bar.value(), bar.maximum()); // without another event of the mouse
        QTRY_COMPARE(selection(window), (Selection{at(2, 1), at(75, 4)}));
        send(window, QEvent::MouseMove, QPointF(200, -300), 1020);
        QTRY_COMPARE(bar.value(), 0);
        send(window, QEvent::MouseMove, below, 1030);
        send(window, QEvent::MouseButtonRelease, below, 1040);
        const int left = bar.value();
        QTest::qWait(100);
        QCOMPARE(bar.value(), left);
    }

    void aDoubleClickSelectsAWord() {
        MainWindow window(text({u"one two, three", u""}), fakeTools());
        QVERIFY(isReady(window));
        doubleClick(window, at(1, 5));
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        // The right half of the last letter.
        const QPoint place = pointAt(window, at(1, 7)) - QPoint(3, 0);
        send(window, QEvent::MouseButtonDblClick, place, 5000);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        send(window, QEvent::MouseButtonRelease, place, 5010);
        doubleClick(window, at(2, 0));
        QCOMPARE(selection(window), (Selection{at(2, 0), at(2, 0)}));
    }

    void aDragAfterADoubleClickSelectsWholeWords() {
        MainWindow window(text({u"one two three four"}), fakeTools());
        QVERIFY(isReady(window));
        doubleClick(window, at(1, 5), true);
        send(window, QEvent::MouseMove, pointAt(window, at(1, 6)), 1100); // a hand is never still
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        send(window, QEvent::MouseMove, pointAt(window, at(1, 10)), 1110);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 13)}));
        send(window, QEvent::MouseMove, pointAt(window, at(1, 1)), 1120);
        QCOMPARE(selection(window), (Selection{at(1, 7), at(1, 0)}));
    }

    void aTripleClickSelectsAParagraph() {
        MainWindow window(text({u"first", u"one two three", u"last"}), fakeTools());
        QVERIFY(isReady(window));
        doubleClick(window, at(2, 5));
        const QPoint place = pointAt(window, at(2, 5));
        send(window, QEvent::MouseButtonPress, place, 1050);
        QCOMPARE(selection(window), (Selection{at(2, 0), at(2, 13)}));
        send(window, QEvent::MouseMove, pointAt(window, at(3, 1)), 1060);
        QCOMPARE(selection(window), (Selection{at(2, 0), at(3, 4)}));
        send(window, QEvent::MouseButtonRelease, place, 1070);
        // Later it is a new click.
        doubleClick(window, at(2, 5));
        send(window, QEvent::MouseButtonPress, place, 60'000);
        QCOMPARE(selection(window), (Selection{at(2, 5), at(2, 5)}));
    }

    void shiftClickMovesTheEndOfTheSelection() {
        MainWindow window(text({u"one two three"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 4));
        click(window, at(1, 7), Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        click(window, at(1, 1), Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 1)}));
    }

    void aClickOnAnOldPageMeansTheNewOne() {
        bool isSlow = false;
        std::chrono::steady_clock::time_point now;
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        tools.clock = [&] { return now += std::chrono::milliseconds{isSlow ? 10 : 0}; };
        MainWindow window(manyPages(60), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        LayoutController& layout = window.session().layout();
        layout.ensurePage(59);
        QVERIFY(layout.state().isComplete());
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        bar.setValue(bar.maximum());
        const QPoint place = pointAt(window, at(293, 2));
        isSlow = true; // the budget is over at once
        layout.setVisibleEnd(1);
        // Moves all lines by one, and removes the paragraph under the pointer.
        Editor& editor = window.session().editor();
        QVERIFY(editor.setSelection({at(1, 2), at(1, 2)}).ok());
        QVERIFY(editor.run(splitParagraph(editor.context())).ok());
        QVERIFY(!layout.state().isComplete());
        bar.setValue(bar.maximum());
        layout.setVisibleEnd(1);
        QVERIFY(layout.state().pages.size() < 50);
        QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, {}, place);
        QCOMPARE(head(window), at(292, 2));
        QVERIFY(layout.state().pages.size() > 50);
        // The keys go on where the new pages end.
        QVERIFY(editor.setSelection({at(1, 2), at(1, 2)}).ok());
        QVERIFY(editor.run(splitParagraph(editor.context())).ok());
        QVERIFY(!layout.state().isComplete());
        const Position end{layout.state().pages.back()->items.back().fragment->block, 0};
        QVERIFY(editor.setSelection({end, end}).ok());
        press(window, Qt::Key_Down);
        QCOMPARE(head(window), at(end.block.value + 1, 0));
        // The end of the document is reached at once as well.
        QVERIFY(editor.setSelection({at(1, 2), at(1, 2)}).ok());
        QVERIFY(editor.run(splitParagraph(editor.context())).ok());
        QVERIFY(!layout.state().isComplete());
        QVERIFY(press(window, QKeySequence::MoveToEndOfDocument));
        QCOMPARE(head(window), at(300, 4));
    }

    // ---- What is seen ----

    void theCaretBlinksAtTheRateOfTheSystem() {
        QCOMPARE(QGuiApplication::styleHints()->cursorFlashTime(), QApplication::cursorFlashTime());
        const int usual = QApplication::cursorFlashTime();
        const auto restore = qScopeGuard([usual] { QApplication::setCursorFlashTime(usual); });
        QApplication::setCursorFlashTime(40);
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        QTRY_VERIFY(!showsCaret(window));
        QTRY_VERIFY(showsCaret(window));
        QTRY_VERIFY(!showsCaret(window));
        type(window, "x"); // starts again
        QVERIFY(showsCaret(window));
        QTRY_VERIFY(!showsCaret(window));
        QApplication::setCursorFlashTime(0); // does not blink
        type(window, "x");
        QTest::qWait(100);
        QVERIFY(showsCaret(window));
    }

    void theCaretStandsWhereTheTextIs() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        for (const double zoom : {1.0, 0.5, 2.0}) {
            window.canvas().setZoom(zoom);
            click(window, at(7, 4));
            QVERIFY(showsCaret(window));
        }
        press(window, Qt::Key_Left, Qt::ShiftModifier);
        QVERIFY(!showsCaret(window)); // a selection
    }

    void theCaretFollowsTheTextToTheNextPage() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().setZoom(4);
        window.resize(700, 300);
        for (int i = 0; i < 12; ++i) {
            type(window, "line");
            press(window, Qt::Key_Return);
            QVERIFY(isVisible(window, head(window)));
            QVERIFY(showsCaret(window));
        }
        const auto place = Geometry(window.session().layout().state()).caretRect(window.canvas().caret());
        QVERIFY(place.has_value());
        QCOMPARE(place.value_or(PageRect()).page, std::size_t{2});
        QVERIFY(press(window, QKeySequence::MoveToStartOfDocument));
        QVERIFY(isVisible(window, at(1, 0)));
        // Sideways as well.
        type(window, "aaaaaaaaaaaaaaaaaaa");
        QVERIFY(isVisible(window, head(window)));
        // And back after scrolling away.
        window.canvas().verticalScrollBar()->setValue(window.canvas().verticalScrollBar()->maximum());
        QVERIFY(!isVisible(window, head(window)));
        press(window, Qt::Key_Left);
        QVERIFY(isVisible(window, head(window)));
    }

    void theSelectionIsSeenAndCanBeRead() {
        MainWindow window(text({u"HHHHHHHH"}), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().setZoom(3);
        QVERIFY(press(window, QKeySequence::SelectEndOfLine));
        const QRectF from = placeOf(window, {at(1, 0), Affinity::After});
        const QRectF to = placeOf(window, {at(1, 8), Affinity::Before});
        const QRect area = QRectF(from.topLeft(), to.bottomRight()).toRect();
        const auto look = [&] { // the back, and the darkest pixel
            const QImage image = shown(window);
            int darkest = 255;
            for (int x = area.left(); x < area.right(); ++x)
                darkest = std::min(darkest, colorAt(image, QPointF(x, area.center().y())).lightness());
            return std::pair(colorAt(image, area.topLeft() + QPoint(1, 1)), darkest);
        };
        const auto [active, text] = look();
        const QColor highlight = window.canvas().palette().color(QPalette::Active, QPalette::Highlight);
        QVERIFY(active != QColor(Qt::white));
        QVERIFY(std::abs(active.hueF() - highlight.hueF()) < 0.05F);
        QVERIFY(active.lightness() - text > 120); // black on something light
        QCOMPARE(colorAt(shown(window), area.bottomRight() + QPoint(5, 5)), QColor(Qt::white));

        QMainWindow other;
        QWidget* field = new QWidget(&other);
        field->setFocusPolicy(Qt::StrongFocus);
        other.setCentralWidget(field);
        other.show();
        other.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&other));
        QVERIFY(!window.canvas().hasFocus());
        const auto [inactive, stillText] = look();
        QVERIFY(inactive != QColor(Qt::white));
        QVERIFY(inactive.lightness() > active.lightness());
        QVERIFY(inactive.lightness() - stillText > 120);
    }

    void aWindowWithoutTheFocusHasNoCaret() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(showsCaret(window));
        window.canvas().clearFocus();
        QVERIFY(!showsCaret(window));
        window.canvas().setFocus();
        QVERIFY(showsCaret(window));
    }

    // ---- Formatting ----

    void boldItalicAndUnderlineByKey_data() {
        QTest::addColumn<QString>("action");
        for (const char* action : {"bold", "italic", "underline"})
            QTest::newRow(action) << QString(action);
    }
    void boldItalicAndUnderlineByKey() {
        QFETCH(QString, action);
        MainWindow window(text({u"one two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        const std::string id = action.toStdString();
        const auto isSet = [&](std::size_t index, std::uint32_t offset) {
            const Paragraph& found = *paragraph(window, index);
            const auto run = std::ranges::upper_bound(found.runs, offset, {}, &Run::end);
            const RunProps& props = *run->props;
            return id == "bold"     ? props.bold.value_or(false) && props.boldComplex.value_or(false)
                   : id == "italic" ? props.italic.value_or(false) && props.italicComplex.value_or(false)
                                    : props.underline.value_or(Underline{UnderlineStyle::None, {}}).style ==
                                          UnderlineStyle::Single;
        };
        const auto isChecked = [&] {
            for (const ActionRegistry::Entry& entry : window.registry().entries())
                if (entry.id == action)
                    return entry.action->isCheckable() && entry.action->isChecked();
            return false;
        };
        click(window, at(1, 4));
        click(window, at(1, 7), Qt::ShiftModifier);
        press(window, id.c_str());
        QVERIFY(!isSet(0, 0) && isSet(0, 4) && isSet(0, 6));
        QVERIFY(isChecked());
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        // Part of it: all of it is set first.
        click(window, at(1, 1));
        QVERIFY(!isChecked());
        click(window, at(2, 2), Qt::ShiftModifier);
        QVERIFY(!isChecked());
        press(window, id.c_str());
        QVERIFY(!isSet(0, 0) && isSet(0, 1) && isSet(0, 5) && isSet(1, 1) && !isSet(1, 2));
        QVERIFY(isChecked());
        press(window, id.c_str());
        QVERIFY(!isSet(0, 1) && !isSet(0, 5) && !isSet(1, 1));
        // For what is typed next.
        click(window, at(2, 5));
        press(window, id.c_str());
        QVERIFY(isChecked());
        type(window, "xy");
        QVERIFY(!isSet(1, 4) && isSet(1, 5) && isSet(1, 6));
        press(window, id.c_str());
        QVERIFY(!isChecked());
        type(window, "z");
        QVERIFY(isSet(1, 6) && !isSet(1, 7));
        QCOMPARE(textOf(window), QString("one two|threexyz"));
    }

    // The next text in an empty paragraph would have its look, so it counts.
    void anEmptyParagraphHasALookAsWell() {
        MainWindow window(text({u"", u"two"}), fakeTools());
        QVERIFY(isReady(window));
        const auto isBold = [&] {
            const auto& entries = window.registry().entries();
            return std::ranges::find(entries, QLatin1String("bold"), &ActionRegistry::Entry::id)
                ->action->isChecked();
        };
        doubleClick(window, at(2, 1));
        press(window, "bold");
        QVERIFY(isBold());
        press(window, "selectAll");
        QVERIFY(!isBold());
        press(window, "bold");
        QVERIFY(isBold());
    }

    void alignmentByKey() {
        MainWindow window(text({u"one", u"two"}), fakeTools());
        QVERIFY(isReady(window));
        const auto alignment = [&window](std::size_t index) {
            return StyleResolver()
                .paragraph(window.session().editor().document(), paragraph(window, index)->props)
                ->alignment.value_or(Alignment::Start);
        };
        for (const auto& [action, expected] :
             {std::pair("alignCenter", Alignment::Center), std::pair("alignRight", Alignment::End),
              std::pair("justify", Alignment::Justify), std::pair("alignLeft", Alignment::Start)}) {
            press(window, action);
            QCOMPARE(alignment(0), expected);
            QCOMPARE(alignment(1), Alignment::Start);
            for (const ActionRegistry::Entry& entry : window.registry().entries())
                if (entry.id.startsWith("align") || entry.id == "justify")
                    QCOMPARE(entry.action->isChecked(), entry.id == QLatin1String(action));
        }
        press(window, "alignCenter");
        press(window, "undo");
        QCOMPARE(alignment(0), Alignment::Start);
    }

    void leftAndRightAreSidesOfThePage() {
        Document document = text({u"\u05D0\u05D1", u"two"});
        document = withBody(document, withParagraph(body(document), {1}, [](Paragraph& each) {
                                each.props = ref(only(&ParagraphProps::rightToLeft, true));
                            }));
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        const auto checked = [&window] {
            QStringList result;
            for (const ActionRegistry::Entry& entry : window.registry().entries())
                if (entry.action->isChecked())
                    result += entry.id;
            return result;
        };
        const double left = placeOf(window, {at(2, 0), Affinity::After}).x(), right = left + 100 * 96 / 72.0;
        const auto start = [&] { return placeOf(window, {at(1, 0), Affinity::After}).x(); }; // of the text
        QCOMPARE(checked(), QStringList("alignRight"));
        QVERIFY(std::abs(start() - right) < 1);
        press(window, "alignLeft");
        QCOMPARE(checked(), QStringList("alignLeft"));
        QVERIFY(start() < left + 20);
        press(window, "alignRight");
        QCOMPARE(checked(), QStringList("alignRight"));
        QVERIFY(std::abs(start() - right) < 1);
        press(window, "selectAll");
        press(window, "alignLeft"); // both, whatever their direction
        QVERIFY(start() < left + 20);
        QCOMPARE(placeOf(window, {at(2, 0), Affinity::After}).x(), left);
    }

    void onlyWhatIsPossibleIsEnabled() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        const auto isEnabled = [&window](const char* id) {
            for (const ActionRegistry::Entry& entry : window.registry().entries())
                if (entry.id == QLatin1String(id))
                    return entry.action->isEnabled();
            return false;
        };
        QVERIFY(!isEnabled("undo") && !isEnabled("redo") && isEnabled("selectAll"));
        type(window, "a");
        QVERIFY(isEnabled("undo") && !isEnabled("redo"));
        press(window, "undo");
        QVERIFY(!isEnabled("undo") && isEnabled("redo"));
        press(window, "redo");
        QCOMPARE(textOf(window), QString("a"));
    }
};

QTEST_MAIN(EditingTest)
#include "editing_test.moc"
