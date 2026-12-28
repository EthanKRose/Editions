#include "app/clipboard.h"
#include "core/base/document_limits.h"
#include "ui/editing.h"

#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

QClipboard& clipboard() { return *QGuiApplication::clipboard(); }

bool isEnabled(MainWindow& window, const char* id) {
    for (const ActionRegistry::Entry& entry : window.registry().entries())
        if (entry.id == QLatin1String(id))
            return entry.action->isEnabled();
    return false;
}

void select(MainWindow& window, Position from, Position to) {
    QVERIFY(window.session().editor().setSelection({from, to}).ok());
    window.canvas().run([](const EditContext&) { return Transaction(); }); // tells the menus
}

bool isBold(MainWindow& window, std::size_t index, std::uint32_t offset) {
    const Paragraph& found = *paragraph(window, index);
    const auto run = std::ranges::upper_bound(found.runs, offset, {}, &Run::end);
    return run != found.runs.end() && run->props->bold.value_or(false);
}

QString status(MainWindow& window) { return window.statusBar()->currentMessage(); }

} // namespace

class ClipboardTest : public WindowTest {
    Q_OBJECT

private:
    static void offerRtf(const QByteArray& rtf, const QString& plain = {}) {
        auto* data = new QMimeData;
        data->setData(QStringLiteral("text/rtf"), rtf);
        if (!plain.isEmpty())
            data->setText(plain);
        clipboard().setMimeData(data);
    }

private slots:
    void cleanup() { clipboard().clear(); }

    void copiedTextKeepsItsLookAndIsPlainForOthers() {
        MainWindow window(text({u"one two", u"three"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 4), at(1, 7));
        press(window, "bold");
        select(window, at(1, 3), at(2, 1));
        press(window, "copy");
        QCOMPARE(clipboard().text(), QString(" two\nt"));
        QCOMPARE(textOf(window), QString("one two|three"));
        QCOMPARE(selection(window), (Selection{at(1, 3), at(2, 1)}));
        select(window, at(2, 5), at(2, 5));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one two|three two|t"));
        QVERIFY(!isBold(window, 1, 5) && isBold(window, 1, 6) && isBold(window, 1, 8));
        QCOMPARE(head(window).offset, 1U);
        QCOMPARE(head(window), selection(window).anchor);
        QCOMPARE(head(window).block, paragraph(window, 2)->id);
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two|three"));
    }

    void cutIsOneStep() {
        MainWindow window(text({u"one", u"two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(2, 1));
        press(window, "cut");
        QCOMPARE(textOf(window), QString("owo"));
        QCOMPARE(clipboard().text(), QString("ne\nt"));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one|two"));
        press(window, "undo");
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one|two"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(2, 1)}));
    }

    // On Windows, only one program at a time can have the clipboard.
    void cutDeletesNothingThatIsNotOnTheClipboard() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        bool isTaken = false;
        const auto thief = connect(&clipboard(), &QClipboard::dataChanged, [&isTaken] {
            if (!std::exchange(isTaken, true))
                clipboard().setText("theirs");
        });
        press(window, "cut");
        disconnect(thief);
        QVERIFY(isTaken);
        QCOMPARE(textOf(window), QString("one two"));
        QCOMPARE(status(window), QString("Nothing was copied: another program is using the clipboard."));
        QVERIFY(!window.session().editor().undoLabel());
        press(window, "cut");
        QCOMPARE(textOf(window), QString(" two"));
        QCOMPARE(status(window), QString(""));
    }

    // The clipboard was not free, so what was copied before is still on it.
    void aRefusedCopyLeavesTheOneBefore() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        press(window, "bold");
        press(window, "copy");
        const QMimeData& mine = *clipboard().mimeData();
        QList<std::pair<QString, QByteArray>> kept;
        for (const QString& format : mine.formats())
            kept.emplace_back(format, mine.data(format));
        bool isTaken = false;
        const auto refusal = connect(&clipboard(), &QClipboard::dataChanged, [&] {
            if (std::exchange(isTaken, true))
                return;
            auto old = std::make_unique<QMimeData>();
            for (const auto& [format, bytes] : kept)
                old->setData(format, bytes);
            clipboard().setMimeData(old.release());
        });
        select(window, at(1, 4), at(1, 7));
        press(window, "copy");
        disconnect(refusal);
        QVERIFY(isTaken);
        QCOMPARE(status(window), QString("Nothing was copied: another program is using the clipboard."));
        select(window, at(1, 7), at(1, 7));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one twoone"));
        QVERIFY(!isBold(window, 0, 6));
        QVERIFY(isBold(window, 0, 7)); // with its look, which plain text would not have
    }

    void pasteTakesThePlaceOfTheSelection() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        press(window, "copy");
        select(window, at(1, 4), at(1, 7));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one one"));
        QCOMPARE(selection(window), (Selection{at(1, 7), at(1, 7)}));
    }

    void betweenTwoWindows() {
        auto first = std::make_unique<MainWindow>(text({u"one"}), fakeTools());
        QVERIFY(isReady(*first));
        press(*first, "selectAll");
        press(*first, "bold");
        press(*first, "copy");
        MainWindow second(text({u"two"}), fakeTools());
        first.reset(); // the copy stays
        QVERIFY(isReady(second));
        press(second, "paste");
        QCOMPARE(textOf(second), QString("onetwo"));
        QVERIFY(isBold(second, 0, 2) && !isBold(second, 0, 3));
    }

    void pasteAsPlainTextHasTheLookOfItsPlace() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        press(window, "bold");
        press(window, "copy");
        select(window, at(1, 7), at(1, 7));
        press(window, "pastePlain");
        QCOMPARE(textOf(window), QString("one twoone"));
        QVERIFY(isBold(window, 0, 2) && !isBold(window, 0, 7));
        QCOMPARE(head(window), at(1, 10));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two"));
    }

    void whatAnotherAppCopiesWins() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        press(window, "copy");
        const std::weak_ptr<const Slice> older = copiedSlice();
        QVERIFY(!older.expired());
        select(window, at(1, 4), at(1, 7));
        press(window, "copy");
        QVERIFY(older.expired()); // only the newest is kept
        const std::weak_ptr<const Slice> newer = copiedSlice();
        QVERIFY(!newer.expired());
        clipboard().setText("other");
        QVERIFY(newer.expired());
        QVERIFY(!copiedSlice());
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one other"));
    }

    // Data as another run of the app has left it, with a number of its own.
    void aNumberOfAnotherRunFindsNothing() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 3));
        press(window, "copy");
        auto* data = new QMimeData;
        bool hasNumber = false;
        for (const QString& format : clipboard().mimeData()->formats()) {
            if (format == rtfFormat()) // which any other run may paste
                continue;
            QByteArray content = clipboard().mimeData()->data(format);
            if (format != "text/plain") {
                hasNumber = true;
                content.back() = content.back() == 'a' ? 'b' : 'a'; // another number
            }
            data->setData(format, content);
        }
        QVERIFY(hasNumber);
        data->setText("theirs");
        clipboard().setMimeData(data);
        QVERIFY(!copiedSlice());
        press(window, "paste");
        QCOMPARE(textOf(window), QString("theirs two"));
    }

    void textOfOtherAppsIsMadeSafe() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        const char16_t hostile[] = {u'a', u'\r', u'\n', u'b', u'\r',  u'c',      u'\n',
                                    u'd', 0,     7,     u'e', 0xD800, u'\u2028', u'f'};
        clipboard().setText(QString::fromUtf16(hostile, static_cast<qsizetype>(std::size(hostile))));
        press(window, "paste");
        QCOMPARE(textOf(window), QString::fromUtf16(u"a|b|c|d\uFFFD\uFFFDe\uFFFD\nf"));
        QCOMPARE(head(window).offset, 7U);
        press(window, "undo");
        QCOMPARE(textOf(window), QString(""));
    }

    void aPasteBeyondTheLimitSaysWhy() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        clipboard().setText(QString(static_cast<qsizetype>(DocumentLimits().pastedText) + 1, 'x'));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one"));
        QVERIFY(!window.session().editor().undoLabel());
        QCOMPARE(status(window), QString("Nothing was changed: the text has more than 2000000 characters."));
        clipboard().setText(QString(static_cast<qsizetype>(DocumentLimits().pastedParagraph) + 1, 'x'));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one"));
        QCOMPARE(status(window),
                 QString("Nothing was changed: the text has a paragraph of more than 200000 characters."));
    }

    void whatIsLeftOutIsInTheStatusBar() {
        Document document = doc(p(u"one"), opaque(), opaque(), p(u"two"));
        document.finalSection = ref(section());
        MainWindow source(document, fakeTools());
        QVERIFY(isReady(source));
        press(source, "selectAll");
        press(source, "copy");

        LayoutTools tools = fakeTools();
        std::chrono::steady_clock::time_point now;
        tools.clock = [&now] { return now += std::chrono::milliseconds{3}; }; // leaves work for the worker
        MainWindow window(manyPages(30), tools);
        QVERIFY(isReady(window));
        press(window, "paste");
        QVERIFY(textOf(window).startsWith("one|"));
        const QString expected = "Left out: content that Editions does not know (2).";
        QCOMPARE(status(window), expected);
        QVERIFY(!window.session().layout().state().isComplete());
        QTRY_VERIFY(window.session().layout().state().isComplete());
        QCOMPARE(status(window), expected); // also when the pages are done
        type(window, "x");
        QCOMPARE(status(window), QString(""));
    }

    void othersGetRtfOfWhatIsSelectedOnly() {
        MainWindow window(pages(p(u"secret one"),
                                p({r(u"two "), r(u"hidden", only(&RunProps::hidden, true))}), p(u"three")),
                          fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 7), at(2, 10));
        press(window, "bold");
        press(window, "copy");
        const QByteArray rtf = clipboard().mimeData()->data(rtfFormat());
        QVERIFY(rtf.startsWith("{\\rtf1"));
        QVERIFY(rtf.contains("one") && rtf.contains("two") && rtf.contains("\\b"));
        for (const char* secret : {"secret", "hidden", "three", "heading 1", "defchp", "\\info", "\\v"})
            QVERIFY2(!rtf.contains(secret), secret);
    }

    void rtfOfOtherAppsKeepsItsLook() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        const auto offer = [](const QByteArray& rtf, const QString& plain) {
            auto* data = new QMimeData;
            data->setData(QStringLiteral("text/rtf"), rtf);
            if (!plain.isEmpty())
                data->setText(plain);
            data->setImageData(QImage(2, 2, QImage::Format_RGB32)); // Word adds one to its text
            clipboard().setMimeData(data);
        };
        offer("{\\rtf1 a {\\b b}\\par c}", "plain");
        select(window, at(1, 3), at(1, 4));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("onea b|ctwo"));
        QVERIFY(isBold(window, 0, 5) && !isBold(window, 0, 3));
        press(window, "undo"); // one step
        QCOMPARE(textOf(window), QString("one two"));
        press(window, "pastePlain");
        QCOMPARE(textOf(window), QString("oneplaintwo"));
        press(window, "undo");

        offer("{\\rtf1 a\\par}", {}); // alone
        QVERIFY(isEnabled(window, "paste"));
        // Broken, or with nothing in it: the text counts, and nobody is asked anything.
        for (const char* bad : {"{\\rt", "", "{\\rtf1}", "{\\rtf1{\\*\\unknown x}}"}) {
            offer(bad, "plain");
            press(window, "paste");
            QCOMPARE(textOf(window), QString("oneplaintwo"));
            press(window, "undo");
        }
        offer("{\\rtf1 " + QByteArray(300, '{') + "x", "plain");
        press(window, "paste");
        QCOMPARE(textOf(window), QString("oneplaintwo"));
    }

    void whatRtfHasLostIsTold() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        offerRtf("{\\rtf1 one{\\footnote a}{\\footnote b}{\\header c}{\\*\\annotation d}{\\*\\strange e}}");
        press(window, "paste");
        QCOMPARE(textOf(window), QString("one"));
        QCOMPARE(status(window), QString("Left out: notes (2); headers and footers (1); comments (1); "
                                         "content that Editions does not know (1)."));
        offerRtf("{\\rtf1 two}");
        press(window, "paste");
        QCOMPARE(status(window), QString(""));
        offerRtf("{\\rtf1 three"); // cut off
        press(window, "paste");
        QCOMPARE(status(window), QString("Left out: the end of the text (1)."));
    }

    void textCountsMoreThanRtfThatLostCharacters() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        const QByteArray rtf = "{\\rtf1\\ansicpg936{\\fonttbl{\\f0\\fcharset134 a;}}\\f0 \\'c4\\'e3}";
        offerRtf(rtf, QStringLiteral("\u4F60"));
        press(window, "paste");
        QCOMPARE(textOf(window), QStringLiteral("\u4F60"));
        press(window, "undo");
        offerRtf(rtf); // alone
        press(window, "paste");
        QCOMPARE(textOf(window), QStringLiteral("\uFFFD"));
        QCOMPARE(status(window),
                 QString("Left out: characters in an encoding that Editions does not know (1)."));
    }

    void aPictureBesideRtfWithoutContentIsPasted() {
        MainWindow window(text({u""}), fakeTools());
        QVERIFY(isReady(window));
        offerRtf("{\\rtf1\\pard{\\pict\\wmetafile8 010009000003}\\par}");
        auto* data = new QMimeData;
        data->setData("text/rtf", clipboard().mimeData()->data("text/rtf"));
        data->setImageData(QImage(2, 2, QImage::Format_RGB32));
        clipboard().setMimeData(data);
        press(window, "paste");
        QTRY_COMPARE(paragraph(window, 0)->objects.size(), std::size_t{1});
        QCOMPARE(textOf(window), QStringLiteral("\uFFFC"));
    }

    void rtfHasTheLimitsOfText() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        const QByteArray many(static_cast<qsizetype>(DocumentLimits().pastedParagraph) + 1, 'x');
        const QString refused =
            "Nothing was changed: the text has a paragraph of more than 200000 characters.";
        offerRtf("{\\rtf1 " + many + "}", QString::fromLatin1(many));
        press(window, "paste");
        QCOMPARE(status(window), refused);
        offerRtf("{\\rtf1 " + many + "}", "short"); // what is beside it says something else
        press(window, "paste");
        QCOMPARE(status(window), refused);
        offerRtf("{\\rtf1 " + many + "}");
        press(window, "paste");
        QCOMPARE(status(window), refused);
        offerRtf("{\\rtf1 short}", QString::fromLatin1(many));
        press(window, "paste");
        QCOMPARE(status(window), refused);
        const auto paragraphs = static_cast<qsizetype>(DocumentLimits().pastedParagraphs) + 1;
        offerRtf("{\\rtf1 " + QByteArray("x\\par ").repeated(paragraphs) + "}");
        press(window, "paste");
        QCOMPARE(status(window), QString("Nothing was changed: the text has more than 200000 paragraphs."));
        QCOMPARE(textOf(window), QString("one"));
        QVERIFY(!window.session().editor().undoLabel());
    }

    void filesCountMoreThanTheirNamesAsRtf() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        const QTemporaryDir folder;
        auto* data = new QMimeData;
        data->setUrls({QUrl::fromLocalFile(folder.filePath("none.png"))});
        data->setData("text/rtf", "{\\rtf1 none.png}");
        clipboard().setMimeData(data);
        press(window, "paste");
        QTRY_VERIFY(status(window).contains("none.png")); // it cannot be read
        QCOMPARE(textOf(window), QString("one"));
    }

    void whatWasCopiedHereComesBackFromRtfToo() {
        MainWindow window(text({u"one two"}), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 4), at(1, 7));
        press(window, "bold");
        press(window, "copy");
        auto* data = new QMimeData;
        data->setData("text/rtf", clipboard().mimeData()->data(rtfFormat()));
        clipboard().setMimeData(data);
        QVERIFY(!copiedSlice());
        select(window, at(1, 0), at(1, 0));
        press(window, "paste");
        QCOMPARE(textOf(window), QString("twoone two"));
        QVERIFY(isBold(window, 0, 0) && !isBold(window, 0, 3));
        QCOMPARE(status(window), QString(""));
    }

    void onlyWhatDoesSomethingIsEnabled() {
        MainWindow window(text({u"one"}), fakeTools());
        MainWindow other(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        const auto check = [&window](const QString& expected) {
            QStringList enabled;
            for (const char* id : {"cut", "copy", "paste", "pastePlain"})
                if (isEnabled(window, id))
                    enabled += id;
            QCOMPARE(enabled.join(' '), expected);
        };
        check("");
        select(window, at(1, 0), at(1, 2));
        check("cut copy");
        press(window, "copy");
        check("cut copy paste pastePlain");
        QVERIFY(isEnabled(other, "paste") && !isEnabled(other, "copy"));
        clipboard().clear();
        check("cut copy");
        auto* picture = new QMimeData;
        picture->setImageData(QImage(2, 2, QImage::Format_RGB32));
        clipboard().setMimeData(picture);
        check("cut copy paste");
        clipboard().setText("x");
        select(window, at(1, 1), at(1, 1));
        check("paste pastePlain");
        QVERIFY(isEnabled(other, "pastePlain"));
    }

    void aPictureAloneHasNoText() {
        MainWindow window(pages(p({r(u"a"), obj(Image()), r(u"b")})), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(1, 2));
        press(window, "copy");
        QVERIFY(!clipboard().mimeData()->hasText());
        QVERIFY(isEnabled(window, "paste") && !isEnabled(window, "pastePlain"));
        select(window, at(1, 3), at(1, 3));
        press(window, "paste");
        QCOMPARE(paragraph(window, 0)->objects.size(), std::size_t{2});
    }

    void theMiddleButtonNeedsAPrimarySelection() {
        MainWindow window(text({u"one"}), fakeTools());
        QVERIFY(isReady(window));
        if (clipboard().supportsSelection())
            QSKIP("only X11 has one");
        clipboard().setText("x");
        QTest::mouseClick(window.canvas().viewport(), Qt::MiddleButton, {}, pointAt(window, at(1, 2)));
        QCOMPARE(textOf(window), QString("one"));
        QCOMPARE(head(window), at(1, 0));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    ClipboardTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "clipboard_test.moc"
