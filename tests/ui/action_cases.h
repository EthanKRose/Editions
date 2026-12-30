#pragma once

#include "app/clipboard.h"
#include "app/find_bar.h"
#include "core/commands/images.h"
#include "support/pictures.h"
#include "ui/controls.h"
#include "ui/fake_files.h"

#include <QClipboard>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTemporaryDir>

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// What actions_test.cpp knows of each action, the places where it tries them, and what it sees then.
namespace de::test {

// ---- The document and its places ----

// A picture beside the text.
inline Image floating(std::uint32_t order) {
    Image image = imageOf(quarters(20, 20));
    image.layout = FloatLayout{};
    image.layout->stackOrder = order;
    return image;
}

// Two sections. The second one has a header, on page 2.
inline Document everything() {
    const std::vector<Block> list{
        block(p(u"Some words in the body")),
        block(with(only(&ParagraphProps::numbering, NumId{1}), p(u"Some words in a list"))),
        block(table(row(cell(p(u"Some words in a cell")), cell(p(u"two"))),
                    row(cell(p(u"three")), cell(p(u"four"))))),
        block(p({r(u"Some words and "), obj(imageOf(quarters(60, 40))), r(u" a picture")})),
        block(p({r(u"the end of the section"), obj(floating(1))})),
        block(p({r(u"Some words on another page"), obj(floating(3))})),
    };
    Document result = withBody(defaultDocument(PageSize::A4), Numberer(1).list(BlockList(list)));
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    result.numbering = ref(std::move(numbering));

    std::vector<Block> all(result.stories->body()->blocks.begin(), result.stories->body()->blocks.end());
    Paragraph last = *std::get<Ref<Paragraph>>(all[4]);
    last.mark.sectionBreak = result.finalSection;
    all[4] = block(std::move(last));
    Paragraph top = p(u"Some words in the header");
    top.id = {900};
    result = withStory(withBody(result, BlockList(all)),
                       Story{{500}, StoryKind::Header, blocks(std::move(top)), {}});
    SectionProps headed = *result.finalSection;
    headed.headerDefault = StoryId{500};
    result.finalSection = ref(std::move(headed));
    return result;
}

inline constexpr const char* everywhere = "body words list cell header picture";
inline QStringList placesIn(const char* places) { return QString(places).split(' '); }

inline void goTo(MainWindow& window, const QString& place) {
    const auto put = [&window](std::size_t index, std::uint32_t from, std::uint32_t to) {
        const BlockId id = paragraph(window, index)->id;
        QVERIFY(window.canvas().run([&](const EditContext&) {
            Transaction result;
            result.selectionAfter = Selection{{id, from}, {id, to}};
            return result;
        }));
    };
    if (place == "body")
        put(0, 7, 7);
    else if (place == "words")
        put(0, 5, 10);
    else if (place == "list")
        put(1, 7, 7);
    else if (place == "cell")
        put(2, 7, 7);
    else if (place == "picture")
        put(6, 15, 16);
    else if (place == "header") {
        put(8, 0, 0);
        press(window, "editHeader");
        for (int i = 0; i < 7; ++i)
            press(window, Qt::Key_Right);
        QCOMPARE(window.canvas().edited().value_or(EditedPart()).area.section, std::size_t{1});
        QCOMPARE(head(window), (Position{{900}, 7}));
    } else {
        QFAIL(qPrintable(place));
    }
}

// ---- What can be seen ----

struct State {
    Document document;
    std::optional<UndoLabel> undo, redo;
    RunProps look; // of what is typed next
    Selection selection;
    double zoom = 0;
    std::optional<EditedPart> part;
    const QWidget* focus = nullptr;
    bool hasBar = false, isPainting = false;
    QStringList files; // in the folder of the test
    qsizetype windows = 0;
    QString copied; // for other apps, and here
    std::shared_ptr<const Slice> slice;
};

inline const FakeFiles& testFiles() {
    static const FakeFiles files;
    return files;
}

inline State stateOf(MainWindow& window) {
    const EditContext context = window.session().editor().context();
    return {context.document,
            window.session().editor().undoLabel(),
            window.session().editor().redoLabel(),
            context.typingProps ? *context.typingProps : RunProps(),
            context.selection,
            window.canvas().zoom(),
            window.canvas().edited(),
            QApplication::focusWidget(),
            window.findBar().isVisible(),
            window.canvas().isPainting(),
            testFiles().names(),
            MainWindow::all().size(),
            QGuiApplication::clipboard()->text(),
            copiedSlice()};
}

inline QStringList differences(const State& a, const State& b) {
    QStringList result;
    const auto note = [&result](bool isSame, const char* name) {
        if (!isSame)
            result += name;
    };
    note(a.document == b.document, "document");
    note(a.undo == b.undo && a.redo == b.redo, "history");
    note(a.look == b.look, "look");
    note(a.selection == b.selection, "selection");
    note(a.zoom == b.zoom, "zoom");
    note(a.part == b.part, "part");
    note(a.focus == b.focus, "focus");
    note(a.hasBar == b.hasBar, "bar");
    note(a.isPainting == b.isPainting, "brush");
    note(a.files == b.files, "files");
    note(a.windows == b.windows, "windows");
    note(a.copied == b.copied && a.slice == b.slice, "clipboard");
    return result;
}

// ---- A case for each action ----

enum class Opens : std::uint8_t { Nothing, Dialog, Menu, Quits };

struct Case {
    const char* id = "";
    const char* effects = ""; // one of them has to come
    // So that there is something to do: to clear a format where there is none, to indent less at the margin
    // and to align text as it is already are possible, and change nothing.
    std::function<void(MainWindow&)> prepare = {};
    const char* places = everywhere; // where it works; elsewhere it is disabled
    Opens opens = Opens::Nothing;
    std::function<void(QDialog&)> change = {}; // before the dialog is accepted
};

// Actions to do before.
inline std::function<void(MainWindow&)> after(std::initializer_list<const char*> ids) {
    return [all = std::vector<const char*>(ids)](MainWindow& window) {
        for (const char* id : all)
            press(window, id);
    };
}
inline void copySomething(MainWindow& /*window*/) { QGuiApplication::clipboard()->setText("pasted"); }
inline void searchForWords(MainWindow& window) {
    press(window, "find");
    fill(window.findBar(), "Find", "words");
    QTest::keyClick(&window.findBar(), Qt::Key_Escape);
    QVERIFY(window.canvas().hasFocus());
}
inline void enterPath(QDialog& dialog, const QString& path) {
    qobject_cast<QFileDialog*>(&dialog)->selectFile(path);
    dialog.findChild<QLineEdit*>()->setText(path);
}
inline void enterNew(QDialog& dialog) { enterPath(dialog, testFiles().path("new")); }
// Puts the selected picture beside the text, with one behind it and one in front of it.
inline void betweenTwo(MainWindow& window) {
    QVERIFY(window.canvas().run([](const EditContext& context) {
        FloatLayout layout;
        layout.stackOrder = 2;
        return setImageLayout(context, layout);
    }));
}
inline QString picturePath() {
    static const QTemporaryDir directory;
    QString path = directory.filePath("a.png");
    if (!QFile::exists(path) && !quarters(40, 20).save(path))
        qFatal("no picture");
    return path;
}

inline const std::vector<Case>& cases() {
    static constexpr const char* textOrNext = "document look";
    static constexpr const char* inBody = "body words list picture";
    static constexpr const char* selected = "words picture";
    static constexpr const char* outOfHeader = "body words list cell picture";
    static const std::vector<Case> all{
        {"new", "windows"},
        {"open", "windows", [](MainWindow&) { testFiles().put("a.docx", "TEST\nopened"); }, everywhere,
         Opens::Dialog, [](QDialog& dialog) { enterPath(dialog, testFiles().path("a.docx")); }},
        {"openRecent", "windows",
         [](MainWindow& window) {
             for (const char* name : {"a.docx", "b.docx"})
                 addRecentFile(testFiles().put(name, "TEST\nopened"));
             window.registry().readRecent();
         },
         everywhere, Opens::Menu},
        {"close", "", {}, everywhere, Opens::Quits},
        {"save", "files", {}, everywhere, Opens::Dialog, enterNew},
        {"saveAs", "files", {}, everywhere, Opens::Dialog, enterNew},
        {"saveCopy", "files", {}, everywhere, Opens::Dialog, enterNew},
        {"exportPdf", "files", {}, everywhere, Opens::Dialog, enterNew},
        {"print", "files", {}, everywhere, Opens::Dialog},
        {"quit", "", {}, everywhere, Opens::Quits},
        {"undo", "document", after({"alignCenter"})},
        {"redo", "document", after({"alignCenter", "undo"})},
        {"cut", "document", {}, selected},
        {"copy", "clipboard", {}, selected},
        {"paste", "document", copySomething},
        {"pastePlain", "document", copySomething},
        {"selectAll", "selection"},
        {"find", "bar"},
        {"findNext", "bar"}, // nothing to find yet
        {"findNext", "selection", searchForWords},
        {"findPrevious", "bar"},
        {"findPrevious", "selection", searchForWords},
        {"replace", "bar"},
        {"zoomIn", "zoom"},
        {"zoomOut", "zoom"},
        {"actualSize", "zoom", after({"zoomIn"})},
        {"goToToolbar", "focus"},
        {"insertImage",
         "document",
         {},
         everywhere,
         Opens::Dialog,
         [](QDialog& dialog) {
             qobject_cast<QFileDialog*>(&dialog)->selectFile(picturePath());
             dialog.findChild<QLineEdit*>()->setText(picturePath());
         }},
        {"insertTable", "document", {}, everywhere, Opens::Dialog},
        {"insertFootnote", "document", {}, outOfHeader},
        {"deleteFootnote", "document", after({"insertFootnote"}), outOfHeader},
        {"font", textOrNext, {}, everywhere, Opens::Dialog, [](QDialog& dialog) { click(dialog, "Italic"); }},
        {"paragraph",
         "document",
         {},
         everywhere,
         Opens::Dialog,
         [](QDialog& dialog) { choose(dialog, "Alignment", "Right"); }},
        {"styles",
         "document",
         {},
         everywhere,
         Opens::Dialog,
         [](QDialog& dialog) {
             click(dialog, "New Paragraph Style");
             fill(dialog, "Name", "Quote");
         }},
        {"bold", textOrNext},
        {"italic", textOrNext},
        {"underline", textOrNext},
        {"textColor", textOrNext, {}, everywhere, Opens::Menu},
        {"highlight", textOrNext, {}, everywhere, Opens::Menu},
        {"copyFormat", "brush"},
        {"pasteFormat", textOrNext, after({"bold", "copyFormat", "copyFormat", "bold"})},
        {"clearFormat", textOrNext, after({"bold"})},
        {"alignLeft", "document", after({"alignCenter"})},
        {"alignCenter", "document"},
        {"alignRight", "document"},
        {"justify", "document"},
        {"lineSpacing", "document", {}, everywhere, Opens::Menu},
        {"bulletList", "document"},
        {"numberedList", "document"},
        {"multilevelList", "document"},
        {"indentMore", "document"},
        {"indentLess", "document", after({"indentMore"})},
        {"image",
         "document",
         {},
         "picture",
         Opens::Dialog,
         [](QDialog& dialog) { field<QPlainTextEdit>(dialog, "Alternative text").setPlainText("A flag"); }},
        {"wrapText", "document", {}, "picture", Opens::Menu},
        {"order", "document", betweenTwo, "picture", Opens::Menu},
        {"insertRowsAbove", "document", {}, "cell"},
        {"insertRowsBelow", "document", {}, "cell"},
        {"insertColumnsLeft", "document", {}, "cell"},
        {"insertColumnsRight", "document", {}, "cell"},
        {"deleteRows", "document", {}, "cell"},
        {"deleteColumns", "document", {}, "cell"},
        {"selectRows", "selection", {}, "cell"},
        {"selectColumns", "selection", {}, "cell"},
        {"selectTable", "selection", {}, "cell"},
        {"tableProperties",
         "document",
         {},
         "cell",
         Opens::Dialog,
         [](QDialog& dialog) { choose(dialog, "Table alignment", "Center"); }},
        {"columns",
         "document",
         {},
         everywhere,
         Opens::Dialog,
         [](QDialog& dialog) { fill(dialog, "Number of columns", "2"); }},
        {"columnBreak", "document", {}, inBody},
        {"mergeCells", "document", after({"selectRows"}), "cell"},
        {"splitCell", "document", {}, "cell", Opens::Dialog},
        {"pageSetup",
         "document",
         {},
         everywhere,
         Opens::Dialog,
         [](QDialog& dialog) { choose(dialog, "Paper", "A5"); }},
        {"pageBreak", "document", {}, inBody},
        {"sectionBreak", "document", {}, inBody},
        {"sectionBreakContinuous", "document", {}, inBody},
        {"sectionBreakEven", "document", {}, inBody},
        {"sectionBreakOdd", "document", {}, inBody},
        {"editHeader", "part", {}, outOfHeader},
        {"editFooter", "part"},
        {"differentFirstPage", "document", {}, "header"},
        {"differentEvenPages", "document", {}, "header"},
        {"sameAsBefore", "document", {}, "header"},
        {"pageNumber", "document"},
        {"pageCount", "document"},
        {"leaveHeader", "part", {}, "header"},
    };
    return all;
}

} // namespace de::test
