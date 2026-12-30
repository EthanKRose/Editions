#include "core/commands/images.h"
#include "core/commands/notes.h"
#include "core/commands/sections.h"
#include "core/edit/block_path.h"
#include "platform/placed_images.h"
#include "support/pictures.h"
#include "ui/controls.h"
#include "ui/editing.h"
#include "ui/saved.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QImage>
#include <QMenu>
#include <QMouseEvent>
#include <QPointF>
#include <QRectF>
#include <QScrollBar>
#include <QStatusBar>
#include <QStyleHints>
#include <QTest>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

// Moving a picture that is not in the line, by the mouse and by the arrow keys.

using namespace de;
using namespace de::test;

namespace {

Image floating(double x, double y, WrapMode wrap = WrapMode::Square) {
    Image result = imageOf(quarters(60, 40));
    result.width = pt(60);
    result.height = pt(40);
    FloatLayout layout;
    layout.wrap = wrap;
    layout.horizontal.offset = pt(x);
    layout.vertical.offset = pt(y);
    result.layout = layout;
    return result;
}

// A4 pages with so many short paragraphs, and the picture in the second one.
Document withFloat(int paragraphs, const Image& image) {
    std::vector<Block> list;
    for (int i = 0; i < paragraphs; ++i) {
        Paragraph made = i == 1 ? p({obj(image), r(u"the picture is here")}) : p(u"some words of a line");
        made.id = {static_cast<std::uint64_t>(i) + 1};
        list.push_back(block(std::move(made)));
    }
    return withBody(defaultDocument(PageSize::A4), BlockList(list));
}

const Document& documentOf(MainWindow& window) { return window.session().editor().document(); }

struct Drawn {
    std::size_t page = 0;
    PlacedImage picture;
};
// The one picture that is not in the line.
Drawn drawn(MainWindow& window) {
    const std::vector<Ref<PageLayout>>& pages = window.session().layout().state().pages;
    for (std::size_t page = 0; page < pages.size(); ++page)
        for (const PlacedImage& each : placedImages(*pages[page]))
            if (each.image->layout && !each.isRepeated)
                return {page, each};
    qFatal("no picture");
    return {}; // MSVC does not see that qFatal() ends the program
}

double scaleOf(MainWindow& window) { return window.canvas().zoom() * 96 / 72; }

QRectF areaOf(MainWindow& window, const Drawn& at) {
    const Rect& rect = at.picture.rect;
    return {window.canvas().pageRect(at.page).topLeft() +
                QPointF(toPoints(rect.x), toPoints(rect.y)) * scaleOf(window),
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scaleOf(window)};
}

void pressOn(MainWindow& window, QPointF place) { send(window, QEvent::MouseButtonPress, place, 5000); }
void moveTo(MainWindow& window, QPointF place) { send(window, QEvent::MouseMove, place, 5010); }
void release(MainWindow& window, QPointF place) { send(window, QEvent::MouseButtonRelease, place, 5020); }
// From the middle of the picture, by so many pixels.
void dragBy(MainWindow& window, QPointF by) {
    const QPointF from = areaOf(window, drawn(window)).center();
    pressOn(window, from);
    moveTo(window, from + by);
    release(window, from + by);
}

bool isNear(Emu a, Emu b) { return std::abs(a - b) <= pt(1); }

bool isPictureSelected(MainWindow& window) {
    return selectedImage(documentOf(window), selection(window)).has_value();
}
void selectByClick(MainWindow& window) {
    const QPointF middle = areaOf(window, drawn(window)).center();
    pressOn(window, middle);
    release(window, middle);
    QVERIFY(isPictureSelected(window));
}

} // namespace

class MovesTest : public WindowTest {
    Q_OBJECT

private slots:
    void aPictureIsDraggedInOneStep_data() {
        QTest::addColumn<double>("zoom");
        QTest::newRow("100%") << 1.0;
        QTest::newRow("200%") << 2.0;
    }
    void aPictureIsDraggedInOneStep() {
        QFETCH(double, zoom);
        MainWindow window(withFloat(10, floating(100, 50)), fakeTools());
        window.canvas().setZoom(zoom);
        QVERIFY(isReady(window));
        const Document before = documentOf(window);
        const Rect old = drawn(window).picture.rect;
        const QPointF from = areaOf(window, drawn(window)).center();
        // Less than the system calls a drag is a click.
        pressOn(window, from);
        moveTo(window, from + QPointF(QGuiApplication::styleHints()->startDragDistance() - 1, 0));
        release(window, from + QPointF(QGuiApplication::styleHints()->startDragDistance() - 1, 0));
        QVERIFY(documentOf(window) == before);
        QVERIFY(isPictureSelected(window));

        const QPointF by = QPointF(40, 30) * scaleOf(window);
        const QImage still = shown(window);
        pressOn(window, from);
        moveTo(window, from + by);
        QVERIFY(documentOf(window) == before); // not before it is let go
        QVERIFY(shown(window) != still);       // a frame follows
        release(window, from + by);
        const Rect now = drawn(window).picture.rect;
        QVERIFY2(isNear(now.x, old.x + pt(40)) && isNear(now.y, old.y + pt(30)),
                 qPrintable(QString("%1 %2").arg(toPoints(now.x - old.x)).arg(toPoints(now.y - old.y))));
        QVERIFY(isPictureSelected(window));
        survivesASave(documentOf(window));
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    void escapeGivesADragUp() {
        MainWindow window(withFloat(10, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        const Document before = documentOf(window);
        const QPointF from = areaOf(window, drawn(window)).center();
        pressOn(window, from);
        moveTo(window, from + QPointF(50, 50));
        press(window, Qt::Key_Escape);
        moveTo(window, from + QPointF(60, 60));
        release(window, from + QPointF(60, 60));
        QVERIFY(documentOf(window) == before);
        QVERIFY(isPictureSelected(window));
    }

    void aPictureStaysOnThePage() {
        MainWindow window(withFloat(10, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        dragBy(window, {-5000, -5000});
        Rect now = drawn(window).picture.rect;
        QVERIFY(now.x >= 0 && now.y >= 0 && now.x < pt(1) && now.y < pt(1));
        dragBy(window, {5000, 0});
        now = drawn(window).picture.rect;
        const Emu width = window.session().layout().state().pages.front()->width;
        QVERIFY(isNear(now.x + now.width, width));
    }

    void aPictureDroppedOnAnotherPageGoesThere_data() {
        QTest::addColumn<bool>("isTracked");
        QTest::newRow("untracked") << false;
        QTest::newRow("tracking on") << true;
    }
    void aPictureDroppedOnAnotherPageGoesThere() {
        QFETCH(bool, isTracked);
        MainWindow window(withFloat(120, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        QVERIFY(window.session().layout().state().pages.size() > 1);
        window.canvas().setZoom(0.25); // both pages close together
        window.session().editor().setTracking(isTracked);
        const Document before = documentOf(window);
        const Drawn old = drawn(window);
        const QPointF from = areaOf(window, old).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(200, 200) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        if (!window.canvas().viewport()->rect().contains(to.toPoint()))
            QFAIL("the second page is out of sight");
        release(window, to);
        const Drawn now = drawn(window);
        QCOMPARE(now.page, std::size_t{1});
        const std::optional<Position> left = old.picture.at, into = now.picture.at;
        QVERIFY(left && into && into->block != left->block);
        QVERIFY2(
            std::abs(now.picture.rect.x + now.picture.rect.width / 2 - pt(200)) <= pt(2) &&
                std::abs(now.picture.rect.y + now.picture.rect.height / 2 - pt(200)) <= pt(20),
            qPrintable(QString("%1 %2").arg(toPoints(now.picture.rect.x)).arg(toPoints(now.picture.rect.y))));
        QVERIFY(isPictureSelected(window));
        int pictures = 0;
        for (const Ref<PageLayout>& page : window.session().layout().state().pages)
            pictures += static_cast<int>(placedImages(*page).size());
        QCOMPARE(pictures, 1);
        QCOMPARE(window.statusBar()->currentMessage().contains("not tracked"), isTracked);
        survivesASave(documentOf(window));
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
    }

    // Cut and paste would accept the change that brought it, so it keeps its place in the text.
    void aPictureThatIsATrackedInsertionStaysOnItsPage() {
        MainWindow window(withFloat(120, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        const BlockId block = paragraph(window, 3)->id;
        window.session().editor().setTracking(true);
        select(window, {block, 0}, {block, 0});
        QVERIFY(window.canvas().run(
            [](const EditContext& context) { return insertImage(context, imageOf(quarters(40, 30))); }));
        select(window, {block, 0}, {block, 1});
        QVERIFY(window.canvas().run(
            [](const EditContext& context) { return wrapImage(context, WrapMode::InFront); }));
        const auto inserted = [&window]() -> std::optional<Drawn> {
            const std::vector<Ref<PageLayout>>& pages = window.session().layout().state().pages;
            for (std::size_t page = 0; page < pages.size(); ++page)
                for (const PlacedImage& each : placedImages(*pages[page]))
                    if (each.at && each.at->block == paragraph(window, 3)->id)
                        return Drawn{page, each};
            return {};
        };
        const std::optional<Drawn> before = inserted();
        QVERIFY(before);
        const QPointF from = areaOf(window, before.value_or(Drawn{})).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(200, 200) * scaleOf(window);
        const Document chosen = documentOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        QVERIFY(documentOf(window) == chosen);
        QVERIFY(window.statusBar()->currentMessage().contains("cannot"));
        const std::optional<Drawn> after = inserted();
        QVERIFY(after.has_value());
        QCOMPARE(after.value_or(Drawn{1, {}}).page, std::size_t{0});
        QVERIFY(paragraph(window, 3)->runs.front().marks != nullptr);
    }

    void aPictureOfAHeaderStaysInItsHeader() {
        MainWindow window(withFloat(120, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        QVERIFY(window.canvas().run(
            [](const EditContext& context) { return insertImage(context, imageOf(quarters(40, 20))); }));
        const Position behind = head(window);
        select(window, {behind.block, behind.offset - 1}, behind);
        QVERIFY(window.canvas().run(
            [](const EditContext& context) { return wrapImage(context, WrapMode::Square); }));
        const auto ofHeader = [&window] {
            for (const PlacedImage& each : placedImages(*window.session().layout().state().pages.front()))
                if (each.region == RegionKind::Header && each.image->layout)
                    return Drawn{0, each};
            qFatal("no picture in the header");
            return Drawn{}; // MSVC does not see that qFatal() ends the program
        };
        const BlockId anchor = ofHeader().picture.at.value_or(Position{}).block;
        const QPointF from = areaOf(window, ofHeader()).center();
        pressOn(window, from);
        moveTo(window, from + QPointF(60, 3000));
        release(window, from + QPointF(60, 3000));
        QCOMPARE(ofHeader().picture.at.value_or(Position{}).block, anchor);
        QVERIFY(ofHeader().picture.image->layout.value_or(FloatLayout{}).vertical.offset <
                window.session().layout().state().pages.front()->height);
    }

    void aPictureMovesInColumnsAndInACell() {
        for (const bool isCell : {false, true}) {
            Document made = withFloat(10, floating(10, 10, WrapMode::InFront));
            if (isCell)
                made = withBody(defaultDocument(PageSize::A4),
                                Numberer(1).list(blocks(
                                    p(u"before"),
                                    table(row(cell(p({obj(floating(5, 5, WrapMode::InFront)), r(u"a")}),
                                                   p(u"b"), p(u"c"), p(u"d"), p(u"e"), p(u"f")),
                                              cell(p(u"other")))),
                                    p(u"after"))));
            else {
                SectionProps two = *made.finalSection;
                two.columnCount = 2;
                made.finalSection = ref(std::move(two));
            }
            MainWindow window(made, fakeTools());
            QVERIFY(isReady(window));
            const Rect old = drawn(window).picture.rect;
            dragBy(window, QPointF(20, 10) * scaleOf(window));
            const Rect now = drawn(window).picture.rect;
            QVERIFY2(isNear(now.x, old.x + pt(20)) && isNear(now.y, old.y + pt(10)),
                     isCell ? "cell" : "columns");
        }
    }

    void theArrowKeysMoveAPictureInOneStep() {
        MainWindow window(withFloat(10, floating(100, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        selectByClick(window);
        const Document before = documentOf(window);
        const Rect old = drawn(window).picture.rect;
        press(window, Qt::Key_Right);
        QCOMPARE(drawn(window).picture.rect.x, old.x + pt(1));
        press(window, Qt::Key_Right);
        press(window, Qt::Key_Down, Qt::ShiftModifier);
        press(window, Qt::Key_Left, Qt::KeypadModifier);
        press(window, Qt::Key_Up);
        const Rect now = drawn(window).picture.rect;
        QCOMPARE(now.x, old.x + pt(1));
        QCOMPARE(now.y, old.y + pt(9));
        QVERIFY(isPictureSelected(window));
        survivesASave(documentOf(window));
        press(window, "undo");
        QVERIFY(documentOf(window) == before);
        press(window, "redo");
        QCOMPARE(drawn(window).picture.rect.y, old.y + pt(9));
    }

    void anotherActionEndsTheStep() {
        MainWindow window(withFloat(10, floating(100, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        selectByClick(window);
        press(window, Qt::Key_Right);
        const Document once = documentOf(window);
        selectByClick(window); // chosen again
        press(window, Qt::Key_Right);
        press(window, "undo");
        QVERIFY(documentOf(window) == once);
        // So do an undo and its redo, though they bring the same document back.
        press(window, "redo");
        const Document twice = documentOf(window);
        press(window, "undo");
        press(window, "redo");
        press(window, Qt::Key_Right);
        press(window, "undo");
        QVERIFY(documentOf(window) == twice);
        press(window, "undo");
        press(window, "redo");
        // A save keeps what it saved in reach.
        window.session().editor().markSaved(window.session().editor().takeSaveSnapshot().state);
        const Document saved = documentOf(window);
        press(window, Qt::Key_Right);
        press(window, "undo");
        QVERIFY(documentOf(window) == saved);
    }

    // A press that leaves the file as it was makes no step: the next one must not take an earlier one along.
    void arrowKeysBackAndForthLeaveEarlierEditsAlone() {
        MainWindow window(withFloat(10, floating(100, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        const BlockId block = paragraph(window, 3)->id;
        QVERIFY(window.canvas().run([block](const EditContext&) {
            Transaction result;
            result.selectionAfter = Selection{{block, 0}, {block, 0}};
            return result;
        }));
        type(window, "TYPED");
        const Document typed = documentOf(window);
        selectByClick(window);
        press(window, Qt::Key_Right);
        press(window, Qt::Key_Left);
        press(window, Qt::Key_Right);
        QVERIFY(textOf(window).contains("TYPED"));
        press(window, "undo");
        QVERIFY(documentOf(window) == typed);
    }

    void aChangeBetweenTwoPressesStays() {
        MainWindow window(withFloat(10, floating(100, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        selectByClick(window);
        press(window, Qt::Key_Right);
        QVERIFY(window.canvas().run([](const EditContext& context) {
            return setColumns(context, {.count = 2}, SectionScope::Selected);
        }));
        const Document two = documentOf(window);
        press(window, Qt::Key_Right);
        QCOMPARE(documentOf(window).finalSection->columnCount.value_or(1), std::uint32_t{2});
        press(window, "undo");
        QVERIFY(documentOf(window) == two);
    }

    void arrowKeysWithAPictureInTheLineGoOnAsBefore() {
        Image inLine = floating(0, 0);
        inLine.layout.reset();
        MainWindow window(withFloat(10, inLine), fakeTools());
        QVERIFY(isReady(window));
        const BlockId block = paragraph(window, 1)->id;
        select(window, {block, 0}, {block, 1});
        const Document before = documentOf(window);
        press(window, Qt::Key_Right);
        QVERIFY(documentOf(window) == before);
        QCOMPARE(selection(window), (Selection{{block, 1}, {block, 1}}));
    }

    // The caret can stand before the anchor of a picture, as at the start of a paragraph of many Word files.
    void shiftAndArrowsThatSelectGoOnSelecting() {
        MainWindow window(withFloat(10, floating(100, 50)), fakeTools());
        QVERIFY(isReady(window));
        const BlockId block = paragraph(window, 1)->id;
        QVERIFY(window.canvas().run([block](const EditContext&) {
            Transaction result;
            result.selectionAfter = Selection{{block, 0}, {block, 0}};
            return result;
        }));
        const Document before = documentOf(window);
        for (int i = 0; i < 5; ++i)
            press(window, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(documentOf(window) == before);
        QCOMPARE(selection(window), (Selection{{block, 0}, {block, 5}}));
    }

    void anEmptyParagraphKeepsItsLookWhenAPictureIsDroppedIntoIt() {
        ParagraphProps centred;
        centred.alignment = Alignment::Center;
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 120; ++i) {
            Paragraph made = i == 2 ? p({obj(floating(100, 50))}) : p(i > 40 ? u"" : u"some words of a line");
            made.id = {i};
            if (i == 2) // alone in a paragraph that looks like no other
                made.props = ref(centred);
            list.push_back(block(std::move(made)));
        }
        MainWindow window(withBody(defaultDocument(PageSize::A4), BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        const QPointF from = areaOf(window, drawn(window)).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(200, 200) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        const Drawn now = drawn(window);
        QCOMPARE(now.page, std::size_t{1});
        QVERIFY(now.picture.at);
        const Ref<Paragraph> into =
            paragraphsOf(documentOf(window)).at(now.picture.at.value_or(Position{}).block);
        QVERIFY(into->id.value > 40);
        QVERIFY(!into->props || !into->props->alignment);
    }

    void aPictureDroppedOnATableOfContentsGoesBesideIt() {
        const Document made = withFloat(120, floating(100, 50));
        std::vector<Block> list(body(made).begin(), body(made).end());
        FieldBlock field = contents(p(u"Chapter one"), p(u"Chapter two"), p(u"Chapter three"));
        field.id = {5000};
        field.children = Numberer(5001).list(field.children);
        list.insert(list.begin() + 70, block(field));
        MainWindow window(withBody(made, BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        const auto place =
            Geometry(window.session().layout().state()).caretRect({{{5002}, 3}, Affinity::After});
        QVERIFY(place);
        const PageRect found = place.value_or(PageRect{});
        const QPointF from = areaOf(window, drawn(window)).center();
        const QPointF to = window.canvas().pageRect(found.page).topLeft() +
                           QPointF(120, toPoints(found.rect.y) + 22) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        QCOMPARE(drawn(window).page, found.page);
        const BlockId into = drawn(window).picture.at.value_or(Position{}).block;
        QVERIFY2(into.value < 5000, qPrintable(QString::number(into.value)));
    }

    // It pushes the line of its own anchor to the next page if it comes down on it.
    void keysDoNotPushAPictureOffItsPage() {
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 60; ++i) {
            Paragraph made = p(u"some words of a line");
            made.id = {i};
            list.push_back(block(std::move(made)));
        }
        const Document plain = withBody(defaultDocument(PageSize::A4), BlockList(list));
        MainWindow probe(plain, fakeTools());
        QVERIFY(isReady(probe));
        QTRY_VERIFY(probe.session().layout().state().isComplete());
        std::uint64_t last = 0; // the paragraph at the foot of the first page
        for (std::uint64_t i = 1; i <= 60; ++i) {
            const auto found =
                Geometry(probe.session().layout().state()).caretRect({{{i}, 0}, Affinity::After});
            if (found && found->page == 0)
                last = i;
        }
        QVERIFY(last > 4);
        for (std::uint64_t anchor = last - 3; anchor <= last; ++anchor) {
            Paragraph holding = p({obj(floating(0, -40)), r(u"some words of a line")});
            holding.id = {anchor};
            std::vector<Block> changed = list;
            changed[anchor - 1] = block(std::move(holding));
            MainWindow window(withBody(plain, BlockList(changed)), fakeTools());
            QVERIFY(isReady(window));
            QTRY_VERIFY(window.session().layout().state().isComplete());
            select(window, {{anchor}, 0}, {{anchor}, 1});
            const std::size_t page = drawn(window).page;
            for (int i = 0; i < 50; ++i) {
                press(window, Qt::Key_Down);
                QCOMPARE(drawn(window).page, page);
            }
        }
    }

    void aCommentAtAPointBesideThePictureStaysOne() {
        Document made = withFloat(120, floating(100, 50));
        Paragraph words = p(u"comment");
        words.id = {100000};
        made = withStory(made, {{3}, StoryKind::Comment, blocks(words), {}});
        Comment comment;
        comment.id = {1};
        comment.story = {3};
        made.comments = ref(CommentTable({comment}));
        AnchorRecord record;
        record.anchor = {{7}, AnchorKind::CommentRange, {{2}, 0}, {{2}, 0}};
        record.payload = ref(AnchorPayload{{}, {}, {1}, {}});
        made.anchors = ref(AnchorTable(std::vector<AnchorRecord>{record}));
        MainWindow window(made, fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        const QPointF from = areaOf(window, drawn(window)).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(200, 200) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        QCOMPARE(drawn(window).page, std::size_t{1});
        QCOMPARE(documentOf(window).anchors->size(), std::size_t{1});
        QCOMPARE(documentOf(window).comments->all().size(), std::size_t{1});
        press(window, "undo");
        QVERIFY(documentOf(window) == made);
    }

    // The layout can be behind when the button is let go.
    void aPictureCanBeLetGoBeforeItsPageIsLaidOutAgain() {
        std::vector<Block> list;
        for (std::uint64_t i = 1; i <= 600; ++i) {
            Paragraph made = i == 300 ? p({obj(floating(100, 0)), r(u"here")}) : p(u"some words of a line");
            made.id = {i};
            list.push_back(block(std::move(made)));
        }
        MainWindow window(withBody(defaultDocument(PageSize::A4), BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        select(window, {{300}, 0}, {{300}, 1});
        const QPointF from = areaOf(window, drawn(window)).center();
        pressOn(window, from);
        moveTo(window, from + QPointF(40, 20));
        QVERIFY(window.canvas().run([](const EditContext& context) {
            return setColumns(context, {.count = 2}, SectionScope::Selected);
        }));
        release(window, from + QPointF(40, 20));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        QVERIFY(isPictureSelected(window));
    }

    void theViewFollowsAPictureThatTheKeysMoveOutOfSight() {
        MainWindow window(withFloat(40, floating(100, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().setZoom(2);
        selectByClick(window);
        const auto isSeen = [&window] {
            return QRectF(window.canvas().viewport()->rect()).contains(areaOf(window, drawn(window)));
        };
        for (const Qt::Key key : {Qt::Key_Down, Qt::Key_Up}) {
            for (int i = 0; i < 40; ++i)
                press(window, key, Qt::ShiftModifier);
            QVERIFY(isSeen());
        }
    }

    // Typing, moves by keys and by drops, page setup, undo and redo in a random order. An undo goes back to
    // the version of before a change; it passes over one only where key presses follow one another. Only now
    // and then is that looked at on the way, as an undo and a redo can hide what a step does to another.
    void everyStepCanBeUndoneExactlyAndTakesNothingElseAlong() {
        const Document original = withFloat(70, floating(100, 50, WrapMode::InFront));
        MainWindow window(original, fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        Editor& editor = window.session().editor();
        struct Version {
            Document document;
            StateId state;
            bool isKept = true; // no presses are joined over it
        };
        const auto now = [&] { return Version{editor.document(), editor.state()}; };
        const auto isAt = [&](const Version& version) {
            return editor.state() == version.state && editor.document() == version.document;
        };
        std::vector<Version> past;                // of before each change, the oldest first
        std::vector<std::vector<Version>> future; // what each undo passed, to be put back by its redo
        std::vector<Version> ahead;               // and where it came from
        // Takes from `past` what one undo has passed, newest first. Empty if it went nowhere that was.
        const auto passed = [&] {
            std::vector<Version> result;
            while (!past.empty()) {
                result.push_back(past.back());
                past.pop_back();
                if (isAt(result.back()))
                    return result;
                if (result.back().isKept)
                    break;
            }
            past.insert(past.end(), result.rbegin(), result.rend());
            return std::vector<Version>{};
        };
        const auto putBack = [&past](const std::vector<Version>& versions) {
            past.insert(past.end(), versions.rbegin(), versions.rend());
        };
        std::mt19937 random(7); // NOLINT(bugprone-random-generator-seed): tests are deterministic
        const auto pick = [&random](std::uint32_t count) { return static_cast<int>(random() % count); };
        bool wasKey = false; // the last change was a move by a key
        int joins = 0;
        for (int step = 0; step < 300; ++step) {
            const int what = pick(10);
            const Version before = now();
            const QString words = textOf(window).remove(QChar(0xFFFC));
            if (what >= 8) { // undo or redo
                if (what == 8 ? past.empty() : ahead.empty())
                    continue;
                press(window, what == 8 ? "undo" : "redo");
                if (what == 8) {
                    const std::vector<Version> gone = passed();
                    QVERIFY2(!gone.empty(), qPrintable(QString::number(step)));
                    future.push_back(gone);
                    ahead.push_back(before);
                } else {
                    QVERIFY2(isAt(ahead.back()), qPrintable(QString::number(step)));
                    putBack(future.back());
                    future.pop_back();
                    ahead.pop_back();
                }
                wasKey = false;
                QTRY_VERIFY(window.session().layout().state().isComplete());
                continue;
            }
            if (what < 4) { // a key
                if (!isPictureSelected(window))
                    selectByClick(window);
                const std::array keys{Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down};
                press(window, keys[static_cast<std::size_t>(pick(4))],
                      pick(3) == 0 ? Qt::ShiftModifier : Qt::NoModifier);
            } else if (what == 4) {
                const BlockId block = paragraph(window, 3 + static_cast<std::size_t>(pick(60)))->id;
                QVERIFY(window.canvas().run([block](const EditContext&) {
                    Transaction result;
                    result.selectionAfter = Selection{{block, 0}, {block, 0}};
                    return result;
                }));
                type(window, "x");
            } else if (what < 7) { // a drop, near or on another page
                dragBy(window, QPointF(pick(120) - 60, pick(2) == 0 ? pick(60) - 30 : pick(500) - 200));
            } else {
                const std::uint32_t count = 1 + static_cast<std::uint32_t>(pick(2));
                QVERIFY(window.canvas().run([count](const EditContext& context) {
                    return setColumns(context, {.count = count}, SectionScope::Selected);
                }));
            }
            QTRY_VERIFY(window.session().layout().state().isComplete());
            if (what != 4)
                QCOMPARE(textOf(window).remove(QChar(0xFFFC)), words);
            if (editor.state() == before.state) {
                QVERIFY2(editor.document() == before.document, qPrintable(QString::number(step)));
                continue;
            }
            Version kept = before;
            kept.isKept = !(wasKey && what < 4);
            joins += kept.isKept ? 0 : 1;
            past.push_back(kept);
            future.clear();
            ahead.clear();
            wasKey = what < 4;
            if (pick(10) == 0) {
                const Version after = now();
                QVERIFY(editor.undo()); // not by the menu, which would end the presses that are joined
                const std::vector<Version> gone = passed();
                QVERIFY2(!gone.empty(), qPrintable(QString::number(step)));
                QVERIFY(editor.redo());
                QVERIFY2(isAt(after), qPrintable(QString::number(step)));
                putBack(gone);
                QTRY_VERIFY(window.session().layout().state().isComplete());
            }
        }
        QVERIFY(joins > 10);
        while (!past.empty()) {
            press(window, "undo");
            QVERIFY(!passed().empty());
        }
        QVERIFY(editor.document() == original);
        QVERIFY(!editor.undoLabel());
    }

    // Taking the picture out pulls the text up: the paragraph under the pointer is another one then.
    void aLargePictureGoesWhereItIsDroppedOnAnotherPage_data() {
        QTest::addColumn<int>("holding"); // the paragraph with the picture
        QTest::addColumn<std::uint32_t>("columns");
        QTest::addColumn<double>("width");
        QTest::addColumn<std::size_t>("target");
        QTest::addColumn<int>("paragraphs");
        QTest::newRow("later page") << 2 << std::uint32_t{1} << 400.0 << std::size_t{1} << 150;
        QTest::newRow("earlier page") << 100 << std::uint32_t{1} << 400.0 << std::size_t{0} << 150;
        QTest::newRow("two columns") << 2 << std::uint32_t{2} << 150.0 << std::size_t{1} << 300;
        QTest::newRow("wider than a column") << 2 << std::uint32_t{2} << 400.0 << std::size_t{1} << 300;
    }
    void aLargePictureGoesWhereItIsDroppedOnAnotherPage() {
        QFETCH(const int, holding);
        QFETCH(const std::uint32_t, columns);
        QFETCH(const double, width);
        QFETCH(const std::size_t, target);
        QFETCH(const int, paragraphs);
        Image large = floating(100, 0);
        large.width = pt(width);
        large.height = pt(250);
        std::vector<Block> list;
        for (int i = 1; i <= paragraphs; ++i) {
            Paragraph made = i == holding ? p({obj(large), r(u"here")}) : p(u"some words of a line");
            made.id = {static_cast<std::uint64_t>(i)};
            list.push_back(block(std::move(made)));
        }
        Document made = withBody(defaultDocument(PageSize::A4), BlockList(list));
        SectionProps section = *made.finalSection;
        section.columnCount = columns;
        made.finalSection = ref(std::move(section));
        for (const double middle : {160.0, 230.0, 310.0, 600.0}) {
            MainWindow window(made, fakeTools());
            QVERIFY(isReady(window));
            QTRY_VERIFY(window.session().layout().state().isComplete());
            window.canvas().setZoom(0.25);
            const QPointF from = areaOf(window, drawn(window)).center();
            const QPointF to =
                window.canvas().pageRect(target).topLeft() + QPointF(300, middle) * scaleOf(window);
            pressOn(window, from);
            moveTo(window, to);
            release(window, to);
            QTRY_VERIFY(window.session().layout().state().isComplete());
            const Drawn now = drawn(window);
            const double x = toPoints(now.picture.rect.x), y = toPoints(now.picture.rect.y);
            QVERIFY2(
                now.page == target && std::abs(x - (300 - width / 2)) < 4 && std::abs(y - (middle - 125)) < 4,
                qPrintable(QString("middle %1: page %2 at %3 %4").arg(middle).arg(now.page).arg(x).arg(y)));
            press(window, "undo");
            QVERIFY(documentOf(window) == made);
        }
    }

    // A picture larger than the view cannot be seen whole: the view must not jump from one end to the other.
    void theViewStaysWithAPictureLargerThanItself() {
        Image large = floating(0, 0, WrapMode::InFront);
        large.width = pt(450);
        large.height = pt(650);
        MainWindow window(withFloat(40, large), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().setZoom(2);
        select(window, {{2}, 0}, {{2}, 1});
        const auto at = [&window] {
            return QPoint(window.canvas().horizontalScrollBar()->value(),
                          window.canvas().verticalScrollBar()->value());
        };
        press(window, Qt::Key_Down);
        const QPoint first = at();
        for (const Qt::Key key : {Qt::Key_Down, Qt::Key_Right, Qt::Key_Up, Qt::Key_Left}) {
            press(window, key);
            QCOMPARE(at(), first);
        }
    }

    void aDropThatCannotBeDoneLeavesThePictureAndSaysSo() {
        const Document made = withFloat(30, floating(100, 50));
        std::vector<Block> list(body(made).begin(), body(made).end());
        std::vector<Block> entries;
        for (std::uint64_t i = 0; i < 90; ++i) {
            Paragraph entry = p(u"Chapter");
            entry.id = {5001 + i};
            entries.push_back(block(std::move(entry)));
        }
        FieldBlock field = contents();
        field.id = {5000};
        field.children = BlockList(entries);
        Paragraph broken = p(u"");
        broken.id = {900};
        list.push_back(block(field));
        MainWindow window(withBody(made, BlockList(list)), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        window.canvas().setZoom(0.25);
        const Document before = documentOf(window);
        const QPointF from = areaOf(window, drawn(window)).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(200, 300) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        QVERIFY(documentOf(window) == before);
        QVERIFY(window.statusBar()->currentMessage().contains("cannot"));
    }

    // Without the picture all text fits on the first page: there is nothing on the second to hold it.
    void aDropOnAPageThatIsThereOnlyForThePictureSaysSo() {
        Image large = floating(100, 0);
        large.width = pt(400);
        large.height = pt(250);
        const Document made = withFloat(40, large);
        MainWindow window(made, fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(window.session().layout().state().isComplete());
        QCOMPARE(window.session().layout().state().pages.size(), std::size_t{2});
        window.canvas().setZoom(0.25);
        const QPointF from = areaOf(window, drawn(window)).center();
        const QPointF to = window.canvas().pageRect(1).topLeft() + QPointF(300, 400) * scaleOf(window);
        pressOn(window, from);
        moveTo(window, to);
        release(window, to);
        QVERIFY(documentOf(window) == made);
        QVERIFY(window.statusBar()->currentMessage().contains("cannot"));
    }

    void aKeyThatCannotMoveThePictureSaysSo() {
        MainWindow window(withFloat(10, floating(0, 50, WrapMode::InFront)), fakeTools());
        QVERIFY(isReady(window));
        selectByClick(window);
        for (int i = 0; i < 20; ++i)
            press(window, Qt::Key_Left, Qt::ShiftModifier);
        QCOMPARE(drawn(window).picture.rect.x, Emu{0});
        const Document before = documentOf(window);
        press(window, Qt::Key_Left);
        QVERIFY(documentOf(window) == before);
        QVERIFY(window.statusBar()->currentMessage().contains("cannot"));
    }

    // The third paragraph's picture reaches up over the second one, whose place moves with its own picture:
    // offsets from where that paragraph begins now would miss (review finding 3 of the layout).
    void aPictureGoesWhereItIsPutAlsoWhenItsParagraphMoves() {
        const auto words = [](char16_t letter, int count) {
            std::u16string result;
            for (int i = 0; i < count; ++i)
                result += std::u16string(4, letter) + u' ';
            return result;
        };
        const auto sized = [](double width, double height, double x, double y) {
            Image result = floating(x, y);
            result.width = pt(width);
            result.height = pt(height);
            return result;
        };
        std::vector<Block> list{block(p(words(u'a', 36))),
                                block(p({obj(sized(60, 15, 200, 0)), r(words(u'b', 24))})),
                                block(p({obj(sized(100, 20, 0, -60)), r(words(u'c', 24))}))};
        for (std::size_t i = 0; i < list.size(); ++i)
            std::get<Ref<Paragraph>>(list[i]) = ref([&] {
                Paragraph made = *std::get<Ref<Paragraph>>(list[i]);
                made.id = {i + 1};
                return made;
            }());
        SectionProps small;
        small.pageWidth = pt(340);
        small.pageHeight = pt(200);
        small.marginLeft = small.marginRight = pt(20);
        small.marginTop = small.marginBottom = pt(30);
        small.marginHeader = small.marginFooter = pt(5);
        Document made = withBody(doc(p()), BlockList(list));
        made.finalSection = ref(std::move(small));
        const Point asked{pt(20), pt(30)};
        for (const bool isByKeys : {false, true}) {
            MainWindow window(made, fakeTools());
            QVERIFY(isReady(window));
            const auto moved = [&window] {
                for (const PlacedImage& each : placedImages(*window.session().layout().state().pages.front()))
                    if (each.at && each.at->block == BlockId{2})
                        return Drawn{0, each};
                qFatal("no picture");
                return Drawn{}; // MSVC does not see that qFatal() ends the program
            };
            const Rect old = moved().picture.rect;
            const QPointF from = areaOf(window, moved()).center();
            const QPointF by(toPoints(asked.x - old.x), toPoints(asked.y - old.y));
            if (isByKeys) { // ten points down, or what a press asks for
                pressOn(window, from);
                release(window, from);
                press(window, Qt::Key_Down, Qt::ShiftModifier);
                QCOMPARE(moved().picture.rect.y, old.y + pt(10));
                QCOMPARE(moved().picture.rect.x, old.x);
            } else {
                pressOn(window, from);
                moveTo(window, from + by * scaleOf(window));
                release(window, from + by * scaleOf(window));
                const Rect now = moved().picture.rect;
                QVERIFY2(isNear(now.x, asked.x) && isNear(now.y, asked.y),
                         qPrintable(QString("%1 %2").arg(toPoints(now.x)).arg(toPoints(now.y))));
            }
            press(window, "undo");
            QVERIFY(documentOf(window) == made); // one step, however it was tried out
        }
    }

    // Ctrl, Command on macOS, means the picture also where letters are over it, to select and to drag it.
    void aPictureBehindTheTextIsReachedWithAModifier() {
        MainWindow window(withFloat(10, floating(0, 0, WrapMode::Behind)), fakeTools());
        QVERIFY(isReady(window));
        const Rect old = drawn(window).picture.rect;
        const QPoint onLetters = pointAt(window, at(2, 3));
        QVERIFY(areaOf(window, drawn(window)).contains(onLetters));
        QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, Qt::NoModifier, onLetters);
        QVERIFY(!isPictureSelected(window));
        const QPointF to = onLetters + QPointF(50, 30) * scaleOf(window);
        const auto held = [&window](QEvent::Type type, QPointF place) {
            const bool isMove = type == QEvent::MouseMove, isRelease = type == QEvent::MouseButtonRelease;
            QMouseEvent event(type, place, window.canvas().viewport()->mapToGlobal(place),
                              isMove ? Qt::NoButton : Qt::LeftButton,
                              isRelease ? Qt::NoButton : Qt::LeftButton, Qt::ControlModifier);
            event.setTimestamp(90000);
            QCoreApplication::sendEvent(window.canvas().viewport(), &event);
        };
        held(QEvent::MouseButtonPress, onLetters);
        QVERIFY(isPictureSelected(window));
        held(QEvent::MouseMove, to);
        held(QEvent::MouseButtonRelease, to);
        QVERIFY(isNear(drawn(window).picture.rect.x, old.x + pt(50)));
        QVERIFY(isNear(drawn(window).picture.rect.y, old.y + pt(30)));
    }

    // Where a letter is over it, a click means the text: the keys reach it, and leave it again.
    void aPictureBehindTheTextIsReachedByTheKeys() {
        MainWindow window(withFloat(10, floating(0, 0, WrapMode::Behind)), fakeTools());
        QVERIFY(isReady(window));
        const BlockId block = paragraph(window, 1)->id;
        QVERIFY(window.canvas().run([block](const EditContext&) {
            Transaction result;
            result.selectionAfter = Selection{{block, 0}, {block, 0}};
            return result;
        }));
        press(window, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(isPictureSelected(window));
        const Rect old = drawn(window).picture.rect;
        press(window, Qt::Key_Right); // Shift would go on selecting
        QCOMPARE(drawn(window).picture.rect.x, old.x + pt(1));
        press(window, Qt::Key_Right, Qt::ShiftModifier); // and after a move it moves too
        QCOMPARE(drawn(window).picture.rect.x, old.x + pt(11));

        // The menu of the key opens at the picture, not at its place in the text.
        for (int i = 0; i < 4; ++i)
            press(window, Qt::Key_Down, Qt::ShiftModifier);
        const QRectF area = areaOf(window, drawn(window));
        QVERIFY(area.bottom() < window.canvas().viewport()->height()); // in sight also in a scaled window
        QContextMenuEvent event(QContextMenuEvent::Keyboard, {0, 0}, {0, 0});
        QCoreApplication::sendEvent(window.canvas().viewport(), &event);
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        QVERIFY(menu);
        const QPoint at = window.canvas().viewport()->mapFromGlobal(menu->pos());
        menu->close();
        QVERIFY2(std::abs(at.y() - area.bottom()) <= 3,
                 qPrintable(QString("%1 %2").arg(at.y()).arg(area.bottom())));

        press(window, Qt::Key_Escape);
        QCOMPARE(selection(window), (Selection{{block, 1}, {block, 1}}));
    }
};

QTEST_MAIN(MovesTest)
#include "moves_test.moc"
