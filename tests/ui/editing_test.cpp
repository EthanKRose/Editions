#include "app/action_registry.h"
#include "app/main_window.h"
#include "app/page_canvas.h"
#include "core/commands/find.h"
#include "core/commands/text.h"
#include "core/style/resolver.h"
#include "layout/geometry.h"
#include "ui/editing.h"

#include <QAction>
#include <QBackingStore>
#include <QClipboard>
#include <QImage>
#include <QInputMethodEvent>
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
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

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
            QKeyEvent event(QEvent::KeyPress, Qt::Key_Semicolon, modifier, ";"); // which is no shortcut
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

    void allOfAKeyMustBeText() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        const auto send = [&window](int key, Qt::KeyboardModifiers modifiers, const QString& typed) {
            QKeyEvent event(QEvent::KeyPress, key, modifiers, typed);
            QCoreApplication::sendEvent(&window.canvas(), &event);
        };
        send(Qt::Key_Backtab, Qt::ShiftModifier, "\t"); // as some platforms report it
        send(0, {}, QString("a") + QChar(1) + QChar('\r'));
        send(0, {}, QString(QChar(0xF700))); // an arrow key of macOS
        send(0, {}, QString("a") + QChar(0xD800));
        QCOMPARE(textOf(window), QString(""));
        send(0, {}, QString::fromUtf16(u"\uF8FF")); // the logo of Apple, which its keyboards have
        send(0, {}, QString::fromUtf16(u"e\u0301"));
        QCOMPARE(textOf(window), QString::fromUtf16(u"\uF8FFe\u0301"));
    }

    void aLayoutThatFailedIsStillSaidAfterTheCommand() {
        class Failing final : public TextShaper {
        public:
            explicit Failing(const std::atomic<bool>& isFailing) : isFailing_(isFailing) {}
            Ref<ShapedText> shape(std::u16string_view text, std::span<const StyledSpan> spans,
                                  Direction base) override {
                if (isFailing_)
                    throw std::bad_alloc();
                return shaper_.shape(text, spans, base);
            }
            std::span<const Cluster> clusters(const ShapedText& text) const override {
                return shaper_.clusters(text);
            }
            LineGlyphs line(const ShapedText& text, std::uint32_t begin, std::uint32_t end) override {
                return shaper_.line(text, begin, end);
            }
            FontMetrics metrics(const FontRequest& font) override { return shaper_.metrics(font); }

        private:
            FakeShaper shaper_;
            const std::atomic<bool>& isFailing_;
        };
        std::atomic<bool> isFailing = false;
        LayoutTools tools = fakeTools();
        tools.makeShaper = [&isFailing] { return std::make_unique<Failing>(isFailing); };
        MainWindow window(text({u"one"}), tools);
        QVERIFY(isReady(window));
        isFailing = true;
        type(window, "x");
        QCOMPARE(textOf(window), QString("xone"));
        QCOMPARE(window.statusBar()->currentMessage(),
                 QString("Not all pages can be shown. The text is safe."));
        isFailing = false;
        type(window, "y");
        QTRY_COMPARE(window.statusBar()->currentMessage(), QString(""));
        QCOMPARE(textOf(window), QString("xyone"));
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

    void aSelectionCollapsesToItsSideOnTheScreen() {
        MainWindow window(text({u"abc \u05D0\u05D1\u05D2 def", u"aaaaaaaaaaaaaaaaaaaabbbb"}), fakeTools());
        QVERIFY(isReady(window));
        const auto xAfter = [&](Position from, Position to, Qt::Key key) {
            if (!window.session().editor().setSelection({from, to}).ok())
                return -1.0;
            press(window, key);
            return placeOf(window, window.canvas().caret()).x();
        };
        const double left = placeOf(window, {at(1, 0), Affinity::After}).x(), letter = 5 * 96 / 72.0;
        for (const auto& [from, to] : {std::pair(at(1, 4), at(1, 7)), std::pair(at(1, 7), at(1, 4))}) {
            QVERIFY(std::abs(xAfter(from, to, Qt::Key_Left) - (left + 4 * letter)) < 0.1);
            QVERIFY(std::abs(xAfter(from, to, Qt::Key_Right) - (left + 7 * letter)) < 0.1);
        }
        xAfter(at(2, 15), at(2, 22), Qt::Key_Left); // on two lines, the first end is that on the left
        QCOMPARE(head(window), at(2, 15));
        xAfter(at(2, 15), at(2, 22), Qt::Key_Right);
        QCOMPARE(head(window), at(2, 22));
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

    void pageKeysPassPagesThatAreAlmostEmpty_data() {
        QTest::addColumn<int>("above");
        QTest::newRow("empty below") << 0;
        QTest::newRow("empty above") << 40;
    }
    void pageKeysPassPagesThatAreAlmostEmpty() {
        QFETCH(int, above);
        Document document = text({u"one", u"two", u"three", u"four"});
        ParagraphProps props;
        props.pageBreakBefore = true;
        props.spaceBefore = pt(above);
        for (std::uint64_t i = 1; i <= 4; ++i)
            document = withBody(document, withParagraph(body(document), {i},
                                                        [&](Paragraph& each) { each.props = ref(props); }));
        MainWindow window(document, fakeTools());
        window.resize(700, 250);
        QVERIFY(isReady(window));
        window.canvas().setZoom(4); // a page is higher than the view
        for (std::uint64_t i = 2; i <= 4; ++i) {
            QVERIFY(press(window, QKeySequence::MoveToNextPage));
            QCOMPARE(head(window).block.value, i);
            QVERIFY(isVisible(window, head(window)));
        }
        for (std::uint64_t i = 3; i >= 1; --i) {
            QVERIFY(press(window, QKeySequence::MoveToPreviousPage));
            QCOMPARE(head(window).block.value, i);
            QVERIFY(isVisible(window, head(window)));
        }
        QVERIFY(press(window, QKeySequence::SelectNextPage));
        QCOMPARE(selection(window).anchor.block.value, std::uint64_t{1});
        QCOMPARE(head(window).block.value, std::uint64_t{2});
    }

    void pageKeysKeepTheirHorizontalPlace() {
        MainWindow window(text({u"long line here",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"ab",
                                u"long line here"}),
                          fakeTools());
        window.resize(600, 250);
        QVERIFY(isReady(window));
        click(window, at(1, 9));
        QVERIFY(press(window, QKeySequence::MoveToNextPage));
        QCOMPARE(head(window).offset, 2U);
        for (int i = 0; i < 10; ++i)
            QVERIFY(press(window, QKeySequence::MoveToNextPage));
        QCOMPARE(head(window), at(20, 9));
        for (int i = 0; i < 10; ++i)
            QVERIFY(press(window, QKeySequence::MoveToPreviousPage));
        QCOMPARE(head(window), at(1, 9));
    }

    // A key that has nowhere to go needs no more pages than there are, and one that has only the next.
    void keysLayOutOnlyWhereTheyGo() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        tools.clock = [] { return std::chrono::steady_clock::time_point(); };
        MainWindow window(manyPages(200), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        const LayoutState& state = window.session().layout().state();
        const std::size_t before = state.pages.size();
        QVERIFY(before < 100);
        for (const auto key : {QKeySequence::MoveToStartOfLine, QKeySequence::MoveToPreviousChar,
                               QKeySequence::MoveToPreviousWord, QKeySequence::MoveToPreviousLine,
                               QKeySequence::MoveToStartOfDocument, QKeySequence::MoveToPreviousPage}) {
            press(window, key);
            QCOMPARE(head(window), at(1, 0));
            QCOMPARE(state.pages.size(), before);
        }
        press(window, QKeySequence::MoveToEndOfLine);
        press(window, QKeySequence::MoveToEndOfLine);
        QCOMPARE(head(window), at(1, 4));
        QCOMPARE(state.pages.size(), before);
        for (const auto key :
             {QKeySequence::MoveToNextChar, QKeySequence::MoveToNextWord, QKeySequence::MoveToNextLine}) {
            const std::size_t pages = state.pages.size();
            const Position end{state.pages.back()->items.back().fragment->block, 4};
            QVERIFY(window.session().editor().setSelection({end, end}).ok());
            QVERIFY(press(window, key));
            QCOMPARE(head(window).block.value, end.block.value + 1);
            QVERIFY(state.pages.size() > pages && state.pages.size() <= pages + 2);
        }
    }

    void formattingALongSelectionStaysWhereTheViewIs() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        tools.clock = [] { return std::chrono::steady_clock::time_point(); };
        MainWindow window(manyPages(200), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        LayoutController& layout = window.session().layout();
        const QScrollBar& bar = *window.canvas().verticalScrollBar();
        press(window, "selectAll");
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1000, 4)}));
        QVERIFY(!layout.state().isComplete());
        for (const char* command : {"bold", "alignCenter", "undo", "undo", "redo"}) {
            layout.ensurePage(199);
            QVERIFY(layout.state().isComplete());
            press(window, command);
            QCOMPARE(selection(window), (Selection{at(1, 0), at(1000, 4)}));
            QCOMPARE(bar.value(), 0);
            QVERIFY2(!layout.state().isComplete(), command);
        }
        // A caret is shown.
        type(window, "x");
        press(window, "undo");
        QVERIFY(window.session().editor().setSelection({at(900, 1), at(900, 1)}).ok());
        type(window, "x");
        QVERIFY(isVisible(window, head(window)));
        window.canvas().verticalScrollBar()->setValue(0);
        press(window, "undo");
        QVERIFY(isVisible(window, head(window)));
    }

    // The pages far down are old ones until the worker is done, but they show the same text.
    void aLongSelectionStaysMarkedFarDownAfterACommand() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        std::chrono::steady_clock::time_point now;
        tools.clock = [&now] { return now += std::chrono::milliseconds{3}; }; // the budget ends at once
        MainWindow window(manyPages(200), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        LayoutController& layout = window.session().layout();
        const auto layOutAll = [&layout] {
            layout.ensurePage(199);
            return layout.state().isComplete();
        };
        QVERIFY(layOutAll());
        press(window, "selectAll");
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        bar.setValue(bar.maximum());
        QVERIFY(isVisible(window, at(999, 4)));
        QPointF onPage; // the selected end of a paragraph, where no ink is
        const auto findPlace = [&] {
            onPage = placeOf(window, {at(999, 4), Affinity::Before}).topLeft() + QPointF(1.5, 3) -
                     window.canvas().pageRect(199).topLeft();
        };
        findPlace();
        const auto isMarked = [&](std::size_t page) {
            const QPointF place = window.canvas().pageRect(page).topLeft() + onPage;
            return window.canvas().viewport()->rect().toRectF().contains(place) &&
                   colorAt(shown(window), place) != QColor(Qt::white);
        };
        QVERIFY(isMarked(199));
        for (const char* command : {"bold", "undo", "redo", "alignCenter", "alignLeft"}) {
            QVERIFY(layOutAll());
            findPlace();
            press(window, command);
            QVERIFY(!layout.state().isComplete());
            QVERIFY2(isMarked(199), command);
        }
        bar.setValue(bar.maximum() / 2); // where no mark was before
        QVERIFY(!layout.state().isComplete());
        QVERIFY(isMarked(window.canvas().currentPage()));
        // After an undo, the selection can reach over more text than an old page has.
        QVERIFY(layOutAll());
        window.canvas().run([](const EditContext& context) { return replaceAll(context, {u"line"}, u"li"); });
        QVERIFY(layOutAll());
        bar.setValue(bar.maximum());
        onPage = placeOf(window, {at(999, 2), Affinity::Before}).topLeft() + QPointF(1.5, 3) -
                 window.canvas().pageRect(199).topLeft();
        press(window, "undo");
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1000, 4)}));
        QVERIFY(!layout.state().isComplete());
        QVERIFY(isMarked(199));
    }

    void undoShowsWhereASelectionBegins() {
        LayoutTools tools = fakeTools();
        tools.workerDelay = std::chrono::hours{1};
        tools.clock = [] { return std::chrono::steady_clock::time_point(); };
        MainWindow window(manyPages(200), tools);
        window.show();
        window.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        LayoutController& layout = window.session().layout();
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        layout.ensurePage(199);
        const Selection long_{at(300, 1), at(1000, 2)}, backwards{at(1000, 2), at(300, 1)};
        for (const Selection& each : {long_, backwards}) {
            QVERIFY(window.session().editor().setSelection(each).ok());
            press(window, "bold");
            for (const char* command : {"undo", "redo"}) {
                layout.ensurePage(199);
                QVERIFY(layout.state().isComplete());
                bar.setValue(0);
                press(window, command);
                QCOMPARE(selection(window), each);
                QVERIFY2(isVisible(window, at(300, 1)), command);
                QVERIFY(layout.state().pages.size() < 70); // it is on page 60
                // Some of it is visible: the view stays.
                layout.ensurePage(199);
                bar.setValue(bar.maximum());
                const int before = bar.value();
                press(window, command == std::string_view("undo") ? "redo" : "undo");
                QCOMPARE(bar.value(), before);
                press(window, command);
            }
        }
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

    void aChangeOfTheDocumentEndsADrag_data() {
        QTest::addColumn<QString>("action"); // empty: typing
        for (const char* action : {"", "undo", "redo", "cut", "paste", "bold", "input method", "elsewhere"})
            QTest::newRow(*action ? action : "typing") << QString(action);
    }
    void aChangeOfTheDocumentEndsADrag() {
        QFETCH(QString, action);
        MainWindow window(text({u"one two three"}), fakeTools());
        QVERIFY(isReady(window));
        type(window, "a");
        if (action == "redo")
            press(window, "undo");
        if (action == "paste")
            QGuiApplication::clipboard()->setText("pasted");
        send(window, QEvent::MouseButtonPress, pointAt(window, at(1, 5)), 1000);
        send(window, QEvent::MouseMove, pointAt(window, at(1, 8)), 1010);
        const QString before = textOf(window);
        if (action.isEmpty()) {
            type(window, "XY");
        } else if (action == "input method") {
            QInputMethodEvent event;
            event.setCommitString("XY");
            QCoreApplication::sendEvent(&window.canvas(), &event);
        } else if (action == "elsewhere") {
            Editor& editor = window.session().editor();
            QVERIFY(editor.run(insertText(editor.context(), u"XY")).ok());
        } else {
            press(window, action.toStdString().c_str());
        }
        QVERIFY(action == "bold" || textOf(window) != before);
        const Selection left = selection(window);
        send(window, QEvent::MouseMove, pointAt(window, at(1, 1)), 1020);
        QCOMPARE(selection(window), left);
    }

    void typingEndsTheScrollingOfADrag() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        const QScrollBar& bar = *window.canvas().verticalScrollBar();
        send(window, QEvent::MouseButtonPress, pointAt(window, at(2, 1)), 1000);
        send(window, QEvent::MouseMove, QPointF(600, window.canvas().viewport()->height() + 20), 1010);
        QTRY_VERIFY(bar.value() > 0);
        type(window, "x");
        const int left = bar.value();
        QTest::qWait(100);
        QCOMPARE(bar.value(), left);
    }

    void aDragWithoutTheButtonIsOver() { // the release went to another window
        MainWindow window(text({u"one two three"}), fakeTools());
        QVERIFY(isReady(window));
        send(window, QEvent::MouseButtonPress, pointAt(window, at(1, 4)), 1000);
        send(window, QEvent::MouseMove, pointAt(window, at(1, 7)), 1010);
        for (const Qt::MouseButtons buttons : {Qt::MouseButtons(), Qt::MouseButtons(Qt::LeftButton)}) {
            const QPointF place = pointAt(window, at(1, 1));
            QMouseEvent move(QEvent::MouseMove, place, window.canvas().viewport()->mapToGlobal(place),
                             Qt::NoButton, buttons, {});
            QCoreApplication::sendEvent(window.canvas().viewport(), &move);
            QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        }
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

    // What was painted bit by bit is what painting all of it gives.
    void allThatChangesIsPaintedAgain() {
        const int usual = QApplication::cursorFlashTime();
        const auto restore = qScopeGuard([usual] { QApplication::setCursorFlashTime(usual); });
        QApplication::setCursorFlashTime(0);
        MainWindow window(manyPages(3), fakeTools());
        QVERIFY(isReady(window));
        const auto onScreen = [&window] { // null where the platform has no picture of it
            const auto* store = dynamic_cast<const QImage*>(window.backingStore()->paintDevice());
            return store ? store->copy() : QImage();
        };
        const auto isRight = [&] {
            QCoreApplication::processEvents();
            const QImage painted = onScreen();
            window.canvas().viewport()->repaint();
            return !painted.isNull() && painted == onScreen();
        };
        QVERIFY(isRight());
        click(window, at(3, 2));
        QVERIFY(isRight());
        for (const Qt::Key key : {Qt::Key_Right, Qt::Key_Down, Qt::Key_Backspace, Qt::Key_Return}) {
            press(window, key);
            QVERIFY(isRight());
        }
        type(window, "x");
        QVERIFY(isRight());
        press(window, Qt::Key_Left, Qt::ShiftModifier);
        QVERIFY(isRight());
        press(window, Qt::Key_Left);
        QVERIFY(isRight());
        press(window, "undo");
        QVERIFY(isRight());
        window.canvas().verticalScrollBar()->setValue(40);
        QVERIFY(isRight());
        window.canvas().clearFocus();
        QVERIFY(isRight());
    }

    void aLongSelectionIsSeenWhereverTheViewGoes() {
        MainWindow window(manyPages(30), fakeTools());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        const auto isMarked = [&window](Position place) {
            const QPointF inside = placeOf(window, {place, Affinity::After}).topLeft() + QPointF(1, 1);
            return isVisible(window, place) && colorAt(shown(window), inside) != QColor(Qt::white);
        };
        QVERIFY(isMarked(at(1, 0)));
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        bar.setValue(bar.maximum());
        QVERIFY(isMarked(at(150, 0)));
        window.canvas().setZoom(0.5);
        QVERIFY(isMarked(at(150, 0)));
        bar.setValue(0);
        QVERIFY(isMarked(at(1, 0)));
        window.resize(window.width(), 1000);
        QCoreApplication::processEvents();
        std::uint64_t last = 1;
        while (isVisible(window, at(last + 1, 0)))
            ++last;
        QVERIFY(isMarked(at(last, 0)));
        press(window, Qt::Key_Left, Qt::ShiftModifier);
        QVERIFY(!isVisible(window, at(1, 0)));
        QVERIFY(isMarked(at(149, 0)));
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

    void theCaretAndTheSelectionAreSeenOnDarkShading() {
        QApplication::setCursorFlashTime(0);
        const Shading dark{ShadingPattern::Clear, 0, {}, {false, 0x101010}};
        Document document = text({u"HHHHHHHH", u"HHHHHHHH", u"HHHHHHHH"});
        BlockList blocks = body(document);
        blocks = withParagraph(
            blocks, {1}, [&](Paragraph& each) { each.props = ref(only(&ParagraphProps::shading, dark)); });
        blocks = withParagraph(blocks, {2}, [&](Paragraph& each) {
            each = withRuns(each, [&](RunProps& run) { run.shading = dark; });
        });
        MainWindow window(withBody(document, blocks), fakeTools());
        QVERIFY(isReady(window));
        for (const double zoom : {1.0, 3.0})
            for (const std::uint64_t paragraph : {1U, 2U, 3U}) {
                window.canvas().setZoom(zoom);
                click(window, at(paragraph, 2));
                const bool isDark = paragraph != 3;
                QCOMPARE(showsCaret(window), !isDark);
                QCOMPARE(showsCaret(window, Qt::white), isDark);
            }
        for (const std::uint64_t paragraph : {1U, 2U}) { // where the shading begins, beside the paper
            click(window, at(paragraph, 0));
            const QRectF place = placeOf(window, window.canvas().caret());
            const QImage image = shown(window);
            const double x = std::round(place.x());
            const auto isLight = [&](double beside) {
                return colorAt(image, {x + beside + 0.1, place.center().y()}).lightness() > 128;
            };
            QVERIFY(!isLight(0) && isLight(1) && !isLight(2));
        }
        for (const std::uint64_t paragraph : {1U, 2U}) {
            click(window, at(paragraph, 2));
            const QRectF from = placeOf(window, {at(paragraph, 4), Affinity::After});
            const QPointF back = from.topLeft() + QPointF(1, 1), middle = from.center();
            const auto lightest = [&] { // of the letter
                const QImage image = shown(window);
                int result = 0;
                for (int x = 0; x < 10; ++x)
                    result = std::max(result, colorAt(image, middle + QPointF(x, 0)).lightness());
                return result;
            };
            const int ground = colorAt(shown(window), back).lightness();
            QVERIFY(ground < 30);
            press(window, "selectAll");
            for (const bool hasFocus : {true, false}) {
                hasFocus ? window.canvas().setFocus() : window.canvas().clearFocus();
                const int marked = colorAt(shown(window), back).lightness();
                QVERIFY(marked > ground + 25);
                QVERIFY(lightest() > marked + 90); // it can be read
            }
            window.canvas().setFocus();
        }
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

    void aRefusedSwitchStaysAsItWas() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        const auto& entries = window.registry().entries();
        QAction& bold =
            *std::ranges::find(entries, QLatin1String("bold"), &ActionRegistry::Entry::id)->action;
        Editor& editor = window.session().editor();
        int count = 0;
        const auto changes = editor.onChange([&](const Change&) { // which refuses all commands
            bold.trigger();
            ++count;
        });
        QVERIFY(editor.run(insertText(editor.context(), u"x")).ok());
        QCOMPARE(count, 1);
        QVERIFY(!bold.isChecked());
    }

    void aSwitchLeavesTheCaretOnItsLine() {
        MainWindow window(text({u"aaaaaaaaaaaaaaaaaaaabbbb"}), fakeTools());
        QVERIFY(isReady(window));
        for (const char* action : {"bold", "alignCenter", "alignRight", "justify"}) {
            QVERIFY(press(window, QKeySequence::MoveToStartOfDocument));
            QVERIFY(press(window, QKeySequence::MoveToEndOfLine));
            QCOMPARE(window.canvas().caret(), (Caret{at(1, 20), Affinity::Before}));
            press(window, action);
            QCOMPARE(window.canvas().caret(), (Caret{at(1, 20), Affinity::Before}));
        }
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

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    EditingTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "editing_test.moc"
