#include "app/image_dialog.h"
#include "app/new_images.h"
#include "core/commands/text.h"
#include "platform/background_job.h"
#include "platform/placed_images.h"
#include "support/pictures.h"
#include "ui/editing.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QDebug>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QList>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPlainTextEdit>
#include <QRegion>
#include <QScopeGuard>
#include <QScrollBar>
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
#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <system_error>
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

void compose(MainWindow& window, const QString& text) {
    QInputMethodEvent event(text, {});
    QCoreApplication::sendEvent(&window.canvas(), &event);
}

// Pictures are read and packed in the background.
bool isInserted(MainWindow& window) {
    return QTest::qWaitFor([&window] { return !window.canvas().isInserting(); }, 60'000);
}
void insert(MainWindow& window, const QStringList& files) {
    window.canvas().insertImages(files);
    QVERIFY(isInserted(window));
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

bool isPicture(const Selection& selection, Position place) {
    return selection == Selection{place, {place.block, place.offset + 1}};
}
void clickAt(MainWindow& window, QPointF place, Qt::KeyboardModifiers modifiers = {}) {
    QTest::mouseClick(window.canvas().viewport(), Qt::LeftButton, modifiers, place.toPoint());
}
// Presses the button there and moves the pointer by so much, but does not let go.
void pull(MainWindow& window, QPointF from, QPointF by, Qt::KeyboardModifiers modifiers = {}) {
    QWidget* view = window.canvas().viewport();
    const auto send = [&](QEvent::Type type, QPointF place, Qt::MouseButton button) {
        QMouseEvent event(type, place, view->mapToGlobal(place), button, Qt::LeftButton, modifiers);
        QCoreApplication::sendEvent(view, &event);
    };
    send(QEvent::MouseButtonPress, from, Qt::LeftButton);
    send(QEvent::MouseMove, from + by / 2, Qt::NoButton);
    send(QEvent::MouseMove, from + by, Qt::NoButton);
}
void letGo(MainWindow& window, QPointF place) {
    QWidget* view = window.canvas().viewport();
    QMouseEvent event(QEvent::MouseButtonRelease, place, view->mapToGlobal(place), Qt::LeftButton, {}, {});
    QCoreApplication::sendEvent(view, &event);
}
// Pulls at a point of the frame, given by its parts of the width and the height. Returns the new size in
// logical pixels.
QSizeF resize(MainWindow& window, double right, double down, QPointF by,
              Qt::KeyboardModifiers modifiers = {}) {
    const QPointF from = inside(imageArea(window), right, down);
    pull(window, from, by, modifiers);
    letGo(window, from + by);
    return imageArea(window).size();
}
bool isAbout(QSizeF a, double width, double height) {
    return std::abs(a.width() - width) < 1.6 && std::abs(a.height() - height) < 1.6;
}
// Whether something is painted that is none of the colors of quarters().
bool isMarked(const QImage& view, QPointF place) {
    const QColor color = colorAt(view, place);
    return color != QColor(Qt::red) && color != QColor(Qt::green) && color != QColor(Qt::blue) &&
           color != QColor(Qt::yellow) && color != QColor(Qt::white);
}

// Whether all eight handles are where the picture is.
bool isFramed(MainWindow& window) {
    const QImage view = shown(window);
    const QRectF area = imageArea(window);
    return std::ranges::all_of(
        std::initializer_list<std::pair<double, double>>{
            {0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5}},
        [&](const auto& handle) {
            const QPointF place = inside(area, handle.first, handle.second);
            return isMarked(view, place + QPointF(0, 4)) || isMarked(view, place + QPointF(4, 0));
        });
}

// Does something with the dialog that the action opens.
template <class Dialog, class Act> bool inDialog(MainWindow& window, const Act& act) {
    bool wasThere = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = qobject_cast<Dialog*>(QApplication::activeModalWidget());
        wasThere = dialog != nullptr;
        if (dialog)
            act(*dialog);
    });
    press(window, "image");
    // A desktop gives the focus back to the window behind a dialog; the offscreen platform does not.
    window.activateWindow();
    return QTest::qWaitForWindowActive(&window) && wasThere;
}
template <class Widget> Widget& field(QWidget& dialog, const char* name) {
    const QList<Widget*> all = dialog.findChildren<Widget*>();
    const auto found = std::ranges::find(all, QLatin1String(name), &Widget::accessibleName);
    if (found == all.end())
        qFatal("no field %s", name);
    return **found;
}

// How many pixels of the first page have a color of the grey box.
int greyPixels(MainWindow& window) {
    const QImage view = shown(window);
    const double pixels = view.devicePixelRatio();
    const QRectF page = window.canvas().pageRect(0).adjusted(2, 2, -2, -2);
    const QRect area = QRectF(page.topLeft() * pixels, page.size() * pixels).toRect() & view.rect();
    int result = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x) {
            const QRgb color = view.pixel(x, y);
            result += color == qRgb(0xE6, 0xE6, 0xE6) || color == qRgb(0xA0, 0xA0, 0xA0) ? 1 : 0;
        }
    return result;
}

// Names a PNG but gives no bytes, and beside it something that Qt would decode.
class PromisedPng : public QMimeData {
public:
    explicit PromisedPng(int* asked) : asked_(asked) {}
    QStringList formats() const override { return {"image/png", "image/tiff", "application/x-qt-image"}; }
    bool hasFormat(const QString& format) const override { return formats().contains(format); }

protected:
    QVariant retrieveData(const QString& format, QMetaType /*type*/) const override {
        if (format != "application/x-qt-image")
            return QByteArray();
        ++*asked_;
        return quarters(9, 9);
    }

private:
    int* asked_;
};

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

    // The place of a picture can have a pixel more when it moves. The one that is there stands in for it.
    void aPictureThatMovesIsNeverGrey() {
        Image odd = photo();
        odd.width = pt(60.3);
        odd.height = pt(40.3);
        MainWindow window(paper(p({r(u" "), obj(odd)})), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(showsImage(window));
        QCOMPARE(greyPixels(window), 0);
        for (int i = 0; i < 8; ++i) {
            type(window, " "); // letters have grey pixels too
            QVERIFY(showsImage(window));
            QCOMPARE(greyPixels(window), 0);
        }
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
        QTRY_VERIFY(showsImage(window, 0));
        press(window, "editHeader"); // until then it is paler
        QTRY_VERIFY(showsImage(window, 1));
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

    // Many end exactly between two pixels, where it is easy to round to different sides.
    void noGreyLineStaysBesidePictures() {
        std::vector<Block> list;
        for (int i = 0; i < 12; ++i) {
            std::vector<Piece> pieces;
            for (int j = 0; j < 10; ++j) {
                Image image = photo(120 + i, 80 + j); // each another one
                image.width = pt(20 + (7 * i + 3 * j) % 40 / 4.0);
                image.height = pt(12 + (5 * i + j) % 32 / 4.0);
                pieces.push_back(obj(image));
            }
            Paragraph line = p(pieces);
            line.id = {static_cast<std::uint64_t>(i) + 1};
            list.push_back(block(std::move(line)));
        }
        Document document = withBody(pages(p()), BlockList(list));
        document.finalSection = ref(section(400, 300));
        for (const double zoom : {1.0, 1.1, 1.25}) {
            MainWindow window(document, fakeTools()); // new, or a picture for another zoom is there at once
            window.resize(900, 1000);
            window.canvas().setZoom(zoom);
            QVERIFY(isReady(window));
            const auto areShown = [&] {
                const QImage view = shown(window);
                return std::ranges::all_of(imagesOn(window), [&](const PlacedImage& each) {
                    return colorAt(view, inside(areaOf(window, each.rect), 0.2, 0.2)) == QColor(Qt::red);
                });
            };
            QTRY_VERIFY(areShown());
            QCOMPARE(greyPixels(window), 0);
        }
    }

    // Each is decoded with 60 MB, as only a part of it shows, and 256 MB is the limit.
    void moreThanFitsInMemoryIsShownAndThenThereIsRest() {
        const auto large = [](int gray, double width) {
            QImage picture(4000, 3750, QImage::Format_Grayscale8);
            picture.fill(static_cast<uint>(gray));
            Image result = imageOf(bytesOf(picture, "png"), 30, 30);
            result.width = pt(width);
            result.height = pt(30.3);
            result.pixelWidth = 4000;
            result.pixelHeight = 3750;
            result.crop = {49'500, 49'500, 49'500, 49'500};
            return result;
        };
        const auto grayOf = [](std::size_t number) { return static_cast<int>(18 * number + 20); };
        const auto lineOf = [&](std::size_t first, std::size_t last) {
            std::vector<Piece> pieces;
            for (std::size_t i = first; i < last; ++i)
                pieces.push_back(obj(large(grayOf(i), 29.8 + 0.23 * static_cast<double>(i))));
            // With no room between the lines.
            return with(only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(30.3)}),
                        p(pieces));
        };
        // Four fit. When the last ones come, those above them are gone.
        MainWindow window(paper(lineOf(0, 5), lineOf(5, 10)), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().clearFocus(); // no caret that blinks
        const auto areShown = [&] {
            const QImage view = shown(window);
            for (std::size_t i = 0; i < 10; ++i)
                if (std::abs(qGray(colorAt(view, imageArea(window, i).center()).rgb()) - grayOf(i)) > 2)
                    return false;
            return true;
        };
        QTRY_VERIFY_WITH_TIMEOUT(areShown(), 30'000);
        // areShown() paints for itself, and so can see the last picture before the window has painted it.
        window.canvas().viewport()->repaint();
        PaintWatcher watcher;
        window.canvas().viewport()->installEventFilter(&watcher);
        QTest::qWait(500);
        QString painted;
        QDebug(&painted) << watcher.painted << "and the last picture is at" << imageArea(window, 9);
        QVERIFY2(watcher.painted.isEmpty(), qPrintable(painted));
        QVERIFY(areShown());
        // To the edges: a neighbor that had to go must not leave a grey line where it was touched.
        QCOMPARE(greyPixels(window), 0);
    }

    // ---- Inserting ----

    void aFileIsInsertedAtTheSelection() {
        Files files;
        const QImage picture = quarters(120, 80);
        MainWindow window(paper(p(u"one two")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 3), at(1, 7));
        insert(window, {files.add("a.png", picture)});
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
            insert(window, {files.add("a.png", picture)});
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
        insert(window, paths);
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
        insert(window, {paths[1]});
        QCOMPARE(textOf(window), QString("xy")); // and not the text without anything in its place
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 2)}));
        QVERIFY(status(window).endsWith("The document is as it was."));
        insert(window, QStringList(20, paths[1]));
        QVERIFY(status(window).contains("and 17 more"));
        insert(window, QStringList(4, files.add("50%2.txt", bytesOf("text"))));
        QVERIFY(status(window).contains("50%2.txt, 50%2.txt, 50%2.txt and 1 more"));
    }

    void oneInsertionHasALimit() {
        QCOMPARE(mostInsertedBytes, std::size_t{1'073'741'824}); // SPEC 10
        Files files;
        const Bytes small = bytesOf(quarters(20, 20), "png"), large = bytesOf(quarters(300, 200), "bmp");
        const std::size_t most = small.size() * 2;
        QVERIFY(large.size() > most);
        const QStringList paths{files.add("a.png", small), files.add("large.bmp", large),
                                files.add("b.png", small), files.add("c.png", small)};
        const NewImages all = readImages(paths, true, {});
        QCOMPARE(all.images.size(), std::size_t{4});
        const NewImages some = readImages(paths, true, {}, most);
        QCOMPARE(some.images.size(), std::size_t{2}); // exactly what there is room for
        QCOMPARE(some.refused, (QStringList{"large.bmp", "c.png"}));
        QCOMPARE(readImages(paths, true, {}, most - 1).images.size(), std::size_t{1});
    }

    void theWindowWorksWhileFilesAreRead() {
        Files files;
        const QStringList paths{files.add("a.png", quarters(40, 20)), files.add("b.png", quarters(20, 40))};
        MainWindow window(paper(p(u"one two three")), fakeTools());
        QVERIFY(isReady(window));
        const auto isThere = [&] {
            return countOf(window) == 2 && imageAt(window, 0, 0).pixelWidth == 40 &&
                   imageAt(window, 0, 1).pixelWidth == 20;
        };
        select(window, at(1, 4), at(1, 7));
        window.canvas().insertImages(paths);
        QCOMPARE(textOf(window), QString("one two three")); // nothing waits for the disk
        type(window, "x");
        compose(window, "YZ");
        QVERIFY(isInserted(window));
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFC\uFFFCxYZ three"));
        QVERIFY(isThere());
        type(window, "!"); // where the user was
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFC\uFFFCxYZ! three"));
        press(window, "undo");
        press(window, "undo"); // both pictures are one step
        QCOMPARE(countOf(window), std::size_t{0});
        QCOMPARE(textOf(window), QString("one xYZ three"));

        // Undone meanwhile. The place is still there.
        select(window, at(1, 5), at(1, 5));
        type(window, "?");
        window.canvas().insertImages(paths);
        press(window, "undo");
        QVERIFY(isInserted(window));
        QCOMPARE(textOf(window), QString::fromUtf16(u"one x\uFFFC\uFFFCYZ three"));
        QVERIFY(isThere());
    }

    void aScreenshotAndFilesKeepTheirOrder() {
        Files files;
        MainWindow window(paper(p(u"ab")), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 1), at(1, 1));
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        press(window, "paste");
        window.canvas().insertImages({files.add("a.png", quarters(40, 20))});
        QGuiApplication::clipboard()->setImage(quarters(30, 30));
        press(window, "paste");
        QVERIFY(isInserted(window));
        QCOMPARE(textOf(window), QString::fromUtf16(u"a\uFFFC\uFFFC\uFFFCb"));
        QCOMPARE(imageAt(window, 0, 0).pixelWidth, 1500U);
        QCOMPARE(imageAt(window, 0, 1).pixelWidth, 40U);
        QCOMPARE(imageAt(window, 0, 2).pixelWidth, 30U);
        QCOMPARE(selection(window), (Selection{at(1, 4), at(1, 4)}));
    }

    void aWindowClosesWhileFilesAreRead() {
        Files files;
        const QString path = files.add("a.png", quarters(1500, 1000));
        for (int i = 0; i < 3; ++i) {
            MainWindow window(paper(p()), fakeTools());
            QVERIFY(isReady(window));
            window.canvas().insertImages(QStringList(20, path));
        }
    }

    // Or the dialog would be for another text than when it was opened.
    void picturesWaitWhileADialogIsOpen_data() {
        QTest::addColumn<QString>("dialog");
        QTest::addColumn<bool>("isClosed"); // the window meanwhile
        for (const char* dialog : {"font", "More Colors…"})
            for (const bool isClosed : {false, true})
                QTest::addRow("%s%s", dialog, isClosed ? ", and the window closes" : "")
                    << dialog << isClosed;
    }
    void picturesWaitWhileADialogIsOpen() {
        QFETCH(const QString, dialog);
        QFETCH(const bool, isClosed);
        Files files;
        MainWindow window(paper(p(u"hello world")), fakeTools());
        QVERIFY(isReady(window));
        const Selection chosen{at(1, 11), at(1, 9)};
        select(window, chosen.anchor, chosen.head);
        window.canvas().insertImages({files.add("a.png", quarters(1500, 1000))});
        window.canvas().insertImages({files.add("b.png", quarters(20, 40))});
        const auto* loader = window.canvas().findChild<BackgroundJob*>(Qt::FindDirectChildrenOnly);
        QVERIFY(loader);
        QVERIFY(loader->isRunning());
        bool wasThere = false;
        QTimer::singleShot(0, &window, [&] {
            auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(open);
            auto end = qScopeGuard([open] { open->reject(); }); // if a check fails
            QVERIFY(QTest::qWaitFor([&] { return !loader->isRunning(); }, 60'000));
            QCOMPARE(textOf(window), QString("hello world"));
            QCOMPARE(selection(window), chosen);
            if (isClosed)
                window.close();
            if (auto* colors = qobject_cast<QColorDialog*>(open))
                colors->setCurrentColor(Qt::red);
            else
                open->findChild<QCheckBox*>()->click();
            wasThere = true;
            end.dismiss();
            open->accept();
        });
        if (dialog == "font") {
            press(window, "font");
        } else {
            const auto& all = window.registry().entries();
            const auto colors = std::ranges::find(all, QString("textColor"), &ActionRegistry::Entry::id);
            colors->action->menu()->actions().back()->trigger();
        }
        QVERIFY(wasThere);
        QVERIFY(isInserted(window));
        // Text that was changed meanwhile stays, as always.
        QCOMPARE(textOf(window), QString::fromUtf16(u"hello wor\uFFFC\uFFFCld"));
        QCOMPARE(imageAt(window, 0, 0).pixelWidth, 1500U);
        QCOMPARE(imageAt(window, 0, 1).pixelWidth, 20U);
        window.canvas().undo();
        window.canvas().undo();
        QCOMPARE(textOf(window), QString("hello world"));
        QCOMPARE(paragraph(window, 0)->runs.size(), std::size_t{2}); // the dialog was for these two letters
        QCOMPARE(paragraph(window, 0)->runs[0].end, 9U);
        window.canvas().undo();
        QVERIFY(!window.session().editor().undoLabel());
    }

    void anErrorInAnActionDoesNotHoldPicturesBack() {
        Files files;
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().insertImages({files.add("a.png", quarters(20, 40))});
        const auto* loader = window.canvas().findChild<BackgroundJob*>(Qt::FindDirectChildrenOnly);
        QVERIFY(loader);
        const auto fail = [&] {
            // The picture is ready by then, and waits.
            QVERIFY(QTest::qWaitFor([&] { return !loader->isRunning(); }, 60'000));
            QCOMPARE(countOf(window), std::size_t{0});
            throw std::runtime_error("no memory");
        };
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, window.canvas().holdPictures(fail));
        QVERIFY(isInserted(window));
        QCOMPARE(countOf(window), std::size_t{1});
    }

    // Those of the dialog itself come behind those from before.
    void picturesFromTheFileDialogWaitForThoseBefore() {
        Files files;
        const QString path = files.add("b.png", quarters(20, 40));
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        window.canvas().insertImages({files.add("a.png", quarters(1500, 1000))});
        const auto* loader = window.canvas().findChild<BackgroundJob*>(Qt::FindDirectChildrenOnly);
        QVERIFY(loader);
        QTimer::singleShot(0, &window, [&] {
            auto* open = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            QVERIFY(open);
            auto end = qScopeGuard([open] { open->reject(); }); // if a check fails
            QVERIFY(QTest::qWaitFor([&] { return !loader->isRunning(); }, 60'000));
            QCOMPARE(countOf(window), std::size_t{0});
            open->selectFile(path);
            open->findChild<QLineEdit*>()->setText(path);
            end.dismiss();
            QMetaObject::invokeMethod(open, "accept");
        });
        press(window, "insertImage");
        QVERIFY(isInserted(window));
        QCOMPARE(countOf(window), std::size_t{2});
        QCOMPARE(imageAt(window, 0, 0).pixelWidth, 1500U);
        QCOMPARE(imageAt(window, 0, 1).pixelWidth, 20U);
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
        QVERIFY(isInserted(window));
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

    void whatIsComposedMeanwhileStays() {
        MainWindow window(paper(p(u"one two three")), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        select(window, at(1, 4), at(1, 4));
        press(window, "paste");
        compose(window, "XYZ");
        QTRY_COMPARE(countOf(window), std::size_t{1});
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFCXYZtwo three"));
        QVERIFY(!window.canvas().isComposing());
        type(window, "!"); // behind what was composed
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFCXYZ!two three"));
    }

    void whatIsComposedOverTheSelectionStays() {
        MainWindow window(paper(p(u"one two three")), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setImage(quarters(1500, 1000));
        select(window, at(1, 4), at(1, 7));
        press(window, "paste");
        compose(window, "XYZ");
        QTRY_COMPARE(countOf(window), std::size_t{1});
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFCXYZ three"));
        type(window, "!");
        QCOMPARE(textOf(window), QString::fromUtf16(u"one \uFFFCXYZ! three"));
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
        QVERIFY(isInserted(window));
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
        QVERIFY(isInserted(window));
        QCOMPARE(countOf(window), std::size_t{1});
        QVERIFY(status(window).startsWith("Not inserted: the picture on the clipboard."));
    }

    void noOtherDecoderIsAskedForAFormatThatIsEmpty() {
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        int asked = 0;
        QGuiApplication::clipboard()->setMimeData(new PromisedPng(&asked));
        press(window, "paste");
        QVERIFY(isInserted(window));
        QTRY_VERIFY(status(window).startsWith("Not inserted: the picture on the clipboard."));
        QCOMPARE(asked, 0);
        QCOMPARE(countOf(window), std::size_t{0});
    }

    void filesOnTheClipboardAreInserted() {
        Files files;
        MainWindow window(paper(p()), fakeTools());
        QVERIFY(isReady(window));
        QGuiApplication::clipboard()->setMimeData(filesAsMime({files.add("a.png", quarters(20, 20))}));
        press(window, "paste");
        QVERIFY(isInserted(window));
        QCOMPARE(countOf(window), std::size_t{1});
        // Finder adds the name as text.
        QMimeData* named = filesAsMime({files.add("b.png", quarters(20, 20))});
        named->setText("b.png");
        QGuiApplication::clipboard()->setMimeData(named);
        QVERIFY(isEnabled(window, "paste"));
        press(window, "paste");
        QVERIFY(isInserted(window));
        QTRY_COMPARE(countOf(window), std::size_t{2});
        QVERIFY(!textOf(window).contains("b.png"));
        press(window, "pastePlain");
        QVERIFY(textOf(window).contains("b.png")); // for who wants the name
        press(window, "undo");
        press(window, "undo");
        // A web address is text, as before.
        auto* web = new QMimeData;
        web->setUrls({QUrl("https://example.com/a.png")});
        QGuiApplication::clipboard()->setMimeData(web);
        press(window, "paste");
        QVERIFY(isInserted(window));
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
        QVERIFY(isInserted(window));
        QCOMPARE(textOf(window), QString::fromUtf16(u"one|t\uFFFC\uFFFCwo"));
        QCOMPARE(imageAt(window, 1, 0).pixelWidth, 40U);
        QCOMPARE(selection(window), (Selection{at(2, 3), at(2, 3)}));
        press(window, "undo");
        QCOMPARE(textOf(window), QString("one|two"));

        QVERIFY(dragTo(window, *data, place));
        drop(window, *data, place);
        click(window, at(1, 1)); // the user goes on elsewhere
        QVERIFY(isInserted(window));
        QCOMPARE(textOf(window), QString::fromUtf16(u"one|t\uFFFC\uFFFCwo"));
        QCOMPARE(selection(window), (Selection{at(1, 1), at(1, 1)}));
    }

    void onlyLocalFilesAreWelcome() {
        MainWindow window(paper(p(u"one")), fakeTools());
        QVERIFY(isReady(window));
        const QPoint place = pointAt(window, at(1, 1));
        QMimeData web, words, share, slashes;
        web.setUrls({QUrl("https://example.com/a.png")});
        words.setText("words");
        share.setUrls({QUrl("file://server/share/a.png")});     // on Windows, that would log in there
        slashes.setUrls({QUrl("file:////server/share/a.png")}); // the same share, without a host
        for (const QMimeData* each : {&web, &words, &share, &slashes}) {
            QVERIFY(!dragTo(window, *each, place));
            drop(window, *each, place);
            QCOMPARE(textOf(window), QString("one"));
        }
    }

    void aLinkToANetworkShareIsNotFollowed() {
        Files files;
        const QString picture = files.add("a.png", quarters(40, 20)), path = picture + ".link";
        std::error_code error; // Like a share, but macOS and Linux would open the picture.
        std::filesystem::create_symlink(("/" + picture).toStdU16String(), path.toStdU16String(), error);
        if (error)
            QSKIP("no right to make links");
        MainWindow window(paper(p(u"one")), fakeTools());
        QVERIFY(isReady(window));
        const std::unique_ptr<QMimeData> data(filesAsMime({path}));
        const QPoint place = pointAt(window, at(1, 1));
        QVERIFY(dragTo(window, *data, place));
        drop(window, *data, place);
        QVERIFY(isInserted(window));
        QVERIFY(status(window).startsWith("Not inserted: a.png.link."));
        QGuiApplication::clipboard()->setMimeData(filesAsMime({path}));
        press(window, "paste");
        QVERIFY(isInserted(window));
        QCOMPARE(countOf(window), std::size_t{0});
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
        QVERIFY(isInserted(window));
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 2)}));
        QVERIFY(status(window).startsWith("Not inserted: a.txt."));
        QVERIFY(!showsCaret(window));
    }

    // ---- Selecting ----

    void aClickSelectsThePicture() {
        MainWindow window(paper(p({r(u"ab"), obj(photo()), r(u"cd")}), p(u"end")), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(showsImage(window));
        QVERIFY(!isEnabled(window, "copy"));
        clickAt(window, imageArea(window).center());
        QVERIFY(isPicture(selection(window), at(1, 2)));
        QVERIFY(isEnabled(window, "copy") && isEnabled(window, "image"));
        QVERIFY(showsImage(window)); // in its own colors, unlike selected text
        QVERIFY(isFramed(window));
        clickAt(window, inside(imageArea(window), 0.9, 1.0) + QPointF(60, -3)); // in the text behind it
        QCOMPARE(selection(window).anchor, selection(window).head);
        QVERIFY(!isEnabled(window, "image"));
        QVERIFY(!isMarked(shown(window), inside(imageArea(window), 0.0, 0.0) + QPointF(2, 2)));
    }

    void theFrameIsWhereThePictureIs() {
        // Not in the middle of the line, cut off at its left, and too large for the page.
        Image cropped = photo(), large = photo();
        cropped.crop.left = 50'000;
        large.width = pt(450);
        large.height = pt(330);
        const auto isShown = [](MainWindow& window) {
            clickAt(window, inside(imageArea(window), 0.4, 0.4));
            return isPicture(selection(window), at(1, 0)) && isFramed(window);
        };
        MainWindow centered(
            paper(with(only(&ParagraphProps::alignment, Alignment::Center), p({obj(photo())}))), fakeTools());
        QVERIFY(isReady(centered));
        QTRY_VERIFY(showsImage(centered));
        QVERIFY(imageArea(centered).left() > centered.canvas().pageRect(0).left() + 100);
        QVERIFY(isShown(centered));

        MainWindow cut(paper(p({obj(cropped)})), fakeTools());
        QVERIFY(isReady(cut));
        const auto isOnlyRight = [&] {
            const QImage view = shown(cut);
            const QRectF area = imageArea(cut);
            return colorAt(view, inside(area, 0.1, 0.2)) == QColor(Qt::green) &&
                   colorAt(view, inside(area, 0.9, 0.8)) == QColor(Qt::yellow);
        };
        QTRY_VERIFY(isOnlyRight());
        QVERIFY(isAbout(imageArea(cut).size(), 80, 53.3)); // the size is that of the part
        QVERIFY(isShown(cut));

        MainWindow wide(paper(p({obj(large)})), fakeTools());
        QVERIFY(isReady(wide));
        const QRectF area = imageArea(wide);
        QVERIFY(area.width() > wide.canvas().pageRect(0).width());
        QTRY_COMPARE(colorAt(shown(wide), inside(area, 0.2, 0.2)), QColor(Qt::red));
        const QImage before = shown(wide);
        clickAt(wide, inside(area, 0.4, 0.4));
        QVERIFY(isPicture(selection(wide), at(1, 0)));
        const QImage after = shown(wide);
        for (const auto& [right, down] :
             {std::pair(0.0, 0.0), {0.5, 0.0}, {1.0, 0.0}, {1.0, 0.5}, {0.0, 0.5}}) {
            const QPointF place = inside(area, right, down);
            QVERIFY(wide.canvas().viewport()->rect().contains(place.toPoint())); // also beside the page
            QVERIFY(colorAt(before, place + QPointF(3, 3)) != colorAt(after, place + QPointF(3, 3)) ||
                    colorAt(before, place) != colorAt(after, place));
        }
    }

    void composingHidesTheFrame() {
        for (const bool isTracking : {false, true}) { // then the picture stays in sight, as deleted
            MainWindow window(paper(p({r(u"ab"), obj(photo()), r(u"cd")})), fakeTools());
            QVERIFY(isReady(window));
            window.session().editor().setTracking(isTracking);
            QTRY_VERIFY(showsImage(window));
            clickAt(window, imageArea(window).center());
            QVERIFY(isFramed(window));
            const QRectF before = imageArea(window);
            compose(window, "x");
            QVERIFY(window.canvas().isComposing());
            QCOMPARE(imagesOn(window).size(), isTracking ? std::size_t{1} : std::size_t{0});
            QVERIFY(!isTracking || !isFramed(window));
            compose(window, ""); // canceled
            QVERIFY(!window.canvas().isComposing());
            QCOMPARE(imageArea(window), before);
            QVERIFY(isPicture(selection(window), at(1, 2)));
            QVERIFY(isFramed(window));
            QVERIFY(!window.session().editor().isModified());
        }
    }

    void theKeyboardSelectsThePicture() {
        MainWindow window(paper(p({r(u"ab"), obj(photo()), r(u"cd")})), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 1));
        press(window, Qt::Key_Right);
        press(window, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(isPicture(selection(window), at(1, 2)));
        QVERIFY(isEnabled(window, "image"));
        QTRY_VERIFY(showsImage(window));
        QVERIFY(isMarked(shown(window), imageArea(window).topLeft() + QPointF(4, 0)));
        press(window, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(!isEnabled(window, "image")); // text again
        QTRY_VERIFY(!showsImage(window));     // which has the color of a selection
    }

    void shiftAndAClickOnAPictureSelectText() {
        MainWindow window(paper(p({r(u"ab"), obj(photo()), r(u"cd")})), fakeTools());
        QVERIFY(isReady(window));
        click(window, at(1, 0));
        clickAt(window, inside(imageArea(window), 0.9, 0.5), Qt::ShiftModifier);
        QCOMPARE(selection(window), (Selection{at(1, 0), at(1, 3)}));
    }

    void aPictureInAHeaderIsNotHitByAClick() { // but by a double click
        SectionProps headed = section(400, 300);
        headed.marginTop = pt(50);
        headed.marginHeader = pt(5);
        headed.headerDefault = StoryId{2};
        Document document = doc(p(u"ab"), story(StoryKind::Header, p({obj(photo())})));
        document.finalSection = ref(headed);
        MainWindow window(document, fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        QCOMPARE(head(window).block, BlockId{1});
        const Position place{{2}, 0};
        select(window, place, {{2}, 1}); // as in headers_test.cpp
        QVERIFY(isEnabled(window, "image"));
        QVERIFY(resize(window, 1, 1, {30, 20}).width() > 100);
    }

    void aSelectedPictureIsCutAndPasted() {
        MainWindow window(paper(p({r(u"ab"), obj(photo()), r(u"cd")})), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        press(window, "cut");
        QCOMPARE(textOf(window), QString("abcd"));
        press(window, "paste");
        press(window, "paste");
        QCOMPARE(countOf(window), std::size_t{2});
        clickAt(window, imageArea(window).center());
        press(window, Qt::Key_Backspace);
        QCOMPARE(countOf(window), std::size_t{1});
    }

    // ---- Resizing ----

    void theHandlesResize() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        QVERIFY(isAbout(imageArea(window).size(), 80, 53.3));
        QVERIFY(isAbout(resize(window, 1, 0.5, {40, 17}), 120, 53.3));
        QVERIFY(isPicture(selection(window), at(1, 0))); // still
        press(window, "undo");                           // each drag is one step
        QVERIFY(isAbout(imageArea(window).size(), 80, 53.3));
        QVERIFY(isAbout(resize(window, 0, 0.5, {-40, 5}), 120, 53.3));
        press(window, "undo");
        QVERIFY(isAbout(resize(window, 0.5, 1, {9, 20}), 80, 73.3));
        press(window, "undo");
        QVERIFY(isAbout(resize(window, 0.5, 0, {9, -20}), 80, 73.3));
        press(window, "undo");
        QVERIFY(!window.session().editor().undoLabel());
        // The corners keep the proportion, however the pointer moves.
        QVERIFY(isAbout(resize(window, 1, 1, {80, 53.3}), 160, 106.7));
        press(window, "undo");
        QVERIFY(isAbout(resize(window, 0, 0, {-80, -53.3}, Qt::ShiftModifier), 160, 106.7));
        press(window, "undo");
        QSizeF size = resize(window, 1, 0, {40, 0});
        QVERIFY(size.width() > 85 && std::abs(size.width() / size.height() - 1.5) < 0.05);
        press(window, "undo");
        size = resize(window, 0, 1, {40, 0});
        QVERIFY(size.width() < 75 && std::abs(size.width() / size.height() - 1.5) < 0.05);
    }

    void aHandleStaysAtThePointerWhenTheViewMoves() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        const QPointF from = inside(imageArea(window), 1, 0.5), to = from + QPointF(60, 0);
        pull(window, from, to - from);
        window.canvas().setZoom(1.5, imageArea(window).topLeft());
        letGo(window, to);
        const double away = imageArea(window).right() - to.x();
        QVERIFY2(std::abs(away) < 3, qPrintable(QString::number(away)));
    }

    void aPullAtAHandleOutlivesAPageOutOfSight() {
        std::vector<Block> all(60, block(p(u"after")));
        all[0] = all[1] = block(p({obj(photo())}));
        MainWindow window(withBody(pages(p()), Numberer(1).list(BlockList(all))), fakeTools());
        window.resize(500, 260);
        QVERIFY(isReady(window));
        QScrollBar& bar = *window.canvas().verticalScrollBar();
        clickAt(window, imageArea(window).center());
        const double before = imageArea(window).height();
        const QPointF from = inside(imageArea(window), 0.5, 1), to = from + QPointF(0, 15);
        pull(window, from, to - from);
        bar.setValue(bar.maximum());
        QVERIFY(imageArea(window).bottom() < 0);
        bar.setValue(0);
        letGo(window, to);
        QVERIFY(std::abs(imageArea(window).height() - before - 15) < 1.6);
        // But it does not go over to another picture.
        const QPointF again = inside(imageArea(window), 0.5, 1);
        pull(window, again, {0, 15});
        select(window, at(2, 0), at(2, 1));
        window.canvas().setZoom(1.1); // so that the canvas looks at the selection again
        window.canvas().setZoom(1);
        const Document now = window.session().editor().document();
        letGo(window, again + QPointF(0, 15));
        QVERIFY(window.session().editor().document() == now);
    }

    void aHandleThatDoesNotMoveChangesNothing() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        resize(window, 1, 1, {});
        QVERIFY(!window.session().editor().undoLabel());
    }

    void aSideThatIsNotPulledKeepsItsLength() {
        Image wide = photo(); // the layout shows at most 1584 points of that
        wide.width = pt(2000);
        wide.height = pt(100);
        MainWindow window(paper(p({obj(wide)}), p()), fakeTools());
        QVERIFY(isReady(window));
        select(window, at(1, 0), at(1, 1));
        resize(window, 0.5, 1, {0, 30});
        QCOMPARE(imageAt(window, 0).width, pt(2000));
        QVERIFY(imageAt(window, 0).height != pt(100));
        press(window, "undo");
        QCOMPARE(imageAt(window, 0).height, pt(100));
    }

    void anOutlineShowsTheNewSize() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        QTRY_VERIFY(showsImage(window));
        clickAt(window, imageArea(window).center());
        const QRectF before = imageArea(window);
        pull(window, inside(before, 1, 0.5), {60, 0});
        QCOMPARE(imageArea(window), before); // the document waits
        const auto isOutlined = [&] {        // somewhere near, as a line can be dashed and between two pixels
            const QImage view = shown(window);
            for (int x = -2; x <= 2; ++x)
                for (int y = -6; y <= 6; ++y)
                    if (isMarked(view, QPointF(before.right() + 60 + x, before.center().y() + y)))
                        return true;
            return false;
        };
        QVERIFY(isOutlined());
        press(window, Qt::Key_Escape);
        QVERIFY(!isOutlined());
        letGo(window, before.center());
        QCOMPARE(imageArea(window), before);
        QVERIFY(!window.session().editor().undoLabel());
        QVERIFY(!window.session().editor().isModified());
        QVERIFY(isPicture(selection(window), at(1, 0)));
        // At the left, the right side stays.
        pull(window, inside(before, 0, 0.5), {-10, 0});
        const QImage left = shown(window);
        QVERIFY(isMarked(left, QPointF(before.right() + 4, before.center().y()))); // the handle
        QVERIFY(!isMarked(left, QPointF(before.right() + 10, before.top())));
        press(window, Qt::Key_Escape);
        // A change from elsewhere ends it as well.
        pull(window, inside(before, 1, 0.5), {60, 0});
        QVERIFY(window.session()
                    .editor()
                    .run(insertText(window.session().editor().context(), u"x", TextRange{at(2, 0), at(2, 0)}))
                    .ok());
        letGo(window, inside(before, 1, 0.5) + QPointF(60, 0));
        QCOMPARE(imageArea(window), before);
    }

    void theSizeHasLimits() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        QSizeF size = resize(window, 1, 1, {-500, -500});
        QVERIFY(size.width() >= 5 && size.width() < 12);
        QVERIFY(std::abs(size.width() / size.height() - 1.5) < 0.05);
        size = resize(window, 1, 0.5, {-500, 0});
        QVERIFY(size.width() >= 5);
        press(window, "undo");
        press(window, "undo");
        resize(window, 1, 1, {900'000, 900'000});
        QVERIFY(toPoints(imageAt(window, 0).width) <= 1584.01);
        QVERIFY(std::abs(toPoints(imageAt(window, 0).width) / toPoints(imageAt(window, 0).height) - 1.5) <
                0.01);
    }

    void theHandlesCanBeHitAtEveryZoom() {
        Image dot = imageOf(quarters(1, 1)); // 1 by 1 point
        MainWindow window(paper(p(), p(), p({r(u"abcdefghij"), obj(dot)}), p()), fakeTools());
        QVERIFY(isReady(window));
        for (const double zoom : {0.25, 1.0, 4.0}) {
            window.canvas().setZoom(zoom);
            select(window, at(3, 10), at(3, 11));
            const QPointF middle = imageArea(window).center();
            const double away = std::max(imageArea(window).width() / 2, 18.0);
            pull(window, middle + QPointF(away, 0), {40, 0});
            letGo(window, middle + QPointF(away + 40, 0));
            QVERIFY2(imageArea(window).width() > 35, qPrintable(QString::number(zoom)));
            press(window, "undo");
        }
    }

    // The side that is pulled moves; where the line puts the picture then is its own affair.
    void aPictureInARightToLeftLine() {
        ParagraphProps arabic;
        arabic.rightToLeft = true;
        MainWindow window(paper(with(arabic, p({obj(photo())})), p()), fakeTools());
        QVERIFY(isReady(window));
        clickAt(window, imageArea(window).center());
        const double right = imageArea(window).right();
        QVERIFY(isAbout(resize(window, 0, 0.5, {-40, 0}), 120, 53.3));
        QVERIFY(std::abs(imageArea(window).right() - right) < 1.5);
        QVERIFY(isAbout(resize(window, 1, 0.5, {40, 0}), 160, 53.3));
        QVERIFY(std::abs(imageArea(window).right() - right) < 1.5);
    }

    void thePointerSaysWhatItCanDo() {
        MainWindow window(paper(p({obj(photo()), r(u"abc")}), p()), fakeTools());
        QVERIFY(isReady(window));
        const auto shapeAt = [&](QPointF place) {
            QTest::mouseMove(window.canvas().viewport(), place.toPoint());
            QMouseEvent event(QEvent::MouseMove, place, window.canvas().viewport()->mapToGlobal(place),
                              Qt::NoButton, {}, {});
            QCoreApplication::sendEvent(window.canvas().viewport(), &event);
            return window.canvas().viewport()->cursor().shape();
        };
        const QRectF area = imageArea(window);
        QCOMPARE(shapeAt(area.center()), Qt::ArrowCursor);
        QCOMPARE(shapeAt(area.topRight() + QPointF(20, 5)), Qt::IBeamCursor);
        clickAt(window, area.center());
        QCOMPARE(shapeAt(area.topLeft()), Qt::SizeFDiagCursor);
        QCOMPARE(shapeAt(area.topRight()), Qt::SizeBDiagCursor);
        QCOMPARE(shapeAt(inside(area, 1, 0.5)), Qt::SizeHorCursor);
        QCOMPARE(shapeAt(inside(area, 0.5, 0)), Qt::SizeVerCursor);
    }

    // ---- The dialog ----

    void theDialogChangesSizeAndTextInOneStep() {
        MainWindow window(paper(p({obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        QVERIFY(!isEnabled(window, "image"));
        clickAt(window, imageArea(window).center());
        const Emu width = imageAt(window, 0).width, height = imageAt(window, 0).height;
        QVERIFY(inDialog<ImageDialog>(window, [&](ImageDialog& dialog) {
            QCOMPARE(dialog.imageWidth(), width);
            auto& field = ::field<QDoubleSpinBox>(dialog, "Width");
            field.setValue(field.value() * 2);
            ::field<QPlainTextEdit>(dialog, "Alternative text").setPlainText("A flag");
            dialog.accept();
        }));
        QVERIFY(std::abs(toPoints(imageAt(window, 0).width) - 120) < 0.5);
        QVERIFY(std::abs(toPoints(imageAt(window, 0).height) - 80) < 0.5);
        QCOMPARE(imageAt(window, 0).altText, std::u16string(u"A flag"));
        press(window, "undo");
        QCOMPARE(imageAt(window, 0).width, width);
        QCOMPARE(imageAt(window, 0).height, height);
        QVERIFY(imageAt(window, 0).altText.empty());
        QVERIFY(!window.session().editor().undoLabel());

        QVERIFY(inDialog<ImageDialog>(window, [](ImageDialog& dialog) { dialog.accept(); }));
        QVERIFY(!window.session().editor().undoLabel()); // nothing was changed, not even by rounding
        QVERIFY(inDialog<ImageDialog>(window, [](ImageDialog& dialog) {
            ::field<QPlainTextEdit>(dialog, "Alternative text").setPlainText("A flag");
            dialog.accept();
        }));
        QCOMPARE(window.session().editor().undoLabel(), std::optional(UndoLabel::ImageText));
        press(window, "undo");
        QVERIFY(inDialog<ImageDialog>(window, [](ImageDialog& dialog) {
            ::field<QDoubleSpinBox>(dialog, "Width").setValue(9);
            dialog.reject();
        }));
        QVERIFY(!window.session().editor().undoLabel());
        QVERIFY(!window.session().editor().isModified());
    }

    void aDoubleClickOpensTheDialog() {
        MainWindow window(paper(p({r(u"ab"), obj(photo())}), p()), fakeTools());
        QVERIFY(isReady(window));
        bool wasThere = false;
        const QPointF place = imageArea(window).center();
        send(window, QEvent::MouseButtonPress, place, 1000);
        send(window, QEvent::MouseButtonRelease, place, 1010);
        send(window, QEvent::MouseButtonDblClick, place, 1020);
        QTimer watch;
        connect(&watch, &QTimer::timeout, &window, [&] {
            if (auto* dialog = qobject_cast<ImageDialog*>(QApplication::activeModalWidget())) {
                wasThere = true;
                dialog->reject();
            }
        });
        watch.start(5);
        QTRY_VERIFY(wasThere);
        QVERIFY(isPicture(selection(window), at(1, 2)));
    }

    void theDialogKnowsProportionsAndUnits() {
        const Emu width = pt(144), height = pt(72);
        ImageDialog dialog(width, height, "old", QLocale(QLocale::English, QLocale::UnitedStates));
        auto& across = field<QDoubleSpinBox>(dialog, "Width");
        auto& down = field<QDoubleSpinBox>(dialog, "Height");
        auto& lock = field<QCheckBox>(dialog, "Keep proportions");
        QCOMPARE(across.value(), 2.0);
        QCOMPARE(across.suffix(), QString(" in"));
        QVERIFY(lock.isChecked());
        down.setValue(3);
        QCOMPARE(across.value(), 6.0);
        QCOMPARE(dialog.imageWidth(), pt(432));
        across.setValue(1000);
        QCOMPARE(dialog.imageWidth(), 2 * dialog.imageHeight()); // also at the limit
        QVERIFY(toPoints(dialog.imageWidth()) <= 1584.01);
        lock.setChecked(false);
        across.setValue(1);
        QCOMPARE(dialog.imageHeight(), pt(792));
        lock.setChecked(true); // those of now
        across.setValue(2);
        QCOMPARE(dialog.imageHeight(), pt(1584));
        QCOMPARE(dialog.text(), QString("old"));
        ImageDialog tall(pt(72), pt(144), {}, QLocale(QLocale::English, QLocale::UnitedStates));
        field<QDoubleSpinBox>(tall, "Width").setValue(1000);
        QCOMPARE(tall.imageHeight(), 2 * tall.imageWidth());
        QVERIFY(toPoints(tall.imageHeight()) <= 1584.01);

        ImageDialog metric(width, height, {}, QLocale(QLocale::German, QLocale::Germany));
        QCOMPARE(field<QDoubleSpinBox>(metric, "Width").suffix(), QString(" cm"));
        QCOMPARE(field<QDoubleSpinBox>(metric, "Width").text(), QString("5,08 cm"));
    }

    // Both signs are decimal ones wherever the user lives, as in the other dialogs.
    void theDialogReadsAnyDecimalSign() {
        for (const QLocale& locale :
             {QLocale(QLocale::English, QLocale::UnitedStates), QLocale(QLocale::German, QLocale::Germany),
              QLocale(QLocale::Persian, QLocale::Iran)})
            for (const QString& typed :
                 {QString("10,5"), QString("10.5"), "10" + locale.decimalPoint() + "5"}) {
                ImageDialog dialog(pt(144), pt(72), {}, locale);
                dialog.show();
                auto& across = field<QDoubleSpinBox>(dialog, "Width");
                across.selectAll();
                for (const QChar each : typed) // keyClicks() knows only ASCII
                    QTest::sendKeyEvent(QTest::Click, &across, Qt::Key_unknown, each, {});
                QCOMPARE(across.value(), 10.5);
                QCOMPARE(across.cleanText(), typed); // as long as it is typed
                across.stepUp();                     // which reads what was written, and writes
                across.stepDown();
                QCOMPARE(across.cleanText(), "10" + locale.decimalPoint() + "5");
                const Emu width = dialog.imageWidth();
                QTest::keyClick(&dialog, Qt::Key_Return);
                QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
                QCOMPARE(dialog.imageWidth(), width);
                QCOMPARE(static_cast<double>(width), 10.5 * (across.suffix() == " in" ? 914'400 : 360'000));
            }
    }

    void theDialogTakesNoOtherSigns() {
        ImageDialog dialog(pt(144), pt(72), {}, QLocale(QLocale::English, QLocale::UnitedStates));
        dialog.show();
        auto& across = field<QDoubleSpinBox>(dialog, "Width");
        for (const auto& [typed, stays] :
             {std::pair("1x2", "12"), std::pair("1,000", "1,00"), std::pair("1.2.3", "1.23"),
              std::pair("-3", "3"), std::pair("99", "9")}) {
            across.selectAll();
            QTest::keyClicks(&across, typed);
            QCOMPARE(across.cleanText(), QString(stays));
        }
        across.selectAll();
        QTest::keyClicks(&across, "0"); // is no width: that before comes back
        QTest::keyClick(&across, Qt::Key_Tab);
        QCOMPARE(across.value(), 9.0);
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen"); // never the clipboard of the person at this computer
    const QApplication app(argc, argv);
    ImagesTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "images_test.moc"
