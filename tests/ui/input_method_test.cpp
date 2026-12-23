#include "core/commands/text.h"
#include "ui/editing.h"

#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QInputMethodQueryEvent>
#include <QScrollBar>
#include <QTextCharFormat>
#ifdef DE_HAS_GUI_PRIVATE
#include <private/qinputmethod_p.h>
#include <qpa/qplatforminputcontext.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

using Attributes = QList<QInputMethodEvent::Attribute>;

QInputMethodEvent::Attribute caretAt(int offset, bool isShown = true) {
    return {QInputMethodEvent::Cursor, offset, isShown ? 1 : 0};
}
QInputMethodEvent::Attribute marked(int from, int length, const QColor& color) {
    QTextCharFormat format;
    format.setBackground(color);
    return {QInputMethodEvent::TextFormat, from, length, format};
}

void compose(MainWindow& window, const QString& text, const Attributes& attributes = {}) {
    QInputMethodEvent event(text, attributes);
    QCoreApplication::sendEvent(&window.canvas(), &event);
}
// Commits text in the place of a range that counts from the caret, or from where the selection was, and may
// go on composing.
void commit(MainWindow& window, const QString& text, int from = 0, int length = 0,
            const QString& composing = {}) {
    QInputMethodEvent event(composing, {});
    event.setCommitString(text, from, length);
    QCoreApplication::sendEvent(&window.canvas(), &event);
}

// The text that the pages show, with a bar between paragraphs.
QString shownText(MainWindow& window) {
    QStringList result;
    for (const Leaf& leaf : window.session().layout().state().leaves->all)
        result += QString::fromStdU16String((*leaf.paragraph)->text);
    return result.join('|');
}
void select(MainWindow& window, Position from, Position to) {
    click(window, from);
    click(window, to, Qt::ShiftModifier);
}
template <class Value> Value ask(MainWindow& window, Qt::InputMethodQuery query) {
    QInputMethodQueryEvent event(query);
    QCoreApplication::sendEvent(&window.canvas(), &event);
    return event.value(query).value<Value>();
}

// Stands in for the input method of a platform. They differ in what they do when they are told to stop.
#ifdef DE_HAS_GUI_PRIVATE
class Platform : public QPlatformInputContext {
public:
    enum class Kind : std::uint8_t {
        Silent,         // sends nothing; the text field has the text
        CommitsAtOnce,  // when told to commit, as on macOS
        CommitsAtReset, // only then, as on Windows
    };
    Platform(MainWindow& window, Kind kind)
        : window_(window), kind_(kind), input_(*QInputMethodPrivate::get(QGuiApplication::inputMethod())) {
        input_.testContext = this;
    }
    Platform(const Platform&) = delete;
    Platform(Platform&&) = delete;
    Platform& operator=(const Platform&) = delete;
    Platform& operator=(Platform&&) = delete;
    ~Platform() override { input_.testContext = nullptr; }

    void compose(const QString& text) {
        text_ = text;
        ::compose(window_, text);
    }
    bool isComposing() const { return !text_.isEmpty(); }

    bool isValid() const override { return true; }
    void commit() override {
        if (kind_ == Kind::CommitsAtOnce)
            send();
    }
    void reset() override {
        if (kind_ == Kind::CommitsAtReset)
            send();
        text_.clear();
    }

private:
    void send() {
        if (const QString text = std::exchange(text_, {}); !text.isEmpty())
            ::commit(window_, text);
    }

    MainWindow& window_;
    Kind kind_;
    QInputMethodPrivate& input_;
    QString text_;
};
constexpr std::pair<const char*, Platform::Kind> platforms[] = {{"silent", Platform::Kind::Silent},
                                                                {"at once", Platform::Kind::CommitsAtOnce},
                                                                {"at reset", Platform::Kind::CommitsAtReset}};
#else
class Platform { // only the kind that sends nothing, which needs no private headers of Qt
public:
    enum class Kind : std::uint8_t { Silent };
    Platform(MainWindow& window, Kind /*kind*/) : window_(window) {}
    void compose(const QString& text) { ::compose(window_, text); }
    void reset() {}
    static bool isComposing() { return false; }

private:
    MainWindow& window_;
};
constexpr std::pair<const char*, Platform::Kind> platforms[] = {{"silent", Platform::Kind::Silent}};
#endif

} // namespace

class InputMethodTest : public WindowTest {
    Q_OBJECT

private slots:
    // ---- The preview ----

    void composingShowsTheTextAndChangesNothing() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(text({u"one two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 4));
        const Document before = window.session().editor().document();
        const double left = window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRectF().x();
        for (const char16_t* each : {u"k", u"\u304B", u"\u304B\u306A"}) {
            compose(window, QString::fromUtf16(each));
            QCOMPARE(shownText(window), "one " + QString::fromUtf16(each) + "two|three");
        }
        QCOMPARE(textOf(window), QString("one two|three"));
        QVERIFY(window.session().editor().document() == before);
        QCOMPARE(head(window), at(1, 4));
        QVERIFY(!window.session().editor().isModified());
        QVERIFY(!window.session().editor().undoLabel());
        // The caret stands behind it.
        const double now = window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRectF().x();
        QVERIFY(std::abs(now - placeOf(window, {at(1, 6), Affinity::Before}).x()) < 1);
        QVERIFY(now > left);
    }

    void aCommitIsOneUndoStep() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        type(window, "ab");
        for (const char* each : {"n", "ni", "ni h", "ni hao"})
            compose(window, each);
        commit(window, QString::fromUtf16(u"\u4F60\u597D"));
        QCOMPARE(textOf(window), QString::fromUtf16(u"ab\u4F60\u597D"));
        QCOMPARE(shownText(window), textOf(window));
        QCOMPARE(head(window), at(1, 4));
        type(window, "c");
        press(window, "undo");
        QCOMPARE(textOf(window), QString::fromUtf16(u"ab\u4F60\u597D"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("ab"));
        QCOMPARE(shownText(window), QString("ab"));
        press(window, "redo");
        QCOMPARE(textOf(window), QString::fromUtf16(u"ab\u4F60\u597D"));
    }

    void anEmptyCompositionIsACancelledOne() {
        MainWindow window(text({u"one", u"two"}), fakeTools());
        QVERIFY(isReady(window));
        const LayoutState before = window.session().layout().state();
        select(window, at(1, 1), at(2, 1));
        compose(window, "x");
        QCOMPARE(shownText(window), QString("oxwo"));
        compose(window, "");
        QVERIFY(window.session().layout().state() == before);
        QCOMPARE(textOf(window), QString("one|two"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(2, 1)}));
        QVERIFY(!window.session().editor().undoLabel());
        compose(window, ""); // without a composition
        QCOMPARE(textOf(window), QString("one|two"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(2, 1)}));
    }

    void aCompositionReplacesTheSelection() {
        MainWindow window(text({u"one", u"two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(3, 2));
        compose(window, "x");
        compose(window, "xy");
        QCOMPARE(shownText(window), QString("oxyree"));
        QCOMPARE(textOf(window), QString("one|two|three"));
        commit(window, "z");
        QCOMPARE(textOf(window), QString("ozree"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one|two|three"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(3, 2)}));
    }

    void aDeadKeyComposesALetter() {
        MainWindow window(text({u"caf"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 3));
        compose(window, QString::fromUtf16(u"\u00B4"));
        QCOMPARE(shownText(window), QString::fromUtf16(u"caf\u00B4"));
        commit(window, QString::fromUtf16(u"\u00E9"));
        QCOMPARE(textOf(window), QString::fromUtf16(u"caf\u00E9"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("caf"));
    }

    // Korean: the next syllable begins in the event that ends the one before.
    void oneEventCommitsAndGoesOn() {
        MainWindow window(text({u"ab"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        compose(window, QString::fromUtf16(u"\uAC04"));
        commit(window, QString::fromUtf16(u"\uAC00"), 0, 0, QString::fromUtf16(u"\uB098"));
        QCOMPARE(textOf(window), QString::fromUtf16(u"a\uAC00b"));
        QCOMPARE(shownText(window), QString::fromUtf16(u"a\uAC00\uB098b"));
        commit(window, QString::fromUtf16(u"\uB098"));
        QCOMPARE(textOf(window), QString::fromUtf16(u"a\uAC00\uB098b"));
    }

    void thePagesAfterACommitAreThoseOfTheDocument() {
        MainWindow window(manyPages(20), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(3, 2));
        const QString longer(150, 'x'); // moves all that follows to other pages
        compose(window, longer);
        compose(window, "x");
        compose(window, longer);
        QTRY_VERIFY(window.session().layout().state().isComplete());
        commit(window, "y");
        QVERIFY(textOf(window).startsWith("line|line|liyne|line"));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        MainWindow fresh(window.session().editor().document(), fakeTools());
        LayoutController& expected = fresh.session().layout();
        QTRY_VERIFY(expected.state().isComplete());
        QVERIFY(window.session().layout().state() == expected.state());
    }

    // ---- Replacement ranges ----

    void theAccentMenuReplacesTheLetterBefore() {
        MainWindow window(text({u"x"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        type(window, "e");
        commit(window, QString::fromUtf16(u"\u00E9"), -1, 1);
        QCOMPARE(textOf(window), QString::fromUtf16(u"x\u00E9"));
        QCOMPARE(head(window), at(1, 2));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("xe"));
    }

    // QInputMethodEvent says that the selection is removed first, and Qt's plugin for macOS counts so.
    void aRangeCountsFromWhereTheSelectionWas_data() {
        QTest::addColumn<bool>("isBackwards");
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("length");
        QTest::addColumn<QString>("expected");
        QTest::newRow("over it") << false << -2 << 3 << "onXthree";
        QTest::newRow("further over it") << false << -5 << 6 << "Xthree";
        QTest::newRow("up to it") << false << -2 << 2 << "onX three";
        QTest::newRow("shortly before it") << false << -2 << 1 << "onX  three";
        QTest::newRow("behind it") << false << 1 << 2 << "one  Xree";
        QTest::newRow("before it") << false << -4 << 3 << "X  three";
        QTest::newRow("from its start") << true << 0 << 9 << "one X";
        QTest::newRow("too far") << false << -50 << 100 << "X";
        QTest::newRow("only a place") << false << -4 << 0 << "Xone  three";
    }
    void aRangeCountsFromWhereTheSelectionWas() {
        QFETCH(bool, isBackwards);
        QFETCH(int, from);
        QFETCH(int, length);
        QFETCH(QString, expected);
        MainWindow window(text({u"one two three", u"last"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, isBackwards ? 7 : 4), at(1, isBackwards ? 4 : 7));
        commit(window, "", from, length, "X");
        QCOMPARE(shownText(window), expected + "|last");
        QCOMPARE(textOf(window), QString("one two three|last"));
        compose(window, "");
        QCOMPARE(shownText(window), QString("one two three|last"));
        commit(window, "X", from, length);
        QCOMPARE(textOf(window), expected + "|last");
        QCOMPARE(head(window), at(1, static_cast<std::uint32_t>(expected.indexOf('X')) + 1));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two three|last"));
    }

    void aRangeBesideASelectionOfSeveralParagraphs() {
        for (const bool isBehind : {false, true}) {
            MainWindow window(text({u"one", u"two", u"three"}), fakeTools());
            QVERIFY(isReady(window));
            select(window, at(1, 2), at(3, 2)); // leaves "onree"
            commit(window, "X", isBehind ? 1 : -2, 1);
            QCOMPARE(textOf(window), QString(isBehind ? "onrXe" : "Xnree"));
            QCOMPARE(head(window), at(1, isBehind ? 4 : 1));
            press(window, "undo");
            QCOMPARE(textOf(window), QString("one|two|three"));
        }
    }

    // Windows selects the word before it sends the text for it.
    void anInputMethodCanSelect() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 7));
        compose(window, "", {{QInputMethodEvent::Selection, 4, 3}});
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 7)}));
        compose(window, "zw");
        QCOMPARE(shownText(window), QString("one zw"));
        commit(window, "zwei");
        QCOMPARE(textOf(window), QString("one zwei"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two"));
        compose(window, "", {{QInputMethodEvent::Selection, 5, -99}}); // backwards, as far as there is text
        QCOMPARE(selection(window), (Selection{at(1, 5), at(1, 0)}));
        // Behind the text of the same event, and before what it goes on composing.
        click(window, at(1, 7));
        QInputMethodEvent event("X", {{QInputMethodEvent::Selection, 0, 3}});
        event.setCommitString("!");
        QCoreApplication::sendEvent(&window.canvas(), &event);
        QCOMPARE(textOf(window), QString("one two!"));
        QCOMPARE(shownText(window), QString("X two!"));
    }

    void aRangeIsKeptWhileComposing() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 7));
        commit(window, "", -3, 3, "zw"); // reconversion: nothing is committed yet
        QCOMPARE(textOf(window), QString("one two"));
        QCOMPARE(shownText(window), QString("one zw"));
        compose(window, "zwe");
        QCOMPARE(shownText(window), QString("one zwe"));
        compose(window, "");
        QCOMPARE(shownText(window), QString("one two"));
        commit(window, "", -3, 3, "zw");
        commit(window, "zwei");
        QCOMPARE(textOf(window), QString("one zwei"));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two"));
        // Nothing in its place is a deletion.
        commit(window, "", -4, 4);
        QCOMPARE(textOf(window), QString("one"));
    }

    // ---- How it ends ----

    void otherActionsCommitOnce_data() {
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("action");
        QTest::addColumn<QString>("expected");
        for (const auto& platform : platforms) {
            const auto row = [&platform](const char* action, const char* expected) {
                QTest::addRow("%s, %s", platform.first, action)
                    << static_cast<int>(platform.second) << action << expected;
            };
            row("click", "oXYne|two");
            row("shift click", "oXYne|two");
            row("arrow", "oXYne|two");
            row("select all", "oXYne|two");
            row("focus", "oXYne|two");
            row("bold", "oXYne|two");
            row("typing", "oXYzne|two");
            row("enter", "oXY|ne|two");
            row("undo", "one|two");
        }
    }
    void otherActionsCommitOnce() {
        QFETCH(int, kind);
        QFETCH(QString, action);
        QFETCH(QString, expected);
        MainWindow window(text({u"one", u"two"}), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        Platform platform(window, static_cast<Platform::Kind>(kind));
        platform.compose("XY");
        QCOMPARE(shownText(window), QString("oXYne|two"));
        if (action == "click")
            click(window, at(2, 1));
        else if (action == "shift click")
            click(window, at(2, 1), Qt::ShiftModifier);
        else if (action == "arrow")
            press(window, Qt::Key_Right);
        else if (action == "select all")
            press(window, "selectAll");
        else if (action == "focus")
            window.canvas().clearFocus();
        else if (action == "typing")
            type(window, "z");
        else if (action == "enter")
            press(window, Qt::Key_Return);
        else
            press(window, action == "bold" ? "bold" : "undo");
        if (action == "focus")
            platform.reset(); // Windows does so when it hears of it, too late
        QVERIFY(!platform.isComposing());
        QVERIFY(!window.canvas().isComposing());
        QCOMPARE(textOf(window), expected);
        QCOMPARE(shownText(window), expected);
        if (action == "click")
            QCOMPARE(selection(window), (Selection{at(2, 1), at(2, 1)}));
        if (action == "shift click")
            QCOMPARE(selection(window), (Selection{at(1, 3), at(2, 1)}));
        if (action == "arrow")
            QCOMPARE(head(window), at(1, 4));
        if (action == "undo") {
            press(window, "redo"); // it is not lost
            QCOMPARE(textOf(window), QString("oXYne|two"));
        }
    }

    void aChangeOfTheDocumentCancels() {
        for (const auto& each : platforms) {
            MainWindow window(text({u"one"}), fakeTools());
            QVERIFY(isReady(window));
            click(window, at(1, 3));
            Platform platform(window, each.second);
            platform.compose("XY");
            Editor& editor = window.session().editor();
            QVERIFY(editor.setSelection({at(1, 0), at(1, 0)}).ok());
            QVERIFY(editor.run(insertText(editor.context(), u"new ")).ok());
            QVERIFY(!platform.isComposing());
            QVERIFY(!window.canvas().isComposing());
            QCOMPARE(textOf(window), QString("new one"));
            QCOMPARE(shownText(window), QString("new one"));
        }
    }

    void whatComesWithoutTheFocusIsTooLate() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        commit(window, "x");
        compose(window, "x");
        QCOMPARE(shownText(window), QString("one"));
        QCOMPARE(textOf(window), QString("one"));
    }

    // ---- What an input method asks ----

    void theCanvasTakesInputMethods() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(ask<bool>(window, Qt::ImEnabled));
        QCOMPARE(ask<Qt::InputMethodHints>(window, Qt::ImHints), Qt::InputMethodHints(Qt::ImhMultiLine));
        QCOMPARE(QGuiApplication::focusObject(), &window.canvas());
    }

    void theTextAroundTheCaret() {
        MainWindow window(text({u"first", u"one two three", u"last"}), fakeTools());
        QVERIFY(isReady(window));
        const auto check = [&window](const QString& around, int caret, int anchor, const QString& selected) {
            QCOMPARE(ask<QString>(window, Qt::ImSurroundingText), around);
            QCOMPARE(ask<int>(window, Qt::ImCursorPosition), caret);
            QCOMPARE(ask<int>(window, Qt::ImAnchorPosition), anchor);
            QCOMPARE(ask<QString>(window, Qt::ImCurrentSelection), selected);
            // What Qt's plugin for macOS asks, answered as Qt's own text widgets do, but of one paragraph.
            QCOMPARE(ask<int>(window, Qt::ImAbsolutePosition), caret);
            QCOMPARE(ask<QString>(window, Qt::ImTextBeforeCursor), around.left(caret));
            QCOMPARE(ask<QString>(window, Qt::ImTextAfterCursor), around.mid(caret));
        };
        click(window, at(2, 4));
        check("one two three", 4, 4, "");
        select(window, at(2, 7), at(2, 4));
        check("one two three", 4, 7, "two");
        select(window, at(2, 4), at(2, 7));
        check("one two three", 7, 4, "two");
        // Of a selection over several paragraphs, what is in that of the caret.
        select(window, at(1, 2), at(2, 3));
        check("one two three", 3, 0, "one");
        select(window, at(3, 2), at(2, 8));
        check("one two three", 8, 13, "three");
        // The composed text is no part of it, and what it replaces is gone.
        select(window, at(2, 4), at(2, 7));
        compose(window, "xyz");
        check("one  three", 4, 4, "");
        commit(window, "", -1, 1, "xyz"); // the space before as well
        check("one three", 3, 3, "");
        compose(window, "");
        check("one two three", 7, 4, "two");
    }

    void ofALongParagraphOnlyWhatIsNear() {
        std::u16string longText;
        for (int i = 0; i < 20'000; ++i)
            longText += u"\U0001F600x"; // three units
        MainWindow window(text({longText}), fakeTools());
        QVERIFY(isReady(window));
        Editor& editor = window.session().editor();
        const QString whole = QString::fromStdU16String(longText);
        for (const std::uint32_t caret : {0U, 2U, 30'000U, 30'002U, 30'003U, 59'999U, 60'000U}) {
            QVERIFY(editor.setSelection({at(1, 0), at(1, caret)}).ok());
            const auto near = ask<QString>(window, Qt::ImSurroundingText);
            const auto offset = ask<int>(window, Qt::ImCursorPosition);
            QVERIFY(near.size() <= 4096);
            QVERIFY(offset >= std::min<int>(static_cast<int>(caret), 500) && offset <= near.size());
            QCOMPARE(near, whole.mid(static_cast<int>(caret) - offset, near.size()));
            QVERIFY(near.isValidUtf16());
            QCOMPARE(ask<int>(window, Qt::ImAnchorPosition), 0);
            QCOMPARE(ask<QString>(window, Qt::ImCurrentSelection), near.left(offset));
            // Places in all of the paragraph, so that another caret is another place.
            QCOMPARE(ask<int>(window, Qt::ImAbsolutePosition), static_cast<int>(caret));
            QCOMPARE(ask<QString>(window, Qt::ImTextBeforeCursor), near.left(offset));
            QCOMPARE(ask<QString>(window, Qt::ImTextAfterCursor), near.mid(offset));
            // What is selected counts in this part of the text.
            compose(window, "", {{QInputMethodEvent::Selection, offset, 0}});
            QCOMPARE(selection(window), (Selection{at(1, caret), at(1, caret)}));
        }
    }

    void theCaretRectangleIsWhereTheCaretIs() {
        MainWindow window(manyPages(20), fakeTools());
        QVERIFY(isReady(window));
        int told = 0;
        connect(QGuiApplication::inputMethod(), &QInputMethod::cursorRectangleChanged, &window,
                [&told] { ++told; });
        click(window, at(3, 2));
        const auto isRight = [&](const Caret& caret) {
            const QRectF place = placeOf(window, caret);
            const auto answer = ask<QRect>(window, Qt::ImCursorRectangle);
            return std::abs(answer.x() - place.x()) < 1 && std::abs(answer.y() - place.y()) < 1 &&
                   std::abs(answer.height() - place.height()) <= 1;
        };
        QVERIFY(isRight(window.canvas().caret()));
        const auto isTold = [&](const auto& change) {
            told = 0;
            change();
            return told > 0;
        };
        QVERIFY(isTold([&] { window.canvas().setZoom(2); }));
        QVERIFY(isRight(window.canvas().caret()));
        QVERIFY(isTold([&] { window.canvas().verticalScrollBar()->setValue(40); }));
        QVERIFY(isRight(window.canvas().caret()));
        QVERIFY(isTold([&] { type(window, "x"); }));
        QVERIFY(isRight(window.canvas().caret()));
        QVERIFY(isTold([&] { compose(window, "abc", {caretAt(1)}); }));
        QVERIFY(isRight({at(3, 4), Affinity::After}));
    }

    // ---- What is seen ----

    void theComposedTextIsUnderlined() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(text({u"aabb"}), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().setZoom(3);
        click(window, at(1, 2));
        compose(window, "    ", {marked(1, 2, Qt::blue), caretAt(3)}); // spaces have no ink
        const QImage image = shown(window);
        const auto look = [&](std::uint32_t letter) { // the back, and how high the line is
            const QRectF from = placeOf(window, {at(1, letter), Affinity::After});
            const double x = from.x() + 5; // 20 wide
            const QColor back = colorAt(image, {x, from.center().y()});
            int height = 0;
            while (colorAt(image, {x, from.bottom() - 1 - height}) == Qt::black)
                ++height;
            return std::pair(back, height);
        };
        const auto [plain, thin] = look(2);
        const auto [clause, thick] = look(3);
        QCOMPARE(plain, QColor(Qt::white));
        QVERIFY(thin > 0);
        QVERIFY(clause != QColor(Qt::white) && clause.blue() > clause.red());
        QVERIFY(thick > thin); // color is not the only sign
        QCOMPARE(look(4), std::pair(clause, thick));
        QCOMPARE(look(5), std::pair(plain, thin));
        const QRectF behind = placeOf(window, {at(1, 6), Affinity::After});
        QCOMPARE(colorAt(image, {behind.x() + 1.5, behind.bottom() - 1}), QColor(Qt::white));
    }

    void theCaretIsWhereTheEventSays() {
        QApplication::setCursorFlashTime(0);
        MainWindow window(text({u"ab"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 2)); // so there was none
        const auto isAt = [&window](std::uint32_t offset) {
            const QRectF place = placeOf(window, {at(1, offset), Affinity::After});
            return colorAt(shown(window), {std::round(place.x()) + 0.1, place.top() + 2}) == Qt::black;
        };
        compose(window, "    ", {caretAt(1)});
        QVERIFY(isAt(1) && !isAt(3));
        compose(window, "    ", {caretAt(3)});
        QVERIFY(isAt(3) && !isAt(1));
        compose(window, "    ", {caretAt(3, false)});
        QVERIFY(!isAt(3));
        compose(window, "    ", {caretAt(99)}); // cannot be
        QVERIFY(isAt(4));
    }

    // The caret behind the preview goes to the end of a cluster, which is not that of the composed text.
    void aCompositionBeforeACombiningMark() {
        MainWindow window(text({u"a\u0301b"}), fakeTools());
        QVERIFY(isReady(window));
        Editor& editor = window.session().editor();
        QVERIFY(editor.setSelection({at(1, 0), at(1, 0)}).ok());
        commit(window, "", 1, 0, "e"); // between the letter and its accent
        QCOMPARE(shownText(window), QString::fromUtf16(u"ae\u0301b"));
        QCOMPARE(ask<QString>(window, Qt::ImSurroundingText), QString::fromUtf16(u"a\u0301b"));
        QCOMPARE(ask<int>(window, Qt::ImCursorPosition), 1);
    }

    void aCompositionScrollsToItsCaret() {
        MainWindow window(manyPages(20), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(2, 1));
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        bar.setValue(bar.maximum());
        compose(window, "x");
        QVERIFY(isVisible(window, at(2, 2)));
    }
};

QTEST_MAIN(InputMethodTest)
#include "input_method_test.moc"
