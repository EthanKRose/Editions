#include "app/file_opener.h"
#include "app/linked_pictures.h"
#include "app/message_bar.h"
#include "app/recovery_entry.h"
#include "support/fields.h"
#include "support/pictures.h"
#include "ui/controls.h"
#include "ui/fake_files.h"

#include <QFileDialog>
#include <QListWidget>

#include <functional>
#include <memory>
#include <variant>

using namespace de;
using namespace de::test;

// Text and Markdown files with the real readers and writers.

namespace {

constexpr int patience = 20'000;

MainWindow* newest(const MainWindow& window) {
    for (MainWindow* each : MainWindow::all())
        if (each != &window)
            return each;
    return nullptr;
}
void use(MainWindow& window, const char* id) {
    window.activateWindow();
    QCoreApplication::processEvents();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    press(window, id);
    QVERIFY(QTest::qWaitFor([&] { return actionOf(window, "exportPdf")->isEnabled(); }, patience));
}
QStringList linesIn(QDialog& dialog) {
    const auto& list = field<QListWidget>(dialog, "What the File Will Not Have");
    QStringList lines;
    for (int i = 0; i < list.count(); ++i)
        lines += list.item(i)->text();
    return lines;
}

constexpr const char* asWord = "Save as Word Document…";

// Something that none of RTF, text and Markdown has.
void loseSomething(MainWindow& window) {
    Document document = window.session().editor().document();
    SectionProps section = *document.finalSection;
    section.columnCount = 2;
    Transaction change;
    change.steps.emplace_back(SetPart{ref(section)});
    QVERIFY(window.session().editor().run(change).ok());
}

// One file, open in a window.
struct Opened {
    FakeFiles files;
    MainWindow start{newDocument(), fakeTools(), tools()};
    MainWindow* window = nullptr;

    FileTools tools() const {
        FileTools result;
        result.ownFolder = files.path("own");
        return result;
    }
    bool open(const QString& name, const QByteArray& bytes) {
        start.show();
        start.open(files.put(name, bytes), true);
        if (!QTest::qWaitFor([&] { return newest(start) != nullptr; }, patience))
            return false;
        window = newest(start);
        window->activateWindow();
        return isReady(*window) && QTest::qWaitFor([&] { return !start.isVisible(); }, patience);
    }
    // As after a crash, when nothing was saved: the window that shows the copy for recovery.
    MainWindow& recovered(const std::function<void(FileState&)>& change = {},
                          const std::function<QByteArray(QByteArray)>& changeNote = {}) {
        FileState file = window->session().file();
        if (change)
            change(file);
        const Document document = window->session().editor().document();
        {
            RecoveryEntry entry(files.path("recovery"));
            const auto writer = [&](ByteSink& sink, const CancelToken& cancel) {
                return tools().write(document, {}, sink, cancel);
            };
            if (!entry.write(writer, file, {}).ok())
                qFatal("no copy");
        }
        if (changeNote)
            for (const QString& name : QDir(files.path("recovery")).entryList({"*.json"}, QDir::Files))
                files.put("recovery/" + name, changeNote(files.contentOf("recovery/" + name)));
        closeOthers();
        FileTools now = tools();
        now.recoveryFolder = files.path("recovery");
        after = std::make_unique<MainWindow>(newDocument(), fakeTools(), now);
        if (!isReady(*after))
            qFatal("no window");
        Answers answers;
        answers.then([](QDialog& dialog) { click(dialog, "Open"); });
        after->offerRecovery();
        if (!answers.areDone() || newest(*after) == nullptr)
            qFatal("nothing was recovered");
        return *newest(*after);
    }
    std::unique_ptr<MainWindow> after;
    bool isModified() const { return window->session().editor().isModified(); }
};

int picturesIn(MainWindow& window) {
    int count = 0;
    for (const Leaf& leaf : Leaves(window.session().editor().document()).all)
        if (leaf.paragraph)
            for (const InlineObject& each : (*leaf.paragraph)->objects)
                count += std::holds_alternative<Ref<Image>>(each) ? 1 : 0;
    return count;
}

} // namespace

class TextFilesTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() {
        closeOthers();
        for (const QString& each : recentFiles())
            removeRecentFile(each);
    }

    void aTextFileIsSavedAsTheSameKindOfText() {
        Opened it;
        QVERIFY(it.open("notes.txt", "\xEF\xBB\xBFone\r\ntwo\r\n"));
        type(*it.window, "X");
        use(*it.window, "save"); // which has nothing to ask
        QVERIFY(!it.isModified());
        QCOMPARE(it.files.contentOf("notes.txt"), QByteArray("\xEF\xBB\xBFXone\r\ntwo\r\n"));
        type(*it.window, "Y"); // and the second time
        use(*it.window, "save");
        QCOMPARE(it.files.contentOf("notes.txt"), QByteArray("\xEF\xBB\xBFXYone\r\ntwo\r\n"));
    }

    void aFileWithAnUnknownEndingStaysText() {
        Opened it;
        QVERIFY(it.open("server.log", "one\n"));
        type(*it.window, "X");
        use(*it.window, "save");
        QCOMPARE(it.files.contentOf("server.log"), QByteArray("Xone\n"));
    }

    void aMarkdownFileIsSavedAsMarkdown() {
        Opened it;
        QVERIFY(it.open("a.MD", "# Title\n\nA **bold** word.\n"));
        type(*it.window, "X");
        use(*it.window, "save");
        QCOMPARE(it.files.contentOf("a.MD"), QByteArray("# XTitle\n\nA **bold** word.\n"));
    }

    void whatTheKindOfFileCannotHoldIsAskedAbout() {
        Opened it;
        QVERIFY(it.open("a.md", "# Title\n\nA **bold** word.\n"));
        Answers answers;
        answers.choose(it.files.path("a.txt")).then([&](QDialog& dialog) {
            // Of the heading, and of the bold word.
            QCOMPARE(linesIn(dialog),
                     QStringList({"Missing: Not possible in this kind of file (formatting of paragraphs)",
                                  "Missing: Not possible in this kind of file (formatting of text)"}));
            QVERIFY(!it.files.names().contains("a.txt"));
            click(dialog, "Save");
        });
        use(*it.window, "saveAs");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("a.txt"), QByteArray("Title\nA bold word."));
        QCOMPARE(it.window->session().file().path, it.files.path("a.txt"));
        // From now on it is a text file.
        type(*it.window, "X");
        answers.press("Save");
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("a.txt"), QByteArray("XTitle\nA bold word."));
        QCOMPARE(it.files.contentOf("a.md"), QByteArray("# Title\n\nA **bold** word.\n"));
    }

    void anRtfFileIsSavedAsRtf() {
        Opened it;
        QVERIFY(it.open("a.rtf", "{\\rtf1 one {\\b two}\\par}"));
        QCOMPARE(textOf(*it.window), QString("one two"));
        type(*it.window, "X");
        use(*it.window, "save"); // which has nothing to ask
        QVERIFY(!it.isModified());
        const QByteArray saved = it.files.contentOf("a.rtf");
        QVERIFY(saved.startsWith("{\\rtf1\\ansi") && saved.contains("\\b two}"));
        MainWindow& window = it.recovered();
        type(window, "Y");
        use(window, "save");
        QVERIFY(it.files.contentOf("a.rtf").contains(" YXone "));
    }

    void whatRtfCannotHoldIsAskedAbout() {
        Opened it;
        QVERIFY(it.open("a.md", "---\ntitle: a\n---\n\n**Text**\n"));
        Answers answers;
        answers.choose(it.files.path("a.rtf")).then([](QDialog& dialog) {
            QCOMPARE(linesIn(dialog).size(), 1);
            QVERIFY(linesIn(dialog).constFirst().contains("front matter"));
            click(dialog, "Save");
        });
        use(*it.window, "saveCopy");
        QVERIFY(answers.areDone());
        QVERIFY(it.files.contentOf("a.rtf").contains(" Text}"));
    }

    void theCheckKnowsThePagesOfTheLayoutToo() {
        const FileTools tools;
        Document document = newDocument();
        document =
            withBody(document, blocks(p({r(u"x"), field(FieldKind::PageRef, u"PAGEREF a", u"a", u"1")})));
        const BlockId id = std::get<Ref<Paragraph>>(*body(document).begin())->id;
        for (const FileFormat format : {FileFormat::Text, FileFormat::Rtf, FileFormat::Markdown}) {
            ExportContext context;
            context.format = format;
            context.pageValues[{id, 1}] = {u"77", false};
            MemorySink sink;
            QVERIFY(tools.write(document, context, sink, {}).ok());
            MemorySource source(sink.bytes());
            QVERIFY(tools.verify(document, context, source, {}).ok());
            MemorySource again(sink.bytes());
            QVERIFY(!tools.verify(document, {{}, {}, {}, {}, format}, again, {}).ok());
        }
    }

    void aSaveThatWouldLoseSomethingOffersAWordDocument_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("Markdown") << "a.md" << QByteArray("one\n");
        QTest::newRow("RTF") << "a.rtf" << QByteArray("{\\rtf1 one\\par}");
        QTest::newRow("text") << "a.txt" << QByteArray("one\n");
    }
    void aSaveThatWouldLoseSomethingOffersAWordDocument() {
        QFETCH(const QString, name);
        QFETCH(const QByteArray, text);
        Opened it;
        QVERIFY(it.open(name, text));
        loseSomething(*it.window);
        Answers answers;
        answers.press(asWord).then([&](QDialog& dialog) {
            QVERIFY(dynamic_cast<QFileDialog&>(dialog).selectedNameFilter().contains("*.docx"));
            dialog.findChild<QLineEdit*>()->setText(it.files.path("b"));
            QMetaObject::invokeMethod(&dialog, "accept");
        });
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf(name), text);
        QVERIFY(it.files.contentOf("b.docx").startsWith("PK\x03\x04"));
        QCOMPARE(it.window->session().file().path, it.files.path("b.docx")); // it is that one now
        QVERIFY(!it.isModified());
        type(*it.window, "X");
        use(*it.window, "save"); // which has nothing to ask
        QVERIFY(answers.areDone());
        QVERIFY(!it.isModified());
    }

    void aNewDocumentIsOfferedAWordDocumentToo() {
        const FakeFiles files;
        FileTools tools;
        tools.ownFolder = files.path("own");
        MainWindow window(newDocument(), fakeTools(), tools);
        QVERIFY(isReady(window));
        type(window, "one");
        loseSomething(window);
        Answers answers;
        answers.choose(files.path("a.md")).press(asWord).then([](QDialog& dialog) { dialog.reject(); });
        use(window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(files.names(), QStringList()); // neither
        QVERIFY(window.session().file().path.isEmpty());

        // What is typed in the dialog counts, and is asked about again.
        answers.choose(files.path("a.md"))
            .press(asWord)
            .choose(files.path("b.md"))
            .press(asWord)
            .choose(files.path("a.docx"));
        use(window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(files.names(), QStringList("a.docx"));
        QCOMPARE(window.session().file().path, files.path("a.docx"));
    }

    void aCopyThatWouldLoseSomethingBecomesAWordDocument() {
        Opened it;
        QVERIFY(it.open("a.docx.md", "one\n"));
        loseSomething(*it.window);
        Answers answers;
        answers.choose(it.files.path("b.txt")).press(asWord).choose(it.files.path("b.docx"));
        use(*it.window, "saveCopy");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.names(), QStringList({"a.docx.md", "b.docx"}));
        QCOMPARE(it.window->session().file().path, it.files.path("a.docx.md"));
        QVERIFY(it.isModified());
    }

    void aWordDocumentIsNotOfferedAsOne() {
        const FakeFiles files;
        FileTools tools = files.tools();
        files.fate->report.add(LossSeverity::Lost, LossCode::NotInFormat, u"a chart");
        MainWindow window(newDocument(), fakeTools(), tools);
        QVERIFY(isReady(window));
        type(window, "one");
        Answers answers;
        answers.choose(files.path("a.docx")).then([](QDialog& dialog) {
            QVERIFY(!clickOn(dialog, asWord));
            dialog.reject();
        });
        use(window, "save");
        QVERIFY(answers.areDone());
    }

    void aCopyInAnotherFormatIsWrittenAnew() {
        Opened it;
        QVERIFY(it.open("a.txt", "one\n"));
        use(*it.window, "selectAll");
        use(*it.window, "bold");
        Answers answers;
        answers.press("Save a Copy…").choose(it.files.path("a.docx"));
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("a.txt"), QByteArray("one\n"));
        QVERIFY(it.files.contentOf("a.docx").startsWith("PK\x03\x04"));
        QCOMPARE(it.window->session().file().path, it.files.path("a.txt"));
        QVERIFY(it.isModified());
    }

    void theDialogOffersTheFormats() {
        Opened it;
        QVERIFY(it.open("a.md", "one\n"));
        Answers answers;
        const auto chooseWith = [&](const QString& name, const QString& ending) {
            answers.then([path = it.files.path(name), ending](QDialog& dialog) {
                auto& files = dynamic_cast<QFileDialog&>(dialog);
                QCOMPARE(files.nameFilters().size(), 4);
                QVERIFY(files.selectedNameFilter().contains("*.md")); // its own first
                for (const QString& filter : files.nameFilters())
                    if (filter.contains(ending)) {
                        files.selectNameFilter(filter);
                        Q_EMIT files.filterSelected(filter);
                    }
                dialog.findChild<QLineEdit*>()->setText(path);
                QMetaObject::invokeMethod(&dialog, "accept");
            });
        };
        chooseWith("copy 1.2", "*.txt");
        use(*it.window, "saveCopy");
        chooseWith("copy", "*.docx");
        use(*it.window, "saveCopy");
        chooseWith("other.markdown", "*.docx"); // what is typed counts
        use(*it.window, "saveCopy");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.names(), QStringList({"a.md", "copy 1.2.txt", "copy.docx", "other.markdown"}));
        QCOMPARE(it.files.contentOf("copy 1.2.txt"), QByteArray("one"));
        QVERIFY(it.files.contentOf("copy.docx").startsWith("PK"));
        QCOMPARE(it.files.contentOf("other.markdown"), QByteArray("one\n"));
    }

    void whatOnlyMarkdownCanHoldIsKeptThere() {
        const QByteArray text = "---\ntitle: a\n---\n\nText.\n\n[b]: u\n";
        Opened it;
        QVERIFY(it.open("a.md", text));
        QVERIFY(
            field<MessageBar>(*it.window, "About this file").text().contains("2 things that can be kept"));
        Answers answers;
        answers.choose(it.files.path("copy.md"));
        use(*it.window, "saveCopy");
        QCOMPARE(it.files.contentOf("copy.md"), text);
        for (const char* name : {"a.docx", "a.txt"}) {
            answers.choose(it.files.path(name)).then([](QDialog& dialog) {
                QCOMPARE(linesIn(dialog).size(), 2);
                QVERIFY(linesIn(dialog).constFirst().contains("front matter"));
                QVERIFY(linesIn(dialog).constLast().contains("link definitions"));
                click(dialog, "Save");
            });
            use(*it.window, "saveCopy");
            QVERIFY(answers.areDone());
        }
        answers.choose(it.files.path("b.docx")).press("Save");
        use(*it.window, "saveAs");
        type(*it.window, "X");
        use(*it.window, "save"); // that file has never had them
        QVERIFY(answers.areDone());
        QVERIFY(!it.isModified());
    }

    void whatASaveWouldRuinIsAskedAbout() {
        const QByteArray text = "<b>one</b>\n\n| a |\n| --- |\n| b | c |\n";
        Opened it;
        QVERIFY(it.open("a.md", text));
        type(*it.window, "X");
        Answers answers;
        answers.then([](QDialog& dialog) {
            QCOMPARE(linesIn(dialog),
                     QStringList(
                         {"Missing: Markup that is not read as such (HTML), 2 times",
                          "Missing: Markup that is not read as such (cells beyond the columns of a table)"}));
            dialog.reject();
        });
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("a.md"), text);
        answers.press("Save");
        use(*it.window, "save");
        type(*it.window, "Y");
        use(*it.window, "save"); // it is gone now
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("a.md"), QByteArray("XY\\<b>one\\</b>\n\n| a |\n| --- |\n| b |\n"));
    }

    void whatWasGuessedOrBecomesOneIsAskedAbout_data() {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("why");
        QTest::addColumn<QByteArray>("saved");
        QTest::addRow("encoding") << QByteArray("caf\xE9\n") << "Windows-1252"
                                  << QByteArray("Xcaf\xC3\xA9\n");
        QTest::addRow("line ends") << QByteArray("a\nb\nc\r\n") << "line ends" << QByteArray("Xa\nb\nc\n");
        QTest::addRow("character") << QByteArray("a\xEF\xBF\xBF\n") << "cannot hold"
                                   << QByteArray("Xa\xEF\xBF\xBD\n");
        QTest::addRow("alert") << QByteArray("> [!NOTE]\n> b\n") << "alerts" << QByteArray("> X[!NOTE] b\n");
    }
    void whatWasGuessedOrBecomesOneIsAskedAbout() {
        QFETCH(const QByteArray, bytes);
        QFETCH(const QString, why);
        QFETCH(const QByteArray, saved);
        const QString name = why == "alerts" ? "a.md" : "a.txt";
        Opened it;
        QVERIFY(it.open(name, bytes));
        type(*it.window, "X");
        Answers answers;
        answers.then([why](QDialog& dialog) {
            QCOMPARE(linesIn(dialog).size(), 1);
            QVERIFY(linesIn(dialog).constFirst().contains(why));
            dialog.reject();
        });
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf(name), bytes);
        answers.press("Save");
        use(*it.window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf(name), saved);
        type(*it.window, "Y");
        use(*it.window, "save"); // it is asked once
        QVERIFY(!it.isModified());
    }

    void enterInCodeKeepsItOneBlock() {
        Opened it;
        QVERIFY(it.open("a.md", "```js\nlet a;\nlet b;\n```\n"));
        type(*it.window, "X");
        press(*it.window, Qt::Key_Return);
        use(*it.window, "save");
        QCOMPARE(it.files.contentOf("a.md"), QByteArray("```js\nX\nlet a;\nlet b;\n```\n"));
    }

    void aRecoveredTextFileIsSavedAsItWas_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QByteArray>("bytes");
        QTest::addRow("unknown ending") << "server.log" << QByteArray("one\n\n  two\n");
        QTest::addRow("no ending") << "README" << QByteArray("one");
        QTest::addRow("UTF-16 and CRLF") << "a.txt" << QByteArray("\xFF\xFEo\0\r\0\n\0n\0\xE9\0", 12);
        QTest::addRow("BOM and CR") << "a.txt" << QByteArray("\xEF\xBB\xBFone\rtwo\r");
        QTest::addRow("Markdown")
            << "a.md"
            << QByteArray("---\na: \"\xC3\xA9\"\n---\n\n# One\n\n- a **b** `c` [d](e \"f\")\n"
                          "  1. g\n\n> h\n\n```c++\ni\n\n\tj\n```\n\n---\n\n| k | l |\n| --- | "
                          "---: |\n| m |  |\n\n![n](o.png) ![p](p.png)\n\n[q]: r\n");
    }
    void aRecoveredTextFileIsSavedAsItWas() {
        QFETCH(const QString, name);
        QFETCH(const QByteArray, bytes);
        Opened it;
        const Bytes picture = bytesOf(quarters(20, 10), "PNG");
        it.files.put("p.png", QByteArray(reinterpret_cast<const char*>(picture.data()),
                                         static_cast<qsizetype>(picture.size())));
        QVERIFY(it.open(name, bytes));
        MainWindow& window = it.recovered();
        QCOMPARE(window.session().file().path, it.files.path(name));
        it.files.put(name, "theirs"); // so that something is written
        Answers answers;
        answers.press("Replace");
        use(window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf(name), bytes);
    }

    void aRecoveredFileOfAnUnknownKindAsksForItsPlace() {
        const auto forget = [](FileState& file) { file.format.reset(); }; // as an older note
        Opened it;
        QVERIFY(it.open("server.log", "one\n"));
        MainWindow& window = it.recovered(forget);
        Answers answers;
        answers.then([&](QDialog& dialog) {
            QVERIFY(qobject_cast<QFileDialog*>(&dialog));
            dialog.findChild<QLineEdit*>()->setText(it.files.path("new.txt"));
            QMetaObject::invokeMethod(&dialog, "accept");
        });
        use(window, "save");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("server.log"), QByteArray("one\n"));
        QCOMPARE(it.files.contentOf("new.txt"), QByteArray("one\n"));
    }

    void aRecoveredFileOfAKnownEndingKeepsItsKind() {
        Opened it;
        QVERIFY(it.open("a.txt", "one\n"));
        MainWindow& window = it.recovered([](FileState& file) { file.format.reset(); });
        type(window, "X");
        use(window, "save");
        QCOMPARE(it.files.contentOf("a.txt"), QByteArray("Xone\n"));
    }

    void aNoteWithWrongValuesLeavesTheKindToTheEnding() {
        Opened it;
        QVERIFY(it.open("a.txt", "\xEF\xBB\xBFone\r\n"));
        MainWindow& window = it.recovered({}, [](QByteArray note) {
            return note.replace("\"text\",", "\"odt\",").replace("\"crlf\"", "7");
        });
        QVERIFY(!window.session().file().format);
        type(window, "X");
        use(window, "save");
        QCOMPARE(it.files.contentOf("a.txt"), QByteArray("\xEF\xBB\xBFXone\n"));
    }

    void frontMatterThatIsTooLongForTheNoteIsToldAsLost() {
        Opened it;
        QVERIFY(it.open("a.md", "---\n" + QByteArray("a: b\n").repeated(300'000) + "---\nText.\n"));
        MainWindow& window = it.recovered();
        QCOMPARE(window.session().file().missing.size(), std::size_t{1});
        QCOMPARE(window.session().file().missing.front().detail, std::u16string(u"front matter"));
    }

    void picturesComeFromTheFolderOfTheFileOnly() {
        const FakeFiles files;
        QVERIFY(QDir(files.directory.path()).mkpath("in/deep"));
        const Bytes picture = bytesOf(quarters(20, 10), "PNG");
        const QByteArray bytes(reinterpret_cast<const char*>(picture.data()),
                               static_cast<qsizetype>(picture.size()));
        for (const char* name : {"outside.png", "in/a b.png", "in/deep/c.png"})
            files.put(name, bytes);
        files.put("in/text.png", "no picture");
        QVERIFY(QDir(files.directory.path()).mkpath("in2"));
        files.put("in2/d.png", bytes);
        const PictureLoader load = picturesBeside(files.path("in/a.md"), {});
        for (const char* good : {"a%20b.png", "a b.png", "deep/c.png", "./deep/../deep/c.png"})
            QVERIFY2(load(good).ok(), good);
        QCOMPARE(load("deep/c.png").value().pixelWidth, 20U);
        const QByteArray whole = files.path("in/a b.png").toUtf8();
        for (const char* bad :
             {"", ".", "deep", "none.png", "text.png", "../outside.png", "%2e%2e/outside.png",
              "deep/../../outside.png", "../in2/d.png", "..\\outside.png", "http://x.example/a.png",
              "file:a%20b.png", "file%3Aa%20b.png", "//host/share/a.png", "\\\\host\\share\\a.png",
              "data:image/png;base64,AAAA", "a%00b.png", whole.constData()})
            QVERIFY2(!load(bad).ok(), bad);
#ifndef Q_OS_WIN // where only administrators may make them
        QVERIFY(QFile::link(files.path("outside.png"), files.path("in/link.png")));
        QVERIFY(QFile::link(files.path("in/deep/c.png"), files.path("in/inner.png")));
        QVERIFY(QFile::link(files.path("in2"), files.path("in/folder")));
        QVERIFY(!load("link.png").ok());
        QVERIFY(!load("folder/d.png").ok());
        QVERIFY(load("inner.png").ok());
        // The folder itself may be reached by one.
        QVERIFY(QFile::link(files.path("in"), files.path("way")));
        QVERIFY(picturesBeside(files.path("way/a.md"), {})("deep/c.png").ok());
#endif
    }

    void picturesKeepTheirAddressInTheirFolder() {
        Opened it;
        const Bytes picture = bytesOf(quarters(4000, 1000), "PNG");
        it.files.put("a.png", QByteArray(reinterpret_cast<const char*>(picture.data()),
                                         static_cast<qsizetype>(picture.size())));
        const QByteArray text = "![A tree](a.png)\n\n![Far](https://x.example/b.png)\n";
        QVERIFY(it.open("a.md", text));
        QCOMPARE(picturesIn(*it.window), 1);
        for (const Leaf& leaf : Leaves(it.window->session().editor().document()).all)
            if (leaf.paragraph && !(*leaf.paragraph)->objects.empty()) {
                const Image& image = *std::get<Ref<Image>>((*leaf.paragraph)->objects.front());
                QVERIFY(image.width <= fromPoints(500) &&
                        image.height * 4 - image.width < 4); // fits the page
            }
        Answers answers;
        answers.choose(it.files.path("b.md"));
        use(*it.window, "saveCopy");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("b.md"), text);
        QVERIFY(QDir(it.files.directory.path()).mkpath("other"));
        answers.choose(it.files.path("other/c.md")).then([](QDialog& dialog) {
            QCOMPARE(linesIn(dialog).size(), 1);
            QVERIFY(linesIn(dialog).constFirst().contains("pictures"));
            click(dialog, "Save");
        });
        use(*it.window, "saveCopy");
        QVERIFY(answers.areDone());
        QCOMPARE(it.files.contentOf("other/c.md"), QByteArray("A tree\n\n![Far](https://x.example/b.png)\n"));
    }
};

QTEST_MAIN(TextFilesTest)
#include "text_files_test.moc"
