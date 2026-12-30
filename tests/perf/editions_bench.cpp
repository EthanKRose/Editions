#include "app/action_registry.h"
#include "app/main_window.h"
#include "app/page_canvas.h"
#include "core/derived/field_values.h"
#include "core/style/default_document.h"
#include "io/docx/docx_exporter.h"
#include "platform/image_decoder.h"
#include "platform/page_painter.h"
#include "platform/shaping_locale.h"
#include "support/build.h"
#include "support/page_numbers.h"
#include "support/pictures.h"

#include <QApplication>
#include <QEventLoop>
#include <QFontDatabase>
#include <QImage>
#include <QKeyEvent>
#include <QPointer>
#include <QScrollBar>
#include <QSettings>
#include <QString>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTimer>
#include <QWheelEvent>
#include <QtEnvironmentVariables>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

// Measures what a person waits for (docs/SPEC.md 12): real events go to the real window, and the clock stops
// when everything is painted. Prints a table in milliseconds.
//
//     editions_bench [file]
//
// The file is such a table of an earlier run on the same kind of machine. Then the exit code is 1 if a p95 is
// over three times the one there, or if there is none. Set QT_QPA_PLATFORM=offscreen for no window, and
// QT_SCALE_FACTOR for another pixel ratio.

using namespace de;
using namespace de::test;

namespace {

using Clock = std::chrono::steady_clock;

double since(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

[[noreturn]] void fail(const char* reason) {
    std::printf("FAILED: %s\n", reason);
    std::exit(1);
}

// ---- The document ----

// About 100 pages of A4 with headings, lists, tables, 29 different photos and text in several looks, and a
// header with the number of the page and of all pages.
class HundredPages {
public:
    explicit HundredPages(std::uint32_t seed) : random_(seed) {}

    Document make() {
        std::vector<Block> list;
        for (int chapter = 0; chapter < 87; ++chapter) {
            list.push_back(block(styled(chapter % 4 == 0 ? "Heading1" : "Heading2", p(words(4)))));
            for (int i = 0; i < 4; ++i)
                list.push_back(block(paragraph()));
            for (int i = 0; i < 4; ++i) {
                Paragraph item = p(words(6 + pick(20)));
                ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
                props.style = "ListParagraph";
                item.props = ref(std::move(props));
                list.push_back(block(std::move(item)));
            }
            list.push_back(block(paragraph()));
            if (chapter % 3 == 0)
                list.push_back(block(ruledTable(8, chapter % 2 == 0)));
            if (chapter % 3 == 1) {
                Image image = photo(static_cast<std::uint32_t>(chapter));
                image.width = fromPoints(300);
                image.height = fromPoints(140);
                list.push_back(block(p({obj(std::move(image))})));
            }
            list.push_back(block(paragraph()));
        }
        Document result = withBody(defaultA4(), Numberer(1).list(BlockList(list)));
        NumberingLevel level;
        level.text = u"%1.";
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances.push_back({{1}, {0}, {}});
        result.numbering = ref(std::move(numbering));
        Paragraph head = p({r(u"Page "), pageField(), r(u" of "), countField()});
        head.id = {1'000'000}; // behind all of the body
        result = withStory(result, Story{{2}, StoryKind::Header, blocks(std::move(head)), {}});
        result.finalSection = ref(with(*result.finalSection, &SectionProps::headerDefault, StoryId{2}));
        return result;
    }

    // The document with a picture beside the text of every fourth long paragraph, in the middle of its lines.
    static Document withFloats(const Document& document) {
        const Image picture = photo(1);
        BlockList list = body(document);
        std::size_t index = 0;
        for (const Block& each : body(document)) {
            const auto* held = std::get_if<Ref<Paragraph>>(&each);
            if (!held || (*held)->text.size() < 200 || index++ % 4 != 0)
                continue;
            Image floating = picture;
            floating.width = fromPoints(120);
            floating.height = fromPoints(60);
            FloatLayout layout;
            layout.horizontal.offset = fromPoints(160);
            layout.vertical.offset = fromPoints(10);
            layout.distanceLeft = layout.distanceRight = fromPoints(9);
            floating.layout = layout;
            const InlineSlice added = slice({obj(std::move(floating))});
            list = withParagraph(list, (*held)->id, [&added](Paragraph& paragraph) {
                for (Run& run : paragraph.runs)
                    ++run.end;
                paragraph.runs.insert(paragraph.runs.begin(), added.runs.front());
                paragraph.text = added.text + paragraph.text;
                paragraph.objects.insert(paragraph.objects.begin(), added.objects.front());
            });
        }
        return withBody(document, list);
    }

    // One table of three columns.
    Document longTable(std::size_t rows, bool isFixed) {
        return withBody(defaultA4(), Numberer(1).list(blocks(ruledTable(rows, isFixed), p())));
    }

    // The first column is one cell, merged over all rows, with this many paragraphs of 40 words.
    Document mergedColumn(std::size_t rows, std::size_t paragraphs) {
        Table table = ruledTable(rows, true);
        for (std::size_t i = 0; i < rows; ++i) {
            std::vector<Block> text;
            const std::size_t count = i == 0 ? paragraphs : 1;
            text.reserve(count);
            for (std::size_t each = 0; each < count; ++each)
                text.push_back(block(p(i == 0 ? words(40) : std::u16string())));
            Row row = *table.rows[i];
            Cell cell = *row.cells[0];
            CellProps props = *cell.props;
            props.verticalMerge = i == 0 ? VerticalMerge::Start : VerticalMerge::Continue;
            cell.props = ref(std::move(props));
            cell.children = BlockList(text);
            row.cells[0] = ref(std::move(cell));
            table.rows[i] = ref(std::move(row));
        }
        return withBody(defaultA4(), Numberer(1).list(blocks(std::move(table), p())));
    }

    // One paragraph of 100,000 letters and spaces.
    Document longParagraph() {
        std::u16string text;
        while (text.size() < 100'000)
            text += words(100);
        text.resize(100'000);
        return withBody(defaultA4(), Numberer(1).list(blocks(p(std::move(text)))));
    }

    Document shortParagraphs(std::size_t count) {
        std::vector<Block> list;
        for (; count > 0; --count)
            list.push_back(block(p(words(8))));
        return withBody(defaultA4(), Numberer(1).list(BlockList(list)));
    }

    // A page of paragraphs with borders in all styles, most of them waves, and wave underlines.
    Document borderedPage() {
        std::vector<Block> list;
        for (std::uint8_t i = 0; i < 24; ++i) {
            const bool isWave = i % 2 == 0;
            constexpr std::uint8_t styles = 9; // all but None
            const Border border{isWave ? BorderStyle::Wave : static_cast<BorderStyle>(1 + i / 2 % styles),
                                static_cast<std::uint32_t>(4 + i % 3 * 4),
                                fromPoints(1),
                                {}};
            ParagraphProps props;
            props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = border;
            props.shading = Shading{ShadingPattern::Clear, 0, {}, {false, 0xEEEEFF}};
            Paragraph item = p(
                {r(words(8)), r(words(5), only(&RunProps::underline, Underline{UnderlineStyle::Wave, {}}))});
            item.props = ref(std::move(props));
            list.push_back(block(std::move(item)));
        }
        list.push_back(block(p(words(40)))); // to type in
        return withBody(defaultA4(), Numberer(1).list(BlockList(list)));
    }

private:
    // The same fonts and paper everywhere.
    static Document defaultA4() {
        Document result = defaultDocument(PageSize::A4);
        StyleSheet styles = *result.styles;
        RunProps look = *styles.defaultRun;
        look.fontAscii = look.fontHighAnsi = look.fontEastAsia = look.fontComplex = u"Noto Sans";
        styles.defaultRun = ref(std::move(look));
        result.styles = ref(std::move(styles));
        return result;
    }

    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    std::u16string words(std::size_t count) {
        static constexpr const char16_t* all[] = {u"a",     u"in",        u"office", u"waffle",  u"the",
                                                  u"Lorem", u"document,", u"page",   u"typing.", u"quick"};
        std::u16string result;
        for (; count > 0; --count) {
            result += all[pick(std::size(all))];
            result += u' ';
        }
        return result;
    }

    // A JPEG of 12 megapixels as from a phone, with noise so that it does not decode faster than one. Shown
    // in another proportion, which costs nothing.
    static Image photo(std::uint32_t number) {
        constexpr int width = 4000, height = 3000;
        QImage picture(width / 4, height / 4, QImage::Format_RGB32);
        std::mt19937 random(number);
        for (int y = 0; y < picture.height(); ++y)
            for (int x = 0; x < picture.width(); ++x) {
                const auto noise = static_cast<int>(random() % 48);
                picture.setPixel(x, y,
                                 qRgb(x * 200 / width * 4 + noise, y * 200 / height * 4 + noise,
                                      static_cast<int>(number * 2) + noise));
            }
        const Bytes bytes =
            bytesOf(picture.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation), "jpeg");
        if (bytes.empty())
            fail("Qt cannot write a JPEG");
        Image result;
        result.blob = Blob(bytes);
        result.pixelWidth = width;
        result.pixelHeight = height;
        return result;
    }

    static Paragraph styled(const char* style, Paragraph paragraph) {
        paragraph.props = ref(only(&ParagraphProps::style, style));
        return paragraph;
    }

    Paragraph paragraph() {
        std::vector<Piece> pieces{r(words(20 + pick(30)))};
        pieces.push_back(r(words(4), bold()));
        pieces.push_back(r(words(10 + pick(30))));
        pieces.push_back(r(words(5), only(&RunProps::italic, true)));
        pieces.push_back(r(words(4), only(&RunProps::underline, Underline())));
        pieces.push_back(r(words(4), only(&RunProps::fontAscii, u"Noto Serif")));
        return p(pieces);
    }

    // Three columns with borders and a shaded header row that repeats.
    Table ruledTable(std::size_t rows, bool isFixed) {
        Table result = table(row(small(), small(), small()));
        Row header = *result.rows.front();
        header.props = ref(only(&RowProps::repeatAsHeader, true));
        for (Ref<Cell>& each : header.cells) {
            Cell shaded = *each;
            shaded.props =
                ref(only(&CellProps::shading, Shading{ShadingPattern::Clear, 0, {}, {false, 0x1F3864}}));
            each = ref(std::move(shaded));
        }
        result.rows = {ref(std::move(header))};
        while (result.rows.size() < rows)
            result.rows.push_back(ref(row(small(), cell(p(words(3 + pick(12)))), small())));
        result.grid.assign(3, fromPoints(150));
        TableProps props = only(&TableProps::fixedLayout, isFixed);
        props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderInsideH =
            props.borderInsideV = Border{BorderStyle::Single, 4, 0, {}};
        result.props = ref(std::move(props));
        return result;
    }

    Cell small() { return cell(p(words(3))); }

    std::mt19937 random_;
};

// ---- Measuring ----

constexpr std::size_t nameWidth = 34; // in the table

struct Measured {
    std::string name;
    double median = 0, p95 = 0, max = 0;
};

class Bench {
public:
    void add(std::string name, std::vector<double> times) {
        std::ranges::sort(times);
        const std::size_t count = times.size();
        Measured row{std::move(name), times[count / 2], times[(count * 95 + 99) / 100 - 1], times.back()};
        std::printf("%-*s %8.1f %8.1f %8.1f %6zu\n", static_cast<int>(nameWidth), row.name.c_str(),
                    row.median, row.p95, row.max, count);
        rows_.push_back(std::move(row));
    }

    // Whether all are at most three times what is stored.
    bool isWithin(const char* file) const {
        std::ifstream in(file);
        std::map<std::string, double> stored;
        for (std::string line; std::getline(in, line);) {
            double median = 0, p95 = 0;
            if (line.size() > nameWidth &&
                std::istringstream(line.substr(nameWidth)) >> median >> p95) // else it is not a row
                stored[line.substr(0, line.find_last_not_of(' ', nameWidth - 1) + 1)] = p95;
        }
        bool result = true;
        for (const Measured& row : rows_) {
            const auto found = stored.find(row.name);
            if (found != stored.end() && row.p95 <= 3 * found->second)
                continue;
            result = false;
            if (found == stored.end())
                std::printf("%s: no stored value\n", row.name.c_str());
            else
                std::printf("%s: p95 %.1f ms is over 3 times %.1f ms\n", row.name.c_str(), row.p95,
                            found->second);
        }
        return result;
    }

private:
    std::vector<Measured> rows_;
};

void letPass(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

class PaintCounter : public QObject {
public:
    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        count += event->type() == QEvent::Paint ? 1 : 0;
        return false;
    }
    int count = 0;
};

// A window of the size of a laptop's screen.
class View {
public:
    explicit View(Document document) : window_(std::move(document), {}, withoutCopies()) {
        window_.setAttribute(Qt::WA_ShowWithoutActivating);
        window_.resize(1440, 850);
        canvas().viewport()->installEventFilter(&paints_);
        window_.show();
        while (paints_.count == 0) {
            if (since(start_) > 10'000)
                fail("the window is not painted; is the screen locked?");
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
        }
        openedIn_ = since(start_);
    }

    PageCanvas& canvas() { return window_.canvas(); }
    std::size_t pages() { return window_.session().layout().pages().size(); }
    double openedIn() const { return openedIn_; }

    void waitForLayout() {
        const auto start = Clock::now();
        do {
            letPass(5);
            if (since(start) > 60'000)
                fail("layout does not end");
        } while (!window_.session().layout().state().isComplete());
    }

    // What `act` and painting take, without waiting for the screen.
    double frame(const std::function<void()>& act) {
        const int before = paints_.count;
        const auto start = Clock::now();
        act();
        QEvent update(QEvent::UpdateRequest); // what the system sends when it wants the next frame
        QCoreApplication::sendEvent(&window_, &update);
        const double result = since(start);
        if (paints_.count == before)
            fail("nothing was painted");
        return result;
    }

    double press(int key, const QString& text) {
        return frame([&] {
            QKeyEvent event(QEvent::KeyPress, key, {}, text);
            QCoreApplication::sendEvent(&canvas(), &event);
        });
    }

    double trigger(const char* action) {
        return frame([&] { window_.findChild<ActionRegistry*>()->action(action)->trigger(); });
    }

    // Into the text paragraph that is nearest to this part of the document, which comes into view first.
    void goTo(double part) {
        goAmong(part, [](const Paragraph& each) { return each.text.size() > 200; });
    }
    void goToFloat(double part) {
        goAmong(part, [](const Paragraph& each) { return each.text.size() > 200 && !each.objects.empty(); });
    }
    void goToListItem(double part) {
        goAmong(part, [](const Paragraph& each) { return each.props->numbering.has_value(); });
    }

    // Into the middle of a table whose columns fit what is in them, as they do in a new one.
    void goToCell(double part) {
        std::vector<Ref<Table>> all;
        for (const Block& each : body(window_.session().editor().document()))
            if (const auto* held = std::get_if<Ref<Table>>(&each);
                held && !(*held)->props->fixedLayout.value_or(false))
                all.push_back(*held);
        const Table& chosen = *all.at(static_cast<std::size_t>(part * static_cast<double>(all.size() - 1)));
        const Row& row = *chosen.rows[chosen.rows.size() / 2];
        put({std::get<Ref<Paragraph>>(row.cells[1]->children.at(0))->id, 0});
    }

    // Into the middle cell of a row of the table that the document begins with.
    void goToRow(double part) {
        const Document document = window_.session().editor().document();
        const auto& rows = std::get<Ref<Table>>(body(document).at(0))->rows;
        const Row& row = *rows[static_cast<std::size_t>(part * static_cast<double>(rows.size() - 1))];
        put({std::get<Ref<Paragraph>>(row.cells[1]->children.at(0))->id, 0});
    }

    // Into the last paragraph of its first cell.
    void goToEndOfFirstCell() {
        const Document document = window_.session().editor().document();
        const BlockList& text =
            std::get<Ref<Table>>(body(document).at(0))->rows.front()->cells.front()->children;
        put({std::get<Ref<Paragraph>>(text.at(text.size() - 1))->id, 0});
    }

    // Into the header of the page in view, a new one the first time.
    void goToHeader(double part) {
        canvas().leaveHeader();
        goTo(part);
        canvas().editHeader(RegionKind::Header);
        press(Qt::Key_X, QStringLiteral("x"));
        waitForLayout();
    }

    std::vector<double> type(int count) {
        const QString text = QStringLiteral("typing some words here ");
        std::vector<double> result;
        for (int i = 0; i < count; ++i) {
            const QChar letter = text[i % text.size()];
            result.push_back(press(letter.toUpper().unicode(), letter));
            letPass(10);
        }
        waitForLayout();
        return result;
    }

    std::vector<double> pressEnter(int count) {
        std::vector<double> result;
        for (int i = 0; i < count; ++i) {
            result.push_back(press(Qt::Key_Return, QStringLiteral("\r")));
            waitForLayout();
        }
        return result;
    }

    // Through all pages, 400 pixels a frame, as after a hard push. The pages drawn ahead count too, because
    // the next frame waits for them.
    std::vector<double> scroll() {
        QScrollBar& bar = *canvas().verticalScrollBar();
        bar.setValue(0);
        letPass(50);
        const int lines = QGuiApplication::styleHints()->wheelScrollLines();
        const QPoint turn(0, -400 * 120 / (lines * bar.singleStep()));
        const QPointF at = canvas().viewport()->rect().center();
        std::vector<double> result;
        while (bar.value() < bar.maximum()) {
            const auto start = Clock::now();
            const int before = bar.value();
            frame([&] {
                QWheelEvent event(at, canvas().viewport()->mapToGlobal(at), {}, turn, Qt::NoButton, {},
                                  Qt::NoScrollPhase, false);
                QCoreApplication::sendEvent(canvas().viewport(), &event);
            });
            QCoreApplication::processEvents();
            result.push_back(since(start));
            if (bar.value() == before)
                fail("the wheel does not scroll");
        }
        return result;
    }

    // The same at 60 frames a second, so that the pictures come meanwhile. What the window does before the
    // next frame counts too, but not the pause.
    std::vector<double> scrollSteadily() {
        QScrollBar& bar = *canvas().verticalScrollBar();
        bar.setValue(0);
        std::vector<double> result;
        while (bar.value() < bar.maximum()) {
            const auto start = Clock::now();
            double busy = frame([&] { bar.setValue(bar.value() + 400); });
            while (since(start) < 16) {
                const auto turn = Clock::now();
                QCoreApplication::processEvents();
                busy += since(turn);
                std::this_thread::sleep_for(std::chrono::microseconds{500});
            }
            result.push_back(busy);
        }
        return result;
    }

    // All that is in the window at a sharp zoom, drawn from nothing.
    std::vector<double> redraw(int count) {
        std::vector<double> result;
        result.reserve(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i) // another zoom each time, so no picture is left
            result.push_back(frame([&] { canvas().setZoom(i % 2 == 0 ? 2 : 1.99); }));
        return result;
    }

    // Somewhere else, as with the scroll bar.
    std::vector<double> jump(int count, std::uint32_t seed) {
        QScrollBar& bar = *canvas().verticalScrollBar();
        std::mt19937 random(seed);
        std::vector<double> result;
        for (int i = 0; i < count; ++i) {
            const auto start = Clock::now();
            const auto place = static_cast<int>(random() % static_cast<unsigned>(bar.maximum()));
            frame([&] { bar.setValue(place); });
            QCoreApplication::processEvents();
            result.push_back(since(start));
        }
        return result;
    }

private:
    // Nothing goes into the folder of the person at this computer.
    static FileTools withoutCopies() {
        FileTools result;
        result.recoveryFolder.clear();
        return result;
    }
    void put(const Position& place) {
        if (!window_.session().editor().setSelection({place, place}).ok())
            fail("no such place");
        press(Qt::Key_X, QStringLiteral("x"));
        waitForLayout();
    }
    void goAmong(double part, const std::function<bool(const Paragraph&)>& isWanted) {
        std::vector<Ref<Paragraph>> all;
        for (const Block& each : body(window_.session().editor().document()))
            if (const auto* held = std::get_if<Ref<Paragraph>>(&each); held && isWanted(**held))
                all.push_back(*held);
        const Paragraph& chosen =
            *all.at(static_cast<std::size_t>(part * static_cast<double>(all.size() - 1)));
        put({chosen.id, static_cast<std::uint32_t>(chosen.text.size() / 2)});
    }

    Clock::time_point start_ = Clock::now(); // before the window is made
    MainWindow window_;
    PaintCounter paints_;
    double openedIn_ = 0;
};

// ---- Files ----

// The first time that a window with a file has a page to paint.
class FirstPage : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (window || event->type() != QEvent::Paint)
            return false;
        for (MainWindow* each : MainWindow::all())
            if (watched == each->canvas().viewport() && !each->session().file().path.isEmpty() &&
                !each->session().layout().pages().empty())
                window = each;
        return false;
    }
    QPointer<MainWindow> window;
};

// Opens the document from a file as the menu does, waits for all pages, changes a letter and saves.
void measureFiles(Bench& bench, const Document& document) {
    const QTemporaryDir folder;
    QSettings::setDefaultFormat(QSettings::IniFormat); // not those of the person at this computer
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.filePath("settings"));
    FileTools tools;
    tools.ownFolder = folder.filePath("writing");
    tools.recoveryFolder.clear();
    const QString path = folder.filePath("hundred.docx");
    MemorySink bytes;
    const auto written = DocxExporter().write(document, {computeFieldValues(document), {}}, bytes, {});
    if (!written || std::ranges::any_of(written.value().items, [](const LossItem& each) {
            return each.severity == LossSeverity::Lost; // the window would ask about it
        }))
        fail("the document cannot be written");
    std::ofstream(path.toStdString(), std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.bytes().data()),
               static_cast<std::streamsize>(bytes.bytes().size()));

    const auto waitFor = [](const char* what, const std::function<bool()>& isDone) {
        const auto start = Clock::now();
        while (!isDone()) {
            if (since(start) > 60'000)
                fail(what);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
        }
    };
    std::vector<double> first, all, saved;
    for (int i = 0; i < 10; ++i) {
        MainWindow start(newDocument(), {}, tools); // closes itself when the file is open
        start.setAttribute(Qt::WA_ShowWithoutActivating);
        start.resize(1440, 850);
        start.show();
        letPass(50);
        FirstPage page;
        qApp->installEventFilter(&page);
        const auto begin = Clock::now();
        start.open(path, true);
        waitFor("the file does not open", [&] { return !page.window.isNull(); });
        first.push_back(since(begin));
        MainWindow& window = *page.window;
        waitFor("layout does not end", [&] { return window.session().layout().state().isComplete(); });
        all.push_back(since(begin));

        QKeyEvent key(QEvent::KeyPress, Qt::Key_X, {}, QStringLiteral("x"));
        QCoreApplication::sendEvent(&window.canvas(), &key);
        if (!window.session().editor().isModified())
            fail("the key changed nothing");
        const auto saving = Clock::now();
        window.registry().action("save")->trigger();
        waitFor("the file is not saved", [&] { return !window.session().editor().isModified(); });
        saved.push_back(since(saving));
        window.close();
        waitFor("the window does not close", [&] { return page.window.isNull(); });
    }
    bench.add("file, 100 pages, first page", first);
    bench.add("file, 100 pages, all pages", all);
    bench.add("file, 100 pages, save", saved);
}

} // namespace

int main(int argc, char** argv) try {
#ifdef Q_OS_MACOS
    if (!qEnvironmentVariableIsSet(largestGlyphImage)) // as in main.cpp
        qputenv(largestGlyphImage, "256");
#endif
    qputenv(noImageThreads, "1"); // as in main.cpp
    const QApplication app(argc, argv);
    useSameShapingEverywhere();
    for (const char* file : {"NotoSans-Regular", "NotoSans-Italic", "NotoSerif-Regular"})
        if (QFontDatabase::addApplicationFont(
                QStringLiteral(DE_FIXTURE_DIR "/fonts/%1.ttf").arg(QLatin1StringView(file))) < 0)
            fail("a font is missing");
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    Bench bench;
    constexpr std::uint32_t seed = 12; // always the same document
    HundredPages documents(seed);
    const Document document = documents.make();
    std::vector<double> empty, full;
    std::printf("%-*s %8s %8s %8s %6s\n", static_cast<int>(nameWidth), "milliseconds", "median", "p95", "max",
                "count");
    for (int i = 0; i < 10; ++i) {
        empty.push_back(View(newDocument()).openedIn());
        full.push_back(View(document).openedIn());
    }
    bench.add("new document, first page", empty);
    bench.add("100 pages, first page", full);
    measureFiles(bench, document);

    View view(document);
    view.waitForLayout();
    if (view.pages() < 95 || view.pages() > 110) {
        std::printf("%zu pages\n", view.pages());
        fail("the document does not have about 100 pages");
    }
    for (const int zoom : {100, 200, 400}) {
        const std::string at = std::to_string(zoom) + "%, ";
        view.canvas().setZoom(zoom / 100.0);
        for (const auto& [name, part] : {std::pair{"beginning", 0.0}, {"middle", 0.5}, {"end", 1.0}}) {
            view.goTo(part);
            bench.add(at + "key, " + name, view.type(100));
        }
        view.goTo(0);
        bench.add(at + "Enter, beginning", view.pressEnter(20));
        bench.add(at + "scroll 400 px", view.scroll());
        bench.add(at + "jump", view.jump(40, seed));
    }
    std::printf("%zu pages at the end, seed %u, %s, pixel ratio %.1f\n", view.pages(), seed,
                qPrintable(QGuiApplication::platformName()), view.canvas().devicePixelRatioF());

    view.canvas().setZoom(1);
    for (const auto& [name, part] : {std::pair{"beginning", 0.0}, {"end", 1.0}}) {
        view.goToHeader(part);
        bench.add(std::string("header, key, ") + name, view.type(50));
    }

    for (const int zoom : {100, 200}) {
        View mixed(document); // which has decoded no picture yet
        const std::string at = std::to_string(zoom) + "%, ";
        mixed.canvas().setZoom(zoom / 100.0);
        mixed.waitForLayout();
        bench.add(at + "scroll while pictures come", mixed.scrollSteadily());
        for (const auto& [name, part] : {std::pair{"beginning", 0.0}, {"middle", 0.5}, {"end", 1.0}}) {
            mixed.goToCell(part);
            bench.add(at + "key, cell, " + name, mixed.type(50));
            mixed.goToListItem(part);
            bench.add(at + "key, list item, " + name, mixed.type(50));
        }
    }

    View floating(HundredPages::withFloats(document));
    floating.waitForLayout();
    for (const auto& [name, part] : {std::pair{"beginning", 0.0}, {"middle", 0.5}, {"end", 1.0}}) {
        floating.goToFloat(part);
        bench.add(std::string("key, beside a picture, ") + name, floating.type(100));
    }
    bench.add("scroll, pictures beside text", floating.scroll());

    View bordered(documents.borderedPage());
    bench.add("borders, 200%, drawn again", bordered.redraw(20));
    bordered.goTo(0);
    bench.add("borders, 200%, key", bordered.type(20));

    for (const bool isFixed : {true, false}) {
        // With more cells, the columns are those of the grid.
        View cells(documents.longTable(isFixed ? 2000 : 1600, isFixed));
        cells.waitForLayout();
        const std::string name = isFixed ? "2,000 rows, " : "1,600 rows, fitted, ";
        for (const auto& [place, part] : {std::pair{"beginning", 0.0}, {"middle", 0.5}, {"end", 1.0}}) {
            cells.goToRow(part);
            bench.add(name + "key, " + place, cells.type(50));
        }
        bench.add(name + "scroll", cells.scroll());
    }

    View merged(documents.mergedColumn(1000, 500)); // whose text is on some 40 pages
    merged.waitForLayout();
    merged.goToEndOfFirstCell();
    bench.add("1,000 rows, merged, key, end", merged.type(50));

    View longest(documents.longParagraph());
    longest.goTo(0);
    bench.add("key, paragraph of 100,000 letters", longest.type(20));

    View many(documents.shortParagraphs(100'000));
    many.waitForLayout();
    many.trigger("selectAll");
    std::vector<double> allBold, undone;
    for (int i = 0; i < 3; ++i) {
        allBold.push_back(many.trigger("bold"));
        many.waitForLayout();
        undone.push_back(many.trigger("undo"));
        many.waitForLayout();
    }
    bench.add("100,000 paragraphs, all bold", allBold);
    bench.add("100,000 paragraphs, undo", undone);

    return argc > 1 && !bench.isWithin(argv[1]) ? 1 : 0;
} catch (const std::exception& error) {
    fail(error.what());
}
