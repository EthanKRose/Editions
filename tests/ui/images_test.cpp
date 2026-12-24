#include "platform/placed_images.h"
#include "support/pictures.h"
#include "ui/editing.h"

#include <QApplication>
#include <QClipboard>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QLineEdit>
#include <QMimeData>
#include <QPaintEvent>
#include <QRegion>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

// A body of 400 by 300 points; 1 is the first paragraph.
template <class... Parts> Document paper(Parts... parts) {
    Document result = doc(std::move(parts)...);
    result.finalSection = ref(section(400, 300));
    return result;
}

// With many pixels in a small place.
Image photo(int width = 600, int height = 400) {
    Image result = imageOf(quarters(width, height));
    result.width = pt(60);
    result.height = pt(40);
    return result;
}

std::vector<PlacedImage> imagesOn(MainWindow& window, std::size_t page = 0) {
    return placedImages(*window.session().layout().state().pages.at(page));
}
// In the viewport.
QRectF areaOf(MainWindow& window, const Rect& rect, std::size_t page = 0) {
    const double scale = window.canvas().zoom() * 96 / 72;
    return {window.canvas().pageRect(page).topLeft() + QPointF(toPoints(rect.x), toPoints(rect.y)) * scale,
            QSizeF(toPoints(rect.width), toPoints(rect.height)) * scale};
}
QRectF imageArea(MainWindow& window, std::size_t index = 0, std::size_t page = 0) {
    const std::vector<PlacedImage> all = imagesOn(window, page);
    return index < all.size() ? areaOf(window, all[index].rect, page) : QRectF();
}
QPointF inside(const QRectF& area, double right, double down) {
    return area.topLeft() + QPointF(area.width() * right, area.height() * down);
}
// Whether quarters() are painted there, whatever lies over the middle.
bool showsQuarters(const QImage& view, const QRectF& area) {
    return colorAt(view, inside(area, 0.2, 0.2)) == QColor(Qt::red) &&
           colorAt(view, inside(area, 0.8, 0.2)) == QColor(Qt::green) &&
           colorAt(view, inside(area, 0.2, 0.8)) == QColor(Qt::blue) &&
           colorAt(view, inside(area, 0.8, 0.8)) == QColor(Qt::yellow);
}
bool showsImage(MainWindow& window, std::size_t index = 0, std::size_t page = 0) {
    return showsQuarters(shown(window), imageArea(window, index, page));
}

const Image& imageAt(MainWindow& window, std::size_t paragraph, std::size_t object = 0) {
    return *std::get<Ref<Image>>(de::test::paragraph(window, paragraph)->objects.at(object));
}
std::size_t countOf(MainWindow& window, std::size_t paragraph = 0) {
    return de::test::paragraph(window, paragraph)->objects.size();
}
QString status(MainWindow& window) { return window.statusBar()->currentMessage(); }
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

// Files in a directory that goes with them.
class Files {
public:
    QString add(const char* name, const Bytes& bytes) {
        QString path = directory_.filePath(QString::fromUtf8(name));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) ||
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size())) !=
                static_cast<qint64>(bytes.size()))
            return {};
        return path;
    }
    QString add(const char* name, const QImage& image) { return add(name, bytesOf(image, "png")); }

private:
    QTemporaryDir directory_;
};

QMimeData* filesAsMime(const QStringList& paths) {
    auto* result = new QMimeData;
    QList<QUrl> urls;
    for (const QString& path : paths)
        urls += QUrl::fromLocalFile(path);
    result->setUrls(urls);
    return result;
}

// Drags something over the view. Whether it is welcome there.
bool dragTo(MainWindow& window, const QMimeData& data, QPointF place) {
    QWidget* view = window.canvas().viewport();
    QDragEnterEvent enter(place, Qt::CopyAction, &data, Qt::LeftButton, {});
    QCoreApplication::sendEvent(view, &enter);
    QDragMoveEvent move(place, Qt::CopyAction, &data, Qt::LeftButton, {});
    QCoreApplication::sendEvent(view, &move);
    return enter.isAccepted() && move.isAccepted();
}
void drop(MainWindow& window, const QMimeData& data, QPointF place) {
    QDropEvent event(place, Qt::CopyAction, &data, Qt::LeftButton, {});
    QCoreApplication::sendEvent(window.canvas().viewport(), &event);
}

bool isAbout(Emu a, double points) { return std::abs(toPoints(a) - points) < 0.1; }

class PaintWatcher : public QObject {
public:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Paint)
            painted += static_cast<QPaintEvent*>(event)->region();
        return QObject::eventFilter(watched, event);
    }
    QRegion painted;
};

} // namespace

class ImagesTest : public WindowTest {
    Q_OBJECT

private slots:
    void cleanup() { QGuiApplication::clipboard()->clear(); }

    // ---- On the page ----

    void aPictureIsPaintedWhenItIsReady() {
        MainWindow window(paper(p(), p({obj(imageOf(quarters(60, 40)))}), p()), fakeTools());
        window.show();
        // Nothing takes a result before events are handled.
        QCOMPARE(colorAt(shown(window), inside(imageArea(window), 0.2, 0.2)), QColor(0xE6, 0xE6, 0xE6));
        QTRY_VERIFY(showsImage(window));
    }

    void onlyItsPlaceIsPaintedAgain() {
        MainWindow window(paper(p(), p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus();
        QTRY_VERIFY(showsImage(window));
        window.canvas().setZoom(0.5); // in another size, and at once the old one
        window.canvas().viewport()->repaint();
        QVERIFY(showsImage(window));
        PaintWatcher watcher;
        window.canvas().viewport()->installEventFilter(&watcher);
        QTRY_VERIFY(!watcher.painted.isEmpty());
        const QRectF area = imageArea(window).adjusted(-3, -3, 3, 3);
        QVERIFY(area.contains(watcher.painted.boundingRect().toRectF()));
        QVERIFY(showsImage(window));
    }

    void picturesInCellsAndHeadersAreShown() {
        SectionProps headed = section(400, 300);
        headed.marginTop = pt(50);
        headed.marginHeader = pt(5);
        headed.headerDefault = StoryId{2};
        Document document = doc(table(row(cell(p()), cell(p({obj(imageOf(quarters(60, 40)))})))), p(),
                                story(StoryKind::Header, p({obj(imageOf(quarters(80, 30)))})));
        document.finalSection = ref(headed);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        QCOMPARE(imagesOn(window).size(), std::size_t{2});
        QTRY_VERIFY(showsImage(window, 0) && showsImage(window, 1));
    }

    void editsAndUndoWhileAPictureIsDecoded() {
        MainWindow window(paper(p(u"a"), p({obj(photo())}), p()), fakeTools());
        QVERIFY(window.session().editor().setSelection({at(1, 1), at(1, 1)}).ok());
        window.show();
        window.canvas().viewport()->repaint();
        press(window, Qt::Key_Return); // moves it
        window.canvas().viewport()->repaint();
        press(window, "undo");
        window.canvas().viewport()->repaint();
        press(window, "redo");
        QTRY_VERIFY(showsImage(window));
    }

    void aWindowClosesWhileAPictureIsDecoded() {
        const Document document = paper(p({obj(photo(2000, 1500))}));
        for (int i = 0; i < 5; ++i) {
            MainWindow window(document, fakeTools());
            window.show();
            window.canvas().viewport()->repaint();
        }
    }

    void aDamagedPictureLeavesTheRestAsItWas() {
        MainWindow window(
            paper(p({obj(imageOf(bytesOf("no picture"), 60, 40))}), p({obj(imageOf(quarters(60, 40)))})),
            fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(showsImage(window, 1));
        const auto middle = [&] { return colorAt(shown(window), imageArea(window).center()); };
        QTRY_VERIFY(middle() != QColor(0xE6, 0xE6, 0xE6)); // the sign
        QCOMPARE(colorAt(shown(window), inside(imageArea(window), 0.1, 0.5)), QColor(0xE6, 0xE6, 0xE6));
    }

    void aPictureComesDuringAZoomGesture() {
        MainWindow window(paper(p({obj(photo())})), fakeTools());
        QVERIFY(isReady(window));
        const QPointF place = window.canvas().viewport()->rect().toRectF().center();
        for (const int angle : {120, 120, -120, -120}) { // and back to where it began
            QWheelEvent event(place, window.canvas().viewport()->mapToGlobal(place), {}, {0, angle},
                              Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window.canvas().viewport(), &event);
            QTest::qWait(10);
        }
        QTRY_VERIFY(showsImage(window));
    }

    // ---- Inserting ----

    void aFileIsInsertedAtTheSelection() {
        Files files;
        const QImage picture = quarters(120, 80);
        MainWindow window(paper(p(u"one two")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 3), at(1, 7));
        window.canvas().insertImages({files.add("a.png", picture)});
        QCOMPARE(textOf(window), QString::fromUtf16(u"one\uFFFC"));
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 4)}));
        const Image& image = imageAt(window, 0);
        QCOMPARE(image.pixelWidth, 120U);
        QCOMPARE(image.pixelHeight, 80U);
        QVERIFY(isAbout(image.width, 90) && isAbout(image.height, 60)); // 96 dpi
        QVERIFY(std::ranges::equal(image.blob.bytes(), bytesOf(picture, "png")));
        QCOMPARE(status(window), QString());
        QTRY_VERIFY(showsImage(window));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one two"));
    }

    void aLargePictureIsMadeToFit() {
        Files files;
        ParagraphProps indented;
        indented.indentStart = pt(50);
        indented.indentEnd = pt(30);
        Table grid = table(row(cell(p()), cell(p())));
        grid.grid.assign(2, pt(200));
        grid.props = ref(only(&TableProps::fixedLayout, true));
        MainWindow window(paper(p(), with(indented, p()), grid, p()), fakeTools());
        QVERIFY(isReady(window));
        const auto insertAt = [&](std::size_t index, const QImage& picture) {
            const Position place{paragraph(window, index)->id, 0};
            select(window, place, place);
            window.canvas().insertImages({files.add("a.png", picture)});
            return std::pair(toPoints(imageAt(window, index).width), toPoints(imageAt(window, index).height));
        };
        const auto isSize = [](std::pair<double, double> size, double width, double height) {
            return std::abs(size.first - width) < 0.1 && std::abs(size.second - height) < 0.1;
        };
        QVERIFY(isSize(insertAt(0, quarters(1200, 600)), 400, 200));
        press(window, "undo");
        QVERIFY(isSize(insertAt(0, quarters(100, 2000)), 15, 300)); // as high as the text of a page
        press(window, "undo");
        QVERIFY(isSize(insertAt(0, quarters(1, 1)), 0.75, 0.75)); // never larger
        press(window, "undo");
        QVERIFY(isSize(insertAt(1, quarters(1200, 600)), 320, 160));
        const auto [width, height] = insertAt(2, quarters(1200, 600)); // within the cell
        QVERIFY(width > 150 && width <= 200);
        QVERIFY(std::abs(width - 2 * height) < 0.1);
        QImage fine = quarters(300, 300);
        fine.setDotsPerMeterX(11811); // 300 dpi
        fine.setDotsPerMeterY(11811);
        press(window, "undo");
        QVERIFY(isSize(insertAt(0, fine), 72, 72));
    }

    void severalFilesAreOneStepAndTheOthersAreNamed() {
        Files files;
        const QStringList paths{
            files.add("a.png", quarters(40, 20)), files.add("notes.txt", bytesOf("not a picture")),
            files.add("b.png", quarters(20, 40)),
            files.add("drawing.png", bytesOf("<svg xmlns='http://www.w3.org/2000/svg'/>")),
            files.add("huge.png", claiming(bytesOf(quarters(2, 2), "png"), 100'000, 100'000))};
        MainWindow window(paper(p(u"xy")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(1, 1));
        window.canvas().insertImages(paths);
        QCOMPARE(textOf(window), QString::fromUtf16(u"x\uFFFC\uFFFCy"));
        QCOMPARE(imageAt(window, 0, 0).pixelWidth, 40U);
        QCOMPARE(imageAt(window, 0, 1).pixelWidth, 20U);
        QCOMPARE(head(window), at(1, 3));
        QVERIFY(status(window).startsWith("Not inserted: notes.txt, drawing.png, huge.png."));
        QVERIFY(status(window).contains("PNG, JPEG, GIF, BMP"));
        QVERIFY(status(window).endsWith("The other pictures are in the document."));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("xy"));

        select(window, at(1, 0), at(1, 2));
        window.canvas().insertImages({paths[1]});
        QCOMPARE(textOf(window), QString("xy")); // and not the text without anything in its place
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 2)}));
        QVERIFY(status(window).endsWith("The document is as it was."));
        window.canvas().insertImages(QStringList(20, paths[1]));
        QVERIFY(status(window).contains("and 17 more"));
    }

    void theFileDialogInserts() {
        Files files;
        const QString path = files.add("a.png", quarters(40, 20));
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        bool wasThere = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            wasThere = dialog != nullptr;
            if (!dialog)
                return;
            QVERIFY(dialog->nameFilters().front().contains("*.png"));
            dialog->selectFile(path);
            dialog->findChild<QLineEdit*>()->setText(path);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        press(window, "insertImage");
        QVERIFY(wasThere);
        QCOMPARE(countOf(window), std::size_t{1});
    }

    // ---- The clipboard ----

    void aScreenshotIsPastedAsPng() {
        MainWindow window(paper(p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(1, 1));
        QVERIFY(!isEnabled(window, "paste"));
        QGuiApplication::clipboard()->setImage(quarters(120, 80));
        QVERIFY(isEnabled(window, "paste") && !isEnabled(window, "pastePlain"));
        press(window, "paste");
        QTRY_COMPARE(textOf(window), QString::fromUtf16(u"a\uFFFCb"));
        QCOMPARE(head(window), at(1, 2));
        const Image& image = imageAt(window, 0);
        QCOMPARE(image.pixelWidth, 120U);
        const std::span<const std::byte> bytes = image.blob.bytes();
        QVERIFY(bytes.size() > 8 && bytes[1] == std::byte{'P'} && bytes[2] == std::byte{'N'});
        QTRY_VERIFY(showsImage(window));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("ab"));
    }

    void whatIsTypedMeanwhileStays() {
        MainWindow window(paper(p(u"ab"), p(u"cd")), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        select(window, at(1, 1), at(1, 2));
        press(window, "paste"); // takes the place of the b
        press(window, "paste"); // and goes behind the first one
        type(window, "x");      // so does this, which comes last but is there first
        QCOMPARE(textOf(window), QString("ax|cd"));
        click(window, at(2, 1));
        QTRY_COMPARE(countOf(window), std::size_t{2});
        QCOMPARE(textOf(window), QString::fromUtf16(u"a\uFFFC\uFFFCx|cd"));
        QCOMPARE(selection(window), (Selection{at(2, 1), at(2, 1)})); // the user has gone on
    }

    void twoPicturesKeepTheirOrder() {
        MainWindow window(paper(p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(1, 2));
        QGuiApplication::clipboard()->setImage(quarters(400, 300));
        press(window, "paste");
        QGuiApplication::clipboard()->setImage(quarters(30, 20));
        press(window, "paste");
        QTRY_COMPARE(countOf(window), std::size_t{2});
        QCOMPARE(textOf(window), QString::fromUtf16(u"a\uFFFC\uFFFC"));
        QCOMPARE(imageAt(window, 0, 0).pixelWidth, 400U);
        QCOMPARE(imageAt(window, 0, 1).pixelWidth, 30U);
        QCOMPARE(head(window), at(1, 3));
    }

    void aPasteSurvivesTheLossOfItsPlace() {
        MainWindow window(paper(p(u"ab"), p(u"cd")), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        select(window, at(2, 1), at(2, 1));
        press(window, "paste");
        press(window, "selectAll");
        press(window, Qt::Key_Backspace);
        QTRY_COMPARE(countOf(window), std::size_t{1});
    }

    void aWindowClosesWhileAPictureIsPasted() {
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        press(window, "paste");
    }

    void textOnTheClipboardGoesBeforeAPicture() {
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        auto* both = new QMimeData;
        both->setText("words");
        both->setImageData(quarters(20, 20));
        QGuiApplication::clipboard()->setMimeData(both);
        press(window, "paste");
        QCOMPARE(textOf(window), QString("words"));
    }

    void bytesOfAFormatWeKnowArePastedAsTheyAre() {
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        const Bytes jpeg = bytesOf(quarters(80, 40), "jpeg");
        auto* data = new QMimeData;
        data->setData("image/jpeg", QByteArray(reinterpret_cast<const char*>(jpeg.data()),
                                               static_cast<qsizetype>(jpeg.size())));
        QGuiApplication::clipboard()->setMimeData(data);
        QVERIFY(isEnabled(window, "paste"));
        press(window, "paste");
        QCOMPARE(countOf(window), std::size_t{1});
        QVERIFY(std::ranges::equal(imageAt(window, 0).blob.bytes(), jpeg));

        // Of another format Qt must not see the bytes.
        auto* drawing = new QMimeData;
        drawing->setData("image/svg+xml", "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>");
        QGuiApplication::clipboard()->setMimeData(drawing);
        QVERIFY(!isEnabled(window, "paste"));
        auto* damaged = new QMimeData;
        damaged->setData("image/png", "no picture");
        QGuiApplication::clipboard()->setMimeData(damaged);
        press(window, "paste");
        QCOMPARE(countOf(window), std::size_t{1});
        QVERIFY(status(window).startsWith("Not inserted: the picture on the clipboard."));
    }

    void filesOnTheClipboardAreInserted() {
        Files files;
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setMimeData(filesAsMime({files.add("a.png", quarters(20, 20))}));
        press(window, "paste");
        QCOMPARE(countOf(window), std::size_t{1});
        // A web address is text, as before.
        auto* web = new QMimeData;
        web->setUrls({QUrl("https://example.com/a.png")});
        QGuiApplication::clipboard()->setMimeData(web);
        press(window, "paste");
        QCOMPARE(countOf(window), std::size_t{1});
        QVERIFY(textOf(window).contains("https://example.com/a.png"));
    }

    // ---- Dragging files ----

    void filesAreDroppedWhereTheCaretShows() {
        Files files;
        MainWindow window(paper(p(u"one"), p(u"two")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 2));
        const std::unique_ptr<QMimeData> data(
            filesAsMime({files.add("a.png", quarters(40, 20)), files.add("b.png", quarters(20, 40))}));
        const QPoint place = pointAt(window, at(2, 1));
        QVERIFY(dragTo(window, *data, place));
        const QRectF caret = placeOf(window, {at(2, 1), Affinity::After});
        const auto isCaretThere = [&] {
            return colorAt(shown(window), {std::round(caret.x()) + 0.1, caret.center().y()}) ==
                   QColor(Qt::black);
        };
        QVERIFY(isCaretThere());
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 2)})); // still
        QDragLeaveEvent leave;
        QCoreApplication::sendEvent(window.canvas().viewport(), &leave);
        QVERIFY(!isCaretThere());

        QVERIFY(dragTo(window, *data, place));
        drop(window, *data, place);
        QCOMPARE(textOf(window), QString::fromUtf16(u"one|t\uFFFC\uFFFCwo"));
        QCOMPARE(imageAt(window, 1, 0).pixelWidth, 40U);
        QCOMPARE(selection(window), (Selection{at(2, 3), at(2, 3)}));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one|two"));
    }

    void onlyLocalFilesAreWelcome() {
        MainWindow window(paper(p(u"one")), fakeTools());
        QVERIFY(isReady(window));
        const QPoint place = pointAt(window, at(1, 1));
        QMimeData web, words, share;
        web.setUrls({QUrl("https://example.com/a.png")});
        words.setText("words");
        share.setUrls({QUrl("file://server/share/a.png")}); // on Windows, that would log in there
        for (const QMimeData* each : {&web, &words, &share}) {
            QVERIFY(!dragTo(window, *each, place));
            drop(window, *each, place);
            QCOMPARE(textOf(window), QString("one"));
        }
    }

    void aDropOfNoPictureLeavesTheSelection() {
        Files files;
        MainWindow window(paper(p(u"one")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 2));
        const std::unique_ptr<QMimeData> data(filesAsMime({files.add("a.txt", bytesOf("text"))}));
        const QPoint place = pointAt(window, at(1, 2));
        QVERIFY(dragTo(window, *data, place));
        drop(window, *data, place);
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 2)}));
        QVERIFY(status(window).startsWith("Not inserted: a.txt."));
        QVERIFY(!showsCaret(window));
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    ImagesTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "images_test.moc"
