#include "app/find_bar.h"
#include "app/header_bar.h"
#include "app/page_setup_dialog.h"
#include "core/commands/fields.h"
#include "platform/placed_images.h"
#include "ui/controls.h"

#include <QLabel>
#include <QLocale>
#include <QScrollBar>
#include <QSignalSpy>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// Pages of 200 by 150 points with a body of 180 by 110 at (10, 20), which holds 11 lines.
SectionProps paper() {
    SectionProps props;
    props.pageWidth = pt(200);
    props.pageHeight = pt(150);
    props.marginLeft = props.marginRight = pt(10);
    props.marginTop = props.marginBottom = pt(20);
    props.marginHeader = props.marginFooter = pt(5);
    return props;
}
constexpr StoryId headerId{500};

// This many pages of lines, whose IDs count from 1. In two sections if `lastOfFirst` is a line.
Document lines(std::size_t pages, SectionProps props = paper(), std::size_t lastOfFirst = 0) {
    std::vector<Block> list;
    for (std::size_t i = 1; i <= 11 * pages; ++i) {
        Paragraph each = p(u"line");
        each.id = {i};
        if (i == lastOfFirst) {
            each.mark.sectionBreak = ref(props);
            props.headerDefault = std::nullopt; // linked
        }
        list.emplace_back(ref(std::move(each)));
    }
    Document document = withBody(doc(p()), BlockList(list));
    document.finalSection = ref(props);
    return document;
}
Document withHeader(Document document, Paragraph text) {
    text.id = {900};
    return withStory(std::move(document), Story{headerId, StoryKind::Header, blocks(std::move(text)), {}});
}
SectionProps headed() {
    SectionProps props = paper();
    props.headerDefault = headerId;
    return props;
}

QPointF onPage(MainWindow& window, std::size_t page, double x, double y) { // in points
    return window.canvas().pageRect(page).topLeft() + QPointF(x, y) * window.canvas().zoom() * 96 / 72;
}
void clickOn(MainWindow& window, QPointF place) {
    QTest::qWait(1);
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, {}, place.toPoint());
}
void doubleClickOn(MainWindow& window, QPointF place) {
    send(window, QEvent::MouseButtonDblClick, place, 100'000);
    send(window, QEvent::MouseButtonRelease, place, 100'050);
}
const PageLayout& layoutOf(MainWindow& window, std::size_t page) {
    window.session().layout().ensurePage(page);
    return *window.session().layout().state().pages[page];
}
// The text of the story on a page; "-" if it has none.
QString shownOn(MainWindow& window, std::size_t page, RegionKind kind = RegionKind::Header) {
    const PageLayout& layout = layoutOf(window, page);
    const StoryId id = kind == RegionKind::Header ? layout.header.story : layout.footer.story;
    const Ref<Story> story = window.session().editor().document().stories->find(id);
    if (!story)
        return "-";
    QStringList result;
    for (const Leaf& leaf : Leaves(*story, window.session().editor().document().finalSection).all)
        if (leaf.paragraph)
            result += QString::fromStdU16String((*leaf.paragraph)->text);
    return result.join('|');
}
bool isEnabled(MainWindow& window, const char* id) { return actionOf(window, id)->isEnabled(); }
// 60 by 20 points, of bytes that no decoder reads: then its place is grey.
Image photo() {
    Image result;
    result.blob = Blob(std::vector<std::byte>(8));
    result.width = pt(60);
    result.height = pt(20);
    return result;
}
bool isEditing(MainWindow& window) { return window.canvas().edited().has_value(); }
// On which a header or footer is edited; no page at all if none is.
std::size_t pageOf(MainWindow& window) {
    return window.canvas().edited().value_or(EditedPart{1000, {}}).page;
}
QString partOf(MainWindow& window) { return window.canvas().editedName(); }

} // namespace

class HeadersTest : public WindowTest {
    Q_OBJECT

private slots:
    // ---- In and out ----

    void aDoubleClickAboveTheTextStartsAHeader() {
        MainWindow window(lines(3), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(3, 2));
        clickOn(window, onPage(window, 0, 50, 8)); // one click is for the text
        QVERIFY(!isEditing(window));
        click(window, at(3, 2));
        doubleClickOn(window, onPage(window, 0, 50, 8));
        QVERIFY(isEditing(window));
        QCOMPARE(partOf(window), QString("Header, section 1"));
        type(window, "Report");
        QCOMPARE(shownOn(window, 0), QString("Report"));
        QCOMPARE(shownOn(window, 2), QString("Report"));
        press(window, Qt::Key_Escape);
        QVERIFY(!isEditing(window));
        QCOMPARE(head(window), at(3, 2));
        press(window, "undo"); // shows what it changes
        QVERIFY(isEditing(window));
        QCOMPARE(shownOn(window, 0), QString(""));
        press(window, "undo"); // the header is gone, and so the caret is in the text
        QCOMPARE(shownOn(window, 0), QString("-"));
        QVERIFY(!isEditing(window));
        QCOMPARE(head(window), at(3, 2));
        press(window, "redo");
        QVERIFY(isEditing(window));
        QVERIFY(!window.canvas().inputMethodQuery(Qt::ImCursorRectangle).toRect().isEmpty());
    }

    void aDoubleClickBelowTheTextStartsAFooter() {
        MainWindow window(lines(2), fakeTools());
        QVERIFY(isReady(window));
        doubleClickOn(window, onPage(window, 1, 50, 140));
        QCOMPARE(partOf(window), QString("Footer, section 1"));
        QCOMPARE(pageOf(window), std::size_t{1});
        type(window, "end");
        QCOMPARE(shownOn(window, 0, RegionKind::Footer), QString("end"));
        QCOMPARE(pageOf(window), std::size_t{1});        // not the first one that has it
        doubleClickOn(window, onPage(window, 1, 50, 8)); // from there to the header
        QCOMPARE(partOf(window), QString("Header, section 1"));
        doubleClickOn(window, onPage(window, 1, 50, 60));
        QVERIFY(!isEditing(window));
    }

    void aDoubleClickGoesToThePlaceInTheHeader() {
        MainWindow window(withHeader(lines(2, headed()), p(u"abcdef")), fakeTools());
        QVERIFY(isReady(window));
        doubleClickOn(window, onPage(window, 0, 199, 10));
        QCOMPARE(head(window), (Position{{900}, 6}));
        clickOn(window, onPage(window, 0, 11, 10));
        QCOMPARE(head(window), (Position{{900}, 0}));
        clickOn(window, onPage(window, 1, 199, 10)); // the same on another page
        QCOMPARE(head(window), (Position{{900}, 6}));
        QCOMPARE(pageOf(window), std::size_t{1});
        clickOn(window, onPage(window, 1, 50, 60)); // one click does not leave
        QVERIFY(isEditing(window));
        QCOMPARE(head(window), (Position{{900}, 6}));
    }

    void theEntriesGoToTheHeaderAndTheFooter() {
        MainWindow window(lines(2), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(!isEnabled(window, "leaveHeader"));
        QVERIFY(!isEnabled(window, "sameAsBefore"));
        QVERIFY(!isEnabled(window, "differentFirstPage"));
        click(window, at(15, 1));
        press(window, "editHeader");
        QCOMPARE(pageOf(window), std::size_t{1}); // that of the caret
        QVERIFY(!isEnabled(window, "editHeader"));
        QVERIFY(!isEnabled(window, "pageBreak"));
        QVERIFY(!isEnabled(window, "sectionBreak"));
        press(window, "editFooter");
        QCOMPARE(partOf(window), QString("Footer, section 1"));
        QCOMPARE(window.canvas().accessibleDescription(), QString("Footer, section 1"));
        press(window, "leaveHeader");
        QVERIFY(!isEditing(window));
        QCOMPARE(window.canvas().accessibleDescription(), QString());
        QCOMPARE(head(window), at(15, 1));
    }

    void theBarIsThereWhileAHeaderIsEdited() {
        MainWindow window(lines(1), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(window.headerBar().isHidden());
        press(window, "editHeader");
        QVERIFY(window.headerBar().isVisible());
        QCOMPARE(window.headerBar().findChild<QLabel*>("part")->text(), QString("Header, section 1"));
        for (const char* id : {"editHeader", "editFooter", "leaveHeader", "differentFirstPage",
                               "differentEvenPages", "sameAsBefore", "pageNumber", "pageCount"}) {
            const QWidget* button = window.headerBar().widgetForAction(actionOf(window, id));
            QVERIFY2(button && button->isVisible(), id);
        }
        for (QToolButton* each : window.headerBar().findChildren<QToolButton*>())
            if (each->defaultAction()) {
                QVERIFY(!each->accessibleName().isEmpty() || !each->text().isEmpty());
                QCOMPARE(each->focusPolicy(), Qt::TabFocus);
            }
        press(window, Qt::Key_Escape);
        QVERIFY(window.headerBar().isHidden());
    }

    void aPageWithoutRoomSaysSo() {
        SectionProps low = paper();
        low.pageHeight = pt(30);
        low.marginTop = low.marginBottom = pt(2);
        low.marginHeader = pt(29);
        MainWindow window(lines(1, low), fakeTools());
        QVERIFY(isReady(window));
        const Document before = window.session().editor().document();
        QSignalSpy said(&window.canvas(), &PageCanvas::message);
        press(window, "editHeader");
        QVERIFY(!isEditing(window));
        QVERIFY(window.session().editor().document() == before);
        QVERIFY(!window.session().editor().undoLabel());
        QCOMPARE(said.last().front().toString(), QString("This page has no room for a header."));
    }

    void aHeaderThatIsRefusedLeavesTheHistoryAlone() {
        SectionProps low = paper();
        low.pageHeight = pt(30);
        low.marginTop = low.marginBottom = pt(2);
        low.marginHeader = pt(29);
        MainWindow window(lines(1, low), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 0));
        type(window, "x");
        press(window, "undo");
        const QString said = actionOf(window, "redo")->text();
        press(window, "editHeader");
        QVERIFY(!isEditing(window));
        QCOMPARE(actionOf(window, "redo")->text(), said);
        press(window, "redo");
        QCOMPARE(paragraph(window, 0)->text, std::u16string(u"xline"));
    }

    void aCaretInTheHiddenEndOfAHeaderIsTold() {
        MainWindow window(withHeader(lines(1, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        QString said;
        QObject::connect(&window.canvas(), &PageCanvas::message, &window,
                         [&said](const QString& text) { said = text; });
        press(window, "editHeader");
        for (int i = 0; i < 3; ++i)
            press(window, Qt::Key_Return);
        QCOMPARE(said, QString());
        for (int i = 0; i < 12; ++i)
            press(window, Qt::Key_Return);
        type(window, "x");
        QCOMPARE(said, QString("The page has no room for all of this header. The end of it is not shown."));
        QVERIFY(press(window, QKeySequence::MoveToStartOfDocument)); // which shows
        QCOMPARE(said, QString());
    }

    // ---- What else happens meanwhile ----

    void theWayBackMovesWithTheText() {
        MainWindow window(withHeader(lines(1, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(3, 2));
        press(window, "editHeader");
        window.canvas().run([](const EditContext& now) -> Result<Transaction> {
            Transaction made = insertText({now.document,
                                           {at(3, 0), at(3, 0)},
                                           now.tracking,
                                           now.author,
                                           now.clock,
                                           now.ids,
                                           now.typingProps,
                                           now.wallClock},
                                          u"new ");
            made.selectionAfter = now.selection;
            return made;
        });
        QVERIFY(isEditing(window));
        press(window, Qt::Key_Escape);
        QCOMPARE(head(window), at(3, 6));
    }

    void aChangeEndsADrag() {
        MainWindow window(lines(1), fakeTools());
        QVERIFY(isReady(window));
        const auto send = [&window](QEvent::Type type, QPointF place) {
            QWidget& view = *window.canvas().viewport();
            QMouseEvent event(type, place, view.mapToGlobal(place),
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, Qt::LeftButton, {});
            QCoreApplication::sendEvent(&view, &event);
        };
        send(QEvent::MouseButtonPress, onPage(window, 0, 11, 25));
        send(QEvent::MouseMove, onPage(window, 0, 25, 25));
        QVERIFY(selection(window).anchor != selection(window).head);
        window.canvas().run([](const EditContext& now) { return insertText(now, u"x"); });
        const Selection now = selection(window);
        send(QEvent::MouseMove, onPage(window, 0, 25, 45));
        QCOMPARE(selection(window), now);
    }

    void whatIsComposedStaysInTheHeaderThatIsLeft() {
        MainWindow window(withHeader(lines(1, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        QInputMethodEvent composing("ka", {});
        QCoreApplication::sendEvent(&window.canvas(), &composing);
        window.canvas().leaveHeader();
        QVERIFY(!window.canvas().isComposing());
        QCOMPARE(shownOn(window, 0), QString("kaab"));
        QCOMPARE(paragraph(window, 0)->text, std::u16string(u"line"));
    }

    // ---- Moving and selecting there ----

    void theKeysStayInTheHeader() {
        MainWindow window(withHeader(lines(2, headed()), p(u"abc def")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        QVERIFY(press(window, QKeySequence::MoveToEndOfLine));
        QCOMPARE(head(window), (Position{{900}, 7}));
        press(window, Qt::Key_Right);
        QCOMPARE(head(window), (Position{{900}, 7}));
        press(window, Qt::Key_Return);
        type(window, "x");
        press(window, "selectAll");
        QCOMPARE(selection(window).anchor, (Position{{900}, 0}));
        QCOMPARE(selection(window).head.offset, 1U);
        press(window, Qt::Key_Right);
        QCOMPARE(head(window).offset, 1U);
        QVERIFY(press(window, QKeySequence::SelectPreviousLine)); // backwards over two paragraphs
        press(window, Qt::Key_Left);
        QCOMPARE(head(window).block, BlockId{900});
        press(window, Qt::Key_PageDown);
        QVERIFY(isEditing(window));
        press(window, "selectAll");
        press(window, "bold");
        press(window, "alignCenter");
        press(window, Qt::Key_Delete);
        QCOMPARE(shownOn(window, 1), QString(""));
        QCOMPARE(paragraph(window, 0)->text, std::u16string(u"line"));
    }

    void draggingStaysInTheHeader() {
        MainWindow window(withHeader(lines(2, headed()), p(u"abc def")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        const QPointF from = onPage(window, 0, 11, 10), to = onPage(window, 0, 190, 70);
        send(window, QEvent::MouseButtonPress, from, 1000);
        QWidget& view = *window.canvas().viewport();
        QMouseEvent move(QEvent::MouseMove, to, view.mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(&view, &move);
        send(window, QEvent::MouseButtonRelease, to, 1100);
        QCOMPARE(selection(window), (Selection{{{900}, 0}, {{900}, 7}}));
    }

    void aHeaderThatGrowsKeepsThePageInItsPlace() {
        MainWindow window(withHeader(lines(4, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().verticalScrollBar()->setValue(150);
        doubleClickOn(window, onPage(window, 1, 50, 8));
        const std::size_t page = pageOf(window);
        QCOMPARE(page, std::size_t{1});
        const QRectF place = window.canvas().pageRect(page);
        for (int i = 0; i < 4; ++i)
            press(window, Qt::Key_Return);
        QCOMPARE(pageOf(window), page);
        QCOMPARE(window.canvas().pageRect(page), place);
        QVERIFY(layoutOf(window, 1).body.rect.y > pt(20));
    }

    void anInputMethodWritesInAHeader() {
        MainWindow window(withHeader(lines(2, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        QInputMethodEvent composing("ka", {});
        QCoreApplication::sendEvent(&window.canvas(), &composing);
        QVERIFY(window.canvas().isComposing());
        QCOMPARE(window.canvas().inputMethodQuery(Qt::ImSurroundingText).toString(), QString("ab"));
        QInputMethodEvent done;
        done.setCommitString("k");
        QCoreApplication::sendEvent(&window.canvas(), &done);
        QCOMPARE(shownOn(window, 0), QString("kab"));
        QVERIFY(isEditing(window));
    }

    // ---- Which header ----

    void aDifferentFirstPageIsOneStep() {
        MainWindow window(withHeader(lines(3, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        const Document before = window.session().editor().document();
        press(window, "differentFirstPage");
        QCOMPARE(partOf(window), QString("First page header, section 1"));
        QVERIFY(actionOf(window, "differentFirstPage")->isChecked());
        type(window, "one");
        QCOMPARE(shownOn(window, 0), QString("one"));
        QCOMPARE(shownOn(window, 1), QString("ab"));
        press(window, "undo");
        press(window, "undo");
        QVERIFY(window.session().editor().document() == before);
        QCOMPARE(partOf(window), QString("Header, section 1"));
        press(window, "redo");
        press(window, "redo");
        press(window, "differentFirstPage"); // off: to the one that the page shows now
        QCOMPARE(head(window).block, BlockId{900});
        QCOMPARE(partOf(window), QString("Header, section 1"));
        press(window, "differentFirstPage"); // it was only put away
        QCOMPARE(shownOn(window, 0), QString("one"));
    }

    void evenPagesHaveTheirOwn() {
        MainWindow window(withHeader(lines(3, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().verticalScrollBar()->setValue(150);
        doubleClickOn(window, onPage(window, 1, 50, 8));
        press(window, "differentEvenPages");
        QCOMPARE(partOf(window), QString("Even page header, section 1"));
        type(window, "even");
        QCOMPARE(shownOn(window, 0), QString("ab"));
        QCOMPARE(shownOn(window, 1), QString("even"));
        QCOMPARE(shownOn(window, 2), QString("ab"));
        press(window, "differentEvenPages");
        QCOMPARE(shownOn(window, 1), QString("ab"));
        QVERIFY(isEditing(window));
    }

    void aSectionGetsItsOwnHeader() {
        MainWindow window(withHeader(lines(2, headed(), 11), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        QVERIFY(!isEnabled(window, "sameAsBefore")); // there is none before
        press(window, "leaveHeader");
        click(window, at(15, 0));
        press(window, "editHeader");
        QCOMPARE(partOf(window), QString("Header, section 2"));
        QVERIFY(actionOf(window, "sameAsBefore")->isChecked());
        type(window, "x"); // for both
        QCOMPARE(shownOn(window, 0), QString("xab"));
        press(window, "sameAsBefore");
        QVERIFY(!actionOf(window, "sameAsBefore")->isChecked());
        QCOMPARE(partOf(window), QString("Header, section 2"));
        type(window, "y");
        QCOMPARE(shownOn(window, 0), QString("xab"));
        QCOMPARE(shownOn(window, 1), QString("yxab"));
        press(window, "differentFirstPage"); // of the second one only
        QCOMPARE(partOf(window), QString("First page header, section 2"));
        QCOMPARE(shownOn(window, 0), QString("xab"));
        press(window, "undo");
        press(window, "sameAsBefore");
        QCOMPARE(shownOn(window, 1), QString("xab"));
        QCOMPARE(partOf(window), QString("Header, section 2"));
        QCOMPARE(pageOf(window), std::size_t{1});
    }

    void aSectionThatBeginsInTheMiddleOfAPageHasItsFirstPageThere() {
        Document document = withHeader(lines(2, headed(), 5), p(u"ab"));
        SectionProps second = *document.finalSection;
        second.start = SectionStart::Continuous;
        document.finalSection = ref(second);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        click(window, at(15, 0));
        press(window, "editHeader");
        QCOMPARE(pageOf(window), std::size_t{1});
        QCOMPARE(partOf(window), QString("Header, section 2"));
        press(window, "differentFirstPage"); // so the page behind it is not the first one
        QCOMPARE(partOf(window), QString("Header, section 2"));
        QCOMPARE(shownOn(window, 1), QString("ab"));
    }

    void linkedToNothingGoesBackToTheText() {
        SectionProps own = paper();
        Document document = lines(2, own, 11);
        own.headerDefault = headerId;
        document.finalSection = ref(own);
        MainWindow window(withHeader(document, p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(15, 2));
        press(window, "editHeader");
        press(window, "sameAsBefore");
        QCOMPARE(shownOn(window, 1), QString("-"));
        QVERIFY(!isEditing(window));
        QCOMPARE(head(window), at(15, 2));
        press(window, "undo");
        QCOMPARE(shownOn(window, 1), QString("ab"));
        QVERIFY(isEditing(window));
    }

    void aHeaderThatNoPageShowsAnyMoreIsLeft() {
        MainWindow window(withHeader(lines(1, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(3, 2));
        press(window, "editHeader");
        window.canvas().run([](const EditContext& now) -> Result<Transaction> {
            return applySectionProps(now, SectionPropsPatch().set(&SectionProps::differentFirstPage, true),
                                     SectionScope::Document);
        });
        QVERIFY(!isEditing(window));
        QCOMPARE(head(window), at(3, 2));
        type(window, "x");
        QCOMPARE(paragraph(window, 2)->text, std::u16string(u"lixne"));
    }

    // ---- What goes in ----

    void numbersOfPages() {
        MainWindow window(lines(3), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editFooter");
        press(window, "pageNumber");
        type(window, " of ");
        press(window, "pageCount");
        const Ref<Story> story =
            window.session().editor().document().stories->find(layoutOf(window, 0).footer.story);
        QCOMPARE(get<Paragraph>(story->blocks, 0).objects.size(), std::size_t{2});
        const auto shownText = [&window](std::size_t page) {
            for (const PlacedFragment& each : layoutOf(window, page).items)
                if (each.region == RegionKind::Footer)
                    return QString::fromStdU16String(each.fragment->content->text);
            return QString();
        };
        QTRY_COMPARE(shownText(2), QString("3 of 3"));
        QCOMPARE(shownText(0), QString("1 of 3"));
    }

    void aPictureInAHeaderIsSelectedAndResized() {
        MainWindow window(withHeader(lines(2, headed()), p({obj(photo())})), fakeTools());
        QVERIFY(isReady(window));
        const auto areaOf = [&window](std::size_t page) {
            for (const PlacedImage& each : placedImages(layoutOf(window, page)))
                return QRectF(onPage(window, page, toPoints(each.rect.x), toPoints(each.rect.y)),
                              QSizeF(toPoints(each.rect.width), toPoints(each.rect.height)) *
                                  window.canvas().zoom() * 96 / 72);
            return QRectF();
        };
        press(window, "editHeader");
        clickOn(window, areaOf(0).center());
        QCOMPARE(selection(window), (Selection{{{900}, 0}, {{900}, 1}}));
        QVERIFY(isEnabled(window, "image"));
        const double width = areaOf(0).width();
        const QPointF corner = areaOf(0).bottomRight() - QPointF(0, areaOf(0).height() / 2);
        send(window, QEvent::MouseButtonPress, corner, 1000);
        QWidget& view = *window.canvas().viewport();
        const QPointF to = corner - QPointF(10, 0);
        QMouseEvent move(QEvent::MouseMove, to, view.mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(&view, &move);
        send(window, QEvent::MouseButtonRelease, to, 1100);
        QVERIFY(std::abs(areaOf(0).width() - (width - 10)) < 1.5);
        QVERIFY(std::abs(areaOf(1).width() - (width - 10)) < 1.5); // the same story
    }

    void aTableGoesIntoAHeader() {
        MainWindow window(lines(1), fakeTools());
        QVERIFY(isReady(window));
        press(window, "editHeader");
        window.canvas().run([](const EditContext& now) { return insertTable(now, 2, 2); });
        type(window, "a");
        press(window, Qt::Key_Tab);
        type(window, "b");
        QCOMPARE(shownOn(window, 0), QString("a|b|||"));
        press(window, "deleteRows");
        QCOMPARE(shownOn(window, 0), QString("||"));
    }

    void aFoundMatchEntersTheHeader() {
        MainWindow window(withHeader(lines(2, headed()), p(u"cat")), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(window.canvas().selectMatch({{{900}, 0}, {{900}, 3}}));
        QCOMPARE(partOf(window), QString("Header, section 1"));
        QCOMPARE(selection(window), (Selection{{{900}, 0}, {{900}, 3}}));
        press(window, Qt::Key_Escape);
        QCOMPARE(head(window), at(1, 0));
    }

    void whatIsNotEditedIsPaler() {
        MainWindow window(withHeader(lines(1, headed()), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        const auto darkest = [&window](double top, double bottom) {
            const QImage image = shown(window);
            const double pixels = window.canvas().devicePixelRatioF();
            const QPointF from = onPage(window, 0, 15, top) * pixels,
                          to = onPage(window, 0, 60, bottom) * pixels;
            int result = 255;
            for (int y = qRound(from.y()); y < qRound(to.y()); ++y)
                for (int x = qRound(from.x()); x < qRound(to.x()); ++x)
                    result = std::min(result, qGray(image.pixel(x, y)));
            return result;
        };
        const int header = darkest(5, 15), text = darkest(45, 110);
        press(window, "editHeader");
        QVERIFY2(darkest(5, 15) < header - 60, qPrintable(QString::number(header)));
        QVERIFY(darkest(45, 110) > text + 60);
    }

    // ---- Breaks and pages ----

    void breaksByKey() {
        MainWindow window(lines(1), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(3, 2));
        press(window, "pageBreak");
        QCOMPARE(window.session().layout().pages().size(), std::size_t{2});
        press(window, "undo");
        press(window, "sectionBreak");
        QCOMPARE(sectionsOf(window.session().editor().document()).size(), std::size_t{2});
        QCOMPARE(window.session().layout().pages().size(), std::size_t{2});
        press(window, "editHeader");
        QCOMPARE(partOf(window), QString("Header, section 2"));
    }

    void thePageSetupChangesOnlyWhatIsTouched() {
        MainWindow window(lines(2, paper(), 11), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(15, 0));
        QVERIFY(
            inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) { dialog.accept(); }));
        QVERIFY(!window.session().editor().undoLabel());
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Paper").currentText(), QString("Own size"));
            choose(dialog, "Paper", "A4");
            dialog.accept();
        }));
        const auto section = [&window](std::size_t index) {
            return *sectionsOf(window.session().editor().document())[index].props;
        };
        QCOMPARE(section(1).pageWidth, std::optional<Emu>(297 * 36'000)); // it was landscape
        QCOMPARE(section(1).pageHeight, std::optional<Emu>(210 * 36'000));
        QCOMPARE(section(1).landscape, std::optional(true));
        QCOMPARE(section(1).marginTop, std::optional(pt(20)));
        QCOMPARE(section(0).pageWidth, std::optional(pt(200)));
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            QCOMPARE(field<QComboBox>(dialog, "Paper").currentText(), QString("A4"));
            choose(dialog, "Direction of the paper", "Portrait");
            fill(dialog, "Left margin", "1");
            choose(dialog, "Apply to", "Whole document");
            dialog.accept();
        }));
        for (const std::size_t index : {0U, 1U}) {
            // A direction turns each by its own size.
            QCOMPARE(section(index).pageWidth, std::optional<Emu>(index == 0 ? pt(150) : Emu{210} * 36'000));
            QCOMPARE(section(index).landscape, std::optional(false));
            QCOMPARE(section(index).marginLeft, std::optional(static_cast<Emu>(usualUnit().emu)));
        }
        press(window, "undo"); // one step
        QCOMPARE(section(0).pageWidth, std::optional(pt(200)));
        QCOMPARE(section(1).landscape, std::optional(true));
    }

    // Sections of 200 by 150, 100 by 300 and 200 by 150 points.
    static Document sizes() {
        Document document = lines(3, paper(), 11);
        std::vector<Block> list(document.stories->body()->blocks.begin(),
                                document.stories->body()->blocks.end());
        Paragraph second = *std::get<Ref<Paragraph>>(list[21]);
        SectionProps high = paper();
        high.pageWidth = pt(100);
        high.pageHeight = pt(300);
        second.mark.sectionBreak = ref(high);
        list[21] = ref(second);
        return withBody(std::move(document), BlockList(list));
    }
    static std::vector<std::pair<double, double>> sizesIn(MainWindow& window) {
        std::vector<std::pair<double, double>> result;
        for (const SectionEnd& each : sectionsOf(window.session().editor().document()))
            result.emplace_back(toPoints(each.props->pageWidth.value_or(0)),
                                toPoints(each.props->pageHeight.value_or(0)));
        return result;
    }

    void aDirectionTurnsEachSectionByItsOwnSize() {
        MainWindow window(sizes(), fakeTools());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        using Sizes = std::vector<std::pair<double, double>>;
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            choose(dialog, "Direction of the paper", "Portrait");
            dialog.accept();
        }));
        QCOMPARE(sizesIn(window), (Sizes{{150, 200}, {100, 300}, {150, 200}}));
        const std::vector<SectionEnd> sections = sectionsOf(window.session().editor().document());
        QCOMPARE(sections[0].props->landscape, std::optional(false));
        press(window, "undo"); // one step
        QCOMPARE(sizesIn(window), (Sizes{{200, 150}, {100, 300}, {200, 150}}));
        // Also those that the dialog does not begin with.
        click(window, at(1, 0));
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            choose(dialog, "Direction of the paper", "Portrait");
            choose(dialog, "Apply to", "Whole document");
            dialog.accept();
        }));
        QCOMPARE(sizesIn(window), (Sizes{{150, 200}, {100, 300}, {150, 200}}));
    }

    void aWidthAloneChangesOnlyTheWidths() {
        MainWindow window(sizes(), fakeTools());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        const double ten = 10 * usualUnit().emu / fromPoints(1);
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            fill(dialog, "Paper width", "10");
            dialog.accept();
        }));
        const auto now = sizesIn(window);
        for (const auto& [width, height] : now)
            QVERIFY(std::abs(width - ten) < 0.1);
        QCOMPARE(now[0].second, 150.0);
        QCOMPARE(now[1].second, 300.0);
        press(window, "undo");
        QCOMPARE(sizesIn(window)[1].first, 100.0);
    }

    void theArrowKeysChangeTheSizeOfThePaper() {
        MainWindow window(sizes(), fakeTools());
        QVERIFY(isReady(window));
        const auto before = sizesIn(window);
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            for (const char* name : {"Paper width", "Paper height"})
                QTest::keyClick(&field<QLineEdit>(dialog, name), Qt::Key_Up);
            dialog.accept();
        }));
        const auto now = sizesIn(window);
        QVERIFY(now[0].first > before[0].first);
        QVERIFY(now[0].second > before[0].second);
    }

    void aSizeMustLeaveRoomInEachSection() {
        Document document = sizes();
        SectionProps wide = paper(); // the last one: no room when it is turned
        wide.pageWidth = pt(300);
        wide.pageHeight = pt(100);
        wide.marginLeft = wide.marginRight = pt(45);
        document.finalSection = ref(wide);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        press(window, "selectAll");
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            choose(dialog, "Direction of the paper", "Portrait");
            dialog.accept();
            QVERIFY(dialog.isVisible());
            bool isSaid = false;
            for (const QLabel* each : dialog.findChildren<QLabel*>())
                isSaid = isSaid || each->text().contains("leave no room");
            QVERIFY(isSaid);
            dialog.reject();
        }));
        QVERIFY(!window.session().editor().undoLabel());
    }

    void marginsMustLeaveRoom() {
        MainWindow window(text({u"one"}));
        QVERIFY(isReady(window));
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            fill(dialog, "Left margin", QLocale().toString(usualUnit().emu > 500'000 ? 7 : 18));
            dialog.accept();
            QVERIFY(dialog.isVisible());
            bool isSaid = false;
            for (const QLabel* each : dialog.findChildren<QLabel*>())
                isSaid = isSaid || each->text().contains("leave no room");
            QVERIFY(isSaid);
            fill(dialog, "Left margin", "1");
            fill(dialog, "Header from the edge", QLocale().toString(usualUnit().emu > 500'000 ? 6 : 16));
            dialog.accept();
            QVERIFY(dialog.isVisible());
            dialog.reject();
        }));
        QVERIFY(!window.session().editor().undoLabel());
    }

    void thePageSetupKnowsTheSectionOfTheHeader() {
        MainWindow window(withHeader(lines(2, headed(), 11), p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(15, 0));
        press(window, "editHeader");
        QVERIFY(inDialog<PageSetupDialog>(window, "pageSetup", [](PageSetupDialog& dialog) {
            choose(dialog, "Paper", "A5");
            dialog.accept();
        }));
        const std::vector<SectionEnd> sections = sectionsOf(window.session().editor().document());
        QCOMPARE(sections[0].props->pageWidth, std::optional(pt(200)));
        QCOMPARE(sections[1].props->pageHeight, std::optional<Emu>(148 * 36'000));
        QVERIFY(isEditing(window));
    }
};

QTEST_MAIN(HeadersTest)
#include "headers_test.moc"
