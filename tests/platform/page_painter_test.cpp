#include "platform/page_painter.h"

#include "layout/page_builder.h"
#include "platform/qt_text_shaper.h"
#include "support/carets.h"
#include "support/everything.h"
#include "support/pages.h"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRect>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Pages on images. Fonts are drawn differently on each system, so the tests ask only where there is ink of a
// color, never for exact pixels. An image has `zoom` pixels for a point.

using namespace de;
using namespace de::test;

namespace {

constexpr int zoom = 4;
constexpr QRgb black = 0xFF000000, white = 0xFFFFFFFF, red = 0xFFFF0000, blue = 0xFF0000FF,
               yellow = 0xFFFFFF00;
constexpr Color redText{false, 0xFF0000}, blueText{false, 0x0000FF};

// One page of the document in 20 point Noto Sans; the body begins at 10, 10.
LayoutState laidOut(Document document, double width = 300, double height = 200) {
    StyleSheet sheet;
    RunProps run;
    run.fontAscii = run.fontHighAnsi = run.fontEastAsia = u"Noto Sans";
    run.fontComplex = u"Noto Sans Arabic";
    run.size = run.sizeComplex = pt(20);
    sheet.defaultRun = ref(run);
    document.styles = ref(sheet);
    document.finalSection = ref(section(width, height));
    const auto shaper = makeQtTextShaper();
    return layoutAll(document, computeDerivedData(document), *shaper);
}

QImage painted(const PageLayout& page, double scale = zoom, const PaintOptions& options = {}) {
    QImage image(static_cast<int>(std::ceil(toPoints(page.width) * scale)),
                 static_cast<int>(std::ceil(toPoints(page.height) * scale)), QImage::Format_RGB32);
    image.fill(white);
    QPainter painter(&image);
    painter.scale(scale, scale);
    PagePainter().paint(painter, page, options);
    return image;
}
template <class... Parts> QImage paintedPage(Parts... parts) {
    return painted(*laidOut(doc(std::move(parts)...)).pages.at(0));
}

bool isClose(QRgb a, QRgb b) {
    constexpr int most = 20;
    return std::abs(qRed(a) - qRed(b)) < most && std::abs(qGreen(a) - qGreen(b)) < most &&
           std::abs(qBlue(a) - qBlue(b)) < most;
}

// In points.
struct Box {
    double left = 0, top = 0, right = 0, bottom = 0;
};
constexpr Box everywhere{0, 0, 1e4, 1e4};
Box boxOf(const Rect& rect) {
    return {toPoints(rect.x), toPoints(rect.y), toPoints(rect.x + rect.width),
            toPoints(rect.y + rect.height)};
}

// The pixels inside of a box that pass the test, by their smallest box; empty if there is none.
template <class Test> std::optional<Box> boxWhere(const QImage& image, const Box& in, const Test& test) {
    const auto pixel = [](double points, int most) {
        return std::clamp(static_cast<int>(std::lround(points * zoom)), 0, most);
    };
    QRect found;
    for (int y = pixel(in.top, image.height()); y < pixel(in.bottom, image.height()); ++y)
        for (int x = pixel(in.left, image.width()); x < pixel(in.right, image.width()); ++x)
            if (test(image.pixel(x, y)))
                found |= QRect(x, y, 1, 1);
    if (found.isEmpty())
        return {};
    return Box{static_cast<double>(found.left()) / zoom, static_cast<double>(found.top()) / zoom,
               static_cast<double>(found.right() + 1) / zoom, static_cast<double>(found.bottom() + 1) / zoom};
}
std::optional<Box> ink(const QImage& image, const Box& in = everywhere) {
    return boxWhere(image, in, [](QRgb pixel) { return !isClose(pixel, white); });
}
std::optional<Box> colored(const QImage& image, QRgb color, const Box& in = everywhere) {
    return boxWhere(image, in, [color](QRgb pixel) { return isClose(pixel, color); });
}

// How many rows of ink there are from top to bottom at this place.
int rowsAt(const QImage& image, double x) {
    int count = 0;
    bool wasInk = false;
    for (int y = 0; y < image.height(); ++y) {
        const bool isInk = !isClose(image.pixel(static_cast<int>(x * zoom), y), white);
        count += isInk && !wasInk ? 1 : 0;
        wasInk = isInk;
    }
    return count;
}

const PlacedFragment& item(const LayoutState& state, std::size_t index) {
    return state.pages.at(0)->items.at(index);
}
const LinePart& part(const LayoutState& state, std::size_t index) {
    return item(state, 0).fragment->lines.at(0).line->parts.at(index);
}
// The place of a part of the first line, as high as the line.
Box placeOf(const LayoutState& state, std::size_t index) {
    const PlacedFragment& first = item(state, 0);
    const LinePart& shown = part(state, index);
    return boxOf(
        {first.origin.x + shown.x, first.origin.y, shown.width, first.fragment->lines.at(0).line->height});
}
double baselineOf(const LayoutState& state) {
    return toPoints(item(state, 0).origin.y + item(state, 0).fragment->lines.at(0).line->baseline);
}

RunProps underlined(UnderlineStyle style, Color color = {}) {
    return only(&RunProps::underline, Underline{style, color});
}
Piece inserted(Piece piece, std::u16string author) {
    RevisionMarks marks;
    marks.inserted = ChangeMark{ref(RevisionInfo{std::move(author), "2026"}), {}};
    piece.run.marks = ref(std::move(marks));
    return piece;
}

} // namespace

TEST_CASE("paint: text is inside of its lines and nowhere else") {
    ParagraphProps spaced = only(&ParagraphProps::spaceBefore, pt(15));
    spaced.alignment = Alignment::End;
    const LayoutState state =
        laidOut(doc(p(u"Hxgpj and a second line of text"), with(spaced, p(u"Hop"))), 200);
    QImage image = painted(*state.pages.at(0));
    std::size_t lines = 0;
    QPainter eraser(&image);
    for (const PlacedFragment& placed : state.pages.at(0)->items)
        for (const PlacedLine& line : placed.fragment->lines) {
            const LinePart& text = line.line->parts.at(0);
            const Box place =
                boxOf({placed.origin.x + text.x, placed.origin.y + line.y, text.width, line.line->height});
            const Box seen = found(ink(image, place));
            CHECK(seen.left - place.left < 3);
            CHECK(place.right - seen.right < 8); // a space at the end
            eraser.fillRect(QRectF(place.left * zoom - 2, place.top * zoom,
                                   (place.right - place.left) * zoom + 4, (place.bottom - place.top) * zoom),
                            Qt::white);
            ++lines;
        }
    CHECK(lines == 3);
    CHECK_FALSE(ink(image));
}

TEST_CASE("paint: zoom changes only the size") {
    const LayoutState state = laidOut(doc(
        p({r(u"office waffles "), r(u"under", underlined(UnderlineStyle::Single))}), p(u"\u0645\u0631 b")));
    const QImage once = painted(*state.pages.at(0), zoom), twice = painted(*state.pages.at(0), 2 * zoom);
    REQUIRE(twice.width() == 2 * once.width());
    const QImage smaller = twice.scaled(once.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto darkness = [](const QImage& image) {
        double sum = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                sum += 255 - qGray(image.pixel(x, y));
        return sum;
    };
    CHECK(std::abs(darkness(smaller) / darkness(once) - 1) < 0.05);
    const Box a = found(ink(once)), b = found(ink(smaller));
    for (const auto edge : {&Box::left, &Box::top, &Box::right, &Box::bottom})
        CHECK(std::abs(a.*edge - b.*edge) <= 2.0 / zoom);
}

TEST_CASE("paint: a font size between two whole ones is exact at any zoom") {
    const LayoutState state = laidOut(doc(p({r(u"H", only(&RunProps::size, pt(10.5)))})), 40, 40);
    const double capital = 0.714;     // of the size, in Noto Sans
    for (const int times : {5, 10}) { // more than 64 pixels, where Qt takes outlines
        const Box seen = found(ink(painted(*state.pages.at(0), zoom * times)));
        CHECK(std::abs((seen.bottom - seen.top) / times - 10.5 * capital) < 0.5 / times);
    }
    const Box small = found(ink(painted(*state.pages.at(0), zoom)));
    CHECK(std::abs(small.bottom - small.top - 10.5 * capital) < 0.5);
}

TEST_CASE("paint: an italic and a bold that are imitated keep their look at any size") {
    // Of the bundled Noto Serif there is one face only.
    const auto letter = [](double size, bool isRaised, bool isItalic, bool isBold) {
        RunProps props = only(&RunProps::fontAscii, u"Noto Serif");
        props.fontHighAnsi = props.fontAscii;
        props.size = pt(size);
        props.italic = isItalic;
        props.bold = isBold;
        if (isRaised)
            props.verticalPosition = VerticalPosition::Superscript;
        return painted(*laidOut(doc(p({r(u"l", props)})), 40, 40).pages.at(0));
    };
    // The stem, without the serifs: how far it leans, and how much ink a row of it has, both of its height.
    struct Stem {
        double slant = 0, weight = 0;
    };
    const auto stemOf = [](const QImage& image) {
        const Box all = found(ink(image));
        const double height = all.bottom - all.top;
        const auto middleAt = [&](double part) {
            const int y = static_cast<int>((all.top + height * part) * zoom);
            double dark = 0, moment = 0;
            for (int x = 0; x < image.width(); ++x) {
                const double here = 1 - qGray(image.pixel(x, y)) / 255.0;
                dark += here;
                moment += here * x;
            }
            return std::pair(moment / dark / zoom, dark / zoom);
        };
        const auto [upper, upperInk] = middleAt(0.35);
        const auto [lower, lowerInk] = middleAt(0.65);
        return Stem{(upper - lower) / (0.3 * height), (upperInk + lowerInk) / 2 / height};
    };
    for (const double size : {10.0, 10.5, 11.0, 11.5, 13.5, 16.5, 30.0}) // Qt takes outlines from 16 on
        for (const bool isRaised : {false, true}) {
            CAPTURE(size, isRaised);
            const Stem plain = stemOf(letter(size, isRaised, false, false));
            CHECK(std::abs(plain.slant) < 0.08);
            CHECK(stemOf(letter(size, isRaised, true, false)).slant > 0.1);
            const double bold = stemOf(letter(size, isRaised, false, true)).weight;
            CHECK(bold > plain.weight * 1.05);
            CHECK(bold < plain.weight * 1.5); // not imitated twice
        }
}

TEST_CASE("paint: color, highlight and automatic color") {
    RunProps marked = only(&RunProps::color, redText);
    marked.highlight = Highlight::Yellow;
    const Document document =
        doc(p({r(u"HH", marked), r(u"\t"), r(u"HH", only(&RunProps::highlight, Highlight::Black)), r(u"\t"),
               r(u"HH")}));
    const LayoutState state = laidOut(document);
    const QImage image = painted(*state.pages.at(0));
    const Box first = placeOf(state, 0), second = placeOf(state, 2), third = placeOf(state, 4);
    CHECK(colored(image, red, first));
    CHECK_FALSE(colored(image, black, first));
    const Box behind = found(colored(image, yellow));
    CHECK(std::abs(behind.left - first.left) <= 0.5);
    CHECK(std::abs(behind.right - first.right) <= 0.5);
    CHECK(behind.bottom - behind.top > 20); // as high as the text
    CHECK(colored(image, black, second));
    CHECK(colored(image, white, second)); // or nobody could read it
    CHECK(colored(image, black, third));
}

TEST_CASE("paint: shading of text lies behind it and behind its highlight") {
    const auto shaded = [](Shading shading) { return only(&RunProps::shading, shading); };
    const Shading fill{ShadingPattern::Clear, 0, {}, {false, 0xFFFF00}};
    RunProps both = shaded({ShadingPattern::Clear, 0, {}, {false, 0xFF0000}});
    both.highlight = Highlight::Yellow;
    const LayoutState state =
        laidOut(doc(p({r(u"HH", shaded(fill)), r(u"\t"), r(u"HH", both), r(u"\t"),
                       r(u"HH", shaded({ShadingPattern::Solid, 0, redText, blueText})), r(u"\t"),
                       r(u"HH", shaded({ShadingPattern::Clear, 0, redText, {}}))})));
    const QImage image = painted(*state.pages.at(0));
    const Box behind = found(colored(image, yellow, placeOf(state, 0)));
    CHECK(std::abs(behind.left - placeOf(state, 0).left) <= 0.5);
    CHECK(std::abs(behind.right - placeOf(state, 0).right) <= 0.5);
    CHECK(behind.bottom - behind.top > 20);
    CHECK(colored(image, black, placeOf(state, 0)));
    CHECK(colored(image, yellow, placeOf(state, 2)));
    CHECK_FALSE(colored(image, red, placeOf(state, 2)));
    CHECK(colored(image, red, placeOf(state, 4)));
    CHECK_FALSE(colored(image, blue, placeOf(state, 4)));
    CHECK_FALSE(colored(image, red, placeOf(state, 6))); // an automatic fill is none

    // A pattern is drawn as the mean of its colors; automatic ones are black on white.
    const auto colorAt = [&](Shading shading) {
        const LayoutState one = laidOut(doc(p({r(u"H", shaded(shading))})));
        return painted(*one.pages.at(0)).pixel(static_cast<int>(10.25 * zoom), static_cast<int>(12 * zoom));
    };
    CHECK(isClose(colorAt({ShadingPattern::Percent, 25, {}, {}}), 0xFFBFBFBF));
    CHECK(isClose(colorAt({ShadingPattern::Percent, 50, redText, blueText}), 0xFF800080));
    CHECK(isClose(colorAt({ShadingPattern::Percent, 255, redText, blueText}), red));
    // Automatic text on a dark ground is white, or nobody could read it.
    const LayoutState dark = laidOut(doc(p({r(u"HH", shaded({ShadingPattern::Solid, 0, {}, {}}))})));
    CHECK(colored(painted(*dark.pages.at(0)), white, {12, 14, 30, 30}));
}

TEST_CASE("paint: borders and shading of a paragraph lie around and behind it") {
    ParagraphProps props = boxed();
    Border redLine = line();
    redLine.color = redText;
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = redLine;
    props.shading = filled();
    const QImage image = paintedPage(with(props, p(u"H")), p(u"H"));
    const LayoutState state = laidOut(doc(with(props, p(u"H")), p(u"H")));
    const Box text = placeOf(state, 0);
    const Box frame = found(colored(image, red)), ground = found(colored(image, yellow));
    CHECK(frame.left == 5);
    CHECK(frame.right == 315);
    CHECK(frame.top == 10);
    CHECK(std::abs(frame.bottom - (text.bottom + 5)) <= 1.0 / zoom);
    CHECK(ground.left == 7); // the lines are 2 points thick
    CHECK(ground.right == 313);
    CHECK(ground.top == 12);
    CHECK(colored(image, black, text));
    CHECK_FALSE(ink(image, {5, frame.bottom + 0.5, 9, 1e4}));
    CHECK_FALSE(ink(image, {200, frame.bottom + 0.5, 1e4, 1e4}));
    // Automatic text on a dark ground is white here too, but not on a light highlight.
    ParagraphProps dark = only(&ParagraphProps::shading, filled(0));
    const LayoutState night =
        laidOut(doc(with(dark, p({r(u"HH"), r(u"HH", only(&RunProps::highlight, Highlight::Yellow))}))));
    const QImage seen = painted(*night.pages.at(0));
    CHECK(colored(seen, white, {11, 12, 30, 34}));
    const Box marked = found(colored(seen, yellow));
    CHECK(colored(seen, black, {marked.left + 1, marked.top + 1, marked.right - 1, marked.bottom - 1}));
    CHECK_FALSE(colored(seen, white, {marked.left + 1, marked.top + 1, marked.right - 1, marked.bottom - 1}));
}

TEST_CASE("paint: the styles of borders") {
    const auto styled = [](BorderStyle style) {
        ParagraphProps props;
        props.borderTop = props.borderBottom = props.borderStart = props.borderEnd = props.borderBetween =
            line(style);
        return props;
    };
    const auto rows = [&](BorderStyle style) {
        return rowsAt(paintedPage(with(styled(style), p(u"H")), with(styled(style), p(u"H"))), 200);
    };
    CHECK(rows(BorderStyle::Single) == 3);
    CHECK(rows(BorderStyle::Thick) == 3);
    CHECK(rows(BorderStyle::Double) == 6);
    CHECK(rows(BorderStyle::Triple) == 9);
    // The line between them ends at the sides, and lines that are nested meet at the corners.
    const QImage two = paintedPage(with(styled(BorderStyle::Double), p(u"H")));
    const double left = 10 - 9; // two lines and a gap of 2 points, and a space of 3
    const auto isInk = [&](double x, double y) { return bool(ink(two, {x, y, x + 1, y + 1})); };
    CHECK(isInk(left + 0.5, 10.5));
    CHECK_FALSE(isInk(left + 2.5, 12.5)); // the gap goes around the corner
    CHECK_FALSE(isInk(left + 20.5, 12.5));
    CHECK(isInk(left + 4.5, 14.5));

    // The ones with a pattern have gaps, on all sides.
    for (const BorderStyle style : {BorderStyle::Dotted, BorderStyle::Dashed, BorderStyle::DotDash,
                                    BorderStyle::DotDotDash, BorderStyle::Wave}) {
        INFO("style " << static_cast<int>(style));
        const QImage image = paintedPage(with(styled(style), p(u"H\nH\nH\nH")));
        const Box frame = found(ink(image));
        const double thick = style == BorderStyle::Wave ? 6 : 2;
        CHECK(frame.top >= 10);
        CHECK(frame.top < 10.5);
        CHECK(std::abs(frame.left - (10 - 3 - thick)) <= 0.5);
        const auto count = [&](bool isAcross) {
            int changes = 0;
            bool wasInk = false;
            for (int i = 20 * zoom; i < 80 * zoom; ++i) {
                const int at = static_cast<int>((isAcross ? 10.5 : frame.left + 0.5) * zoom);
                const QRgb pixel = isAcross ? image.pixel(i, at) : image.pixel(at, i);
                const bool isDark = qGray(pixel) < 128;
                changes += isDark != wasInk ? 1 : 0;
                wasInk = isDark;
            }
            return changes;
        };
        CHECK(count(true) > 6);
        CHECK(count(false) > 6);
    }
}

TEST_CASE("paint: patterns of borders count from the corner of the page, wherever a border begins") {
    // So lines below one another fit, and so do two halves of one that are drawn one after the other.
    for (const BorderStyle style : {BorderStyle::Dotted, BorderStyle::Dashed, BorderStyle::DotDash}) {
        INFO("style " << static_cast<int>(style));
        const auto topped = [style](double indent) {
            ParagraphProps props = only(&ParagraphProps::borderTop, line(style));
            props.indentStart = pt(indent);
            return with(props, p(u"H"));
        };
        const LayoutState state = laidOut(doc(topped(0), topped(7), topped(-25))); // the last from x = -15
        const QImage image = painted(*state.pages.at(0));
        const auto rowOf = [&](std::size_t index) {
            const Rect box = found(item(state, index).fragment->box).rect;
            return static_cast<int>((toPoints(item(state, index).origin.y + box.y) + 1) * zoom);
        };
        int differences = 0, gaps = 0;
        for (int x = 20 * zoom; x < 200 * zoom; ++x) {
            const QRgb first = image.pixel(x, rowOf(0));
            gaps += isClose(first, white) ? 1 : 0;
            for (const std::size_t other : {1U, 2U})
                differences += isClose(first, image.pixel(x, rowOf(other))) ? 0 : 1;
        }
        CHECK(gaps > 100);
        CHECK(differences == 0);
    }
}

TEST_CASE("paint: borders are whole pixels thick on each side at any zoom") {
    ParagraphProps props;
    props.borderTop = props.borderBottom = props.borderStart = props.borderEnd =
        Border{BorderStyle::Double, 4, pt(1), {}};
    const LayoutState state = laidOut(doc(with(props, p(u"H"))));
    for (const double scale : {0.3, 1.0, 4.0 / 3, 1.7, 2.0, 2.9}) {
        INFO("scale " << scale);
        const QImage image = painted(*state.pages.at(0), scale);
        // The first run of ink on the way in from each side, half way along it.
        const auto thickness = [&](QPoint at, QPoint step) {
            const auto isInk = [&](QPoint each) {
                return image.rect().contains(each) && isClose(image.pixel(each), black);
            };
            while (image.rect().contains(at) && !isInk(at))
                at += step;
            int count = 0;
            for (; isInk(at); at += step)
                ++count;
            return count;
        };
        const int x = image.width() / 2, expected = std::max(1, static_cast<int>(std::lround(scale / 2)));
        const Rect box = found(item(state, 0).fragment->box).rect;
        const int y = static_cast<int>(toPoints(item(state, 0).origin.y + box.y + box.height / 2) * scale);
        CHECK(thickness({x, 0}, {0, 1}) == expected);
        CHECK(thickness({x, image.height() - 1}, {0, -1}) == expected);
        CHECK(thickness({0, y}, {1, 0}) == expected);
        CHECK(thickness({image.width() - 1, y}, {-1, 0}) == expected);
    }
}

TEST_CASE("paint: lines under and through text") {
    // The gap between two letters, in which only lines can be.
    const auto gap = [](const RunProps& props) {
        const LayoutState state = laidOut(doc(p({r(u"H     H", props)})));
        const QImage image = painted(*state.pages.at(0));
        const double middle = (placeOf(state, 0).left + placeOf(state, 0).right) / 2;
        return std::pair{ink(image, {middle - 8, 0, middle + 8, 1e4}), baselineOf(state)};
    };
    for (const UnderlineStyle style :
         {UnderlineStyle::Single, UnderlineStyle::Double, UnderlineStyle::Thick, UnderlineStyle::Dotted,
          UnderlineStyle::Dashed, UnderlineStyle::DotDash, UnderlineStyle::Wave}) {
        INFO("style " << static_cast<int>(style));
        const auto [shown, baseline] = gap(underlined(style));
        const Box seen = found(shown);
        CHECK(seen.top >= baseline);
        CHECK(seen.bottom < baseline + 6); // the descent
        CHECK(seen.right - seen.left > 11);
    }
    CHECK_FALSE(gap(underlined(UnderlineStyle::Words)).first);
    CHECK_FALSE(gap(underlined(UnderlineStyle::None)).first);
    CHECK_FALSE(gap({}).first);
    for (const auto strike : {&RunProps::strike, &RunProps::doubleStrike}) {
        const auto [shown, baseline] = gap(only(strike, true));
        const Box seen = found(shown);
        CHECK(seen.bottom < baseline - 3);
        CHECK(seen.top > baseline - 10);
    }
    const auto rows = [](const RunProps& props) {
        const LayoutState state = laidOut(doc(p({r(u"H     H", props)})));
        return rowsAt(painted(*state.pages.at(0)), (placeOf(state, 0).left + placeOf(state, 0).right) / 2);
    };
    CHECK(rows(underlined(UnderlineStyle::Single)) == 1);
    CHECK(rows(underlined(UnderlineStyle::Double)) == 2);
    CHECK(rows(only(&RunProps::doubleStrike, true)) == 2);

    // Words only under words, a color of its own, and also under a tab.
    const LayoutState words = laidOut(doc(p({r(u"H H", underlined(UnderlineStyle::Words, redText))})));
    CHECK(colored(painted(*words.pages.at(0)), red));
    const LayoutState tab =
        laidOut(doc(p({r(u"\t", underlined(UnderlineStyle::Single, blueText)), r(u"H")})));
    const Box below = found(colored(painted(*tab.pages.at(0)), blue));
    CHECK(below.right - below.left > 35);
}

TEST_CASE("paint: spaces that hang over the end of a line show nothing outside of the body") {
    RunProps marked = underlined(UnderlineStyle::Single);
    marked.highlight = Highlight::Yellow;
    for (const bool isRight : {false, true}) {
        const LayoutState state = laidOut(doc(with(only(&ParagraphProps::rightToLeft, isRight),
                                                   p({r(std::u16string(80, u' '), marked), r(u"H")}))));
        const Box seen = found(ink(painted(*state.pages.at(0)), {0, 0, 1e4, 35}));
        CHECK(std::abs(seen.left - 10) < 0.5);
        CHECK(std::abs(seen.right - 310) < 0.5);
    }
}

TEST_CASE("paint: superscript and subscript stand higher and lower, with the line through them") {
    const auto topAndBottom = [](std::optional<VerticalPosition> position) {
        RunProps props = only(&RunProps::color, redText);
        props.verticalPosition = position;
        const LayoutState state = laidOut(doc(p({r(u"H "), r(u"HHH", props)})));
        const Box place = placeOf(state, 0);
        const Box seen = found(colored(painted(*state.pages.at(0)), red, place));
        const double baseline = baselineOf(state);
        return Box{0, baseline - seen.top, 0, baseline - seen.bottom};
    };
    const Box plain = topAndBottom({}), super = topAndBottom(VerticalPosition::Superscript),
              sub = topAndBottom(VerticalPosition::Subscript);
    CHECK(std::abs(plain.bottom) < 1);
    CHECK(super.bottom > 5);
    CHECK(super.top > plain.top + 0.5);
    CHECK(sub.bottom < -2);
    CHECK(sub.top < plain.top - 5);

    RunProps struck = only(&RunProps::strike, true);
    const auto strikeAt = [&struck] {
        const LayoutState state = laidOut(doc(p({r(u"H "), r(u"     H", struck)})));
        const Box place = placeOf(state, 0);
        return baselineOf(state) -
               found(ink(painted(*state.pages.at(0)), {place.left + 21, 0, place.left + 31, 1e4})).top;
    };
    const double usual = strikeAt();
    struck.verticalPosition = VerticalPosition::Superscript;
    CHECK(strikeAt() > usual + 3);
}

TEST_CASE("paint: a change of color inside of a ligature") {
    // Red begins the text, and blue goes on at the border. Together they are the whole of it.
    const auto check = [](const QImage& image, double border, bool isRight, const QImage& whole) {
        const Box reds = found(colored(image, red)), blues = found(colored(image, blue));
        CHECK((isRight ? blues : reds).right <= border + 0.5);
        CHECK((isRight ? reds : blues).left >= border - 0.5);
        for (int y = 0; y < whole.height(); ++y)
            for (int x = 0; x < whole.width(); ++x)
                if (qGray(whole.pixel(x, y)) < 100 && isClose(image.pixel(x, y), white))
                    FAIL("no ink at " << x << ", " << y);
    };
    const auto twoColors = [](const std::u16string& first, const std::u16string& second) {
        return laidOut(
            doc(p({r(first, only(&RunProps::color, redText)), r(second, only(&RunProps::color, blueText))})));
    };
    const LayoutState latin = twoColors(u"f", u"fi");
    const LineGlyphs& glyphs = part(latin, 0).glyphs;
    REQUIRE(glyphs.visual.at(0).glyphs.size() < 3); // the font has one
    check(painted(*latin.pages.at(0)), placeOf(latin, 0).left + toPoints(glyphs.clusters.at(1).x), false,
          paintedPage(p(u"ffi")));

    // The fonts of the tests have none from right to left, so the glyph of one letter stands for two.
    const LayoutState hebrew = twoColors(u"\u05E9", u"\u05E9");
    PageLayout page = *hebrew.pages.at(0);
    Fragment fragment = *page.items.at(0).fragment;
    Line line = *fragment.lines.at(0).line;
    LinePart& text = line.parts.at(0);
    const Emu width = text.width / 2;
    GlyphSpan& span = text.glyphs.visual.at(0);
    REQUIRE((span.rightToLeft && span.clusters == std::vector<std::uint32_t>{1, 0}));
    span.glyphs.pop_back();
    span.positions.pop_back();
    span.clusters = {0};
    text.width = text.glyphs.width = span.advance = width;
    text.glyphs.clusters = {{1, 0, true}, {0, width / 2, true}};
    fragment.lines[0].line = ref(line);
    page.items[0].fragment = ref(fragment);
    check(painted(page), placeOf(hebrew, 0).left + toPoints(width / 2), true, paintedPage(p(u"\u05E9")));
}

TEST_CASE("paint: tracked changes have a line, and a color for each author") {
    const LayoutState state = laidOut(doc(p({inserted(r(u"H    H"), u"Ann"), r(u"\t"), deleted(r(u"H    H")),
                                             r(u"\t"), inserted(r(u"H    H"), u"Bo")})));
    const QImage image = painted(*state.pages.at(0));
    const double baseline = baselineOf(state);
    // The line in the gap between the letters, and its color.
    const auto line = [&](std::size_t index) {
        const Box place = placeOf(state, index);
        const double middle = (place.left + place.right) / 2;
        const Box seen = found(ink(image, {middle - 5, 0, middle + 5, 1e4}));
        return std::pair{seen, image.pixel(static_cast<int>(middle * zoom),
                                           static_cast<int>((seen.top + seen.bottom) / 2 * zoom))};
    };
    const auto [insertion, ann] = line(0);
    const auto [deletion, annAgain] = line(2);
    const auto [other, bo] = line(4);
    CHECK(insertion.top >= baseline);
    CHECK(deletion.bottom < baseline - 3);
    CHECK(other.top >= baseline);
    CHECK(isClose(ann, annAgain));
    CHECK_FALSE(isClose(ann, bo));
    CHECK_FALSE(isClose(ann, black));
    CHECK(
        colored(image, ann, {placeOf(state, 0).left, 0, placeOf(state, 0).right, baseline - 1})); // the text
}

TEST_CASE("paint: list labels, tab leaders and bar tabs") {
    NumberingLevel level;
    level.text = u"%1.";
    level.run = ref(only(&RunProps::color, redText));
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    Document list = doc(with(only(&ParagraphProps::numbering, NumId{1}), p(u"H")));
    list.numbering = ref(numbering);
    const LayoutState listed = laidOut(list);
    REQUIRE(part(listed, 0).kind == LinePart::Kind::Label);
    const Box label = found(colored(painted(*listed.pages.at(0)), red));
    CHECK(label.right <= placeOf(listed, 0).right + 1);

    // The tab behind a label has the leader of its stop, and nothing else of the look of the label.
    level.run = ref(underlined(UnderlineStyle::Single, blueText));
    numbering.abstracts[0].levels = {level};
    ParagraphProps leading = only(&ParagraphProps::numbering, NumId{1});
    leading.tabs = {{pt(100), TabKind::Start, TabLeader::MiddleDot}};
    Document dotted = doc(with(leading, p(u"H")));
    dotted.numbering = ref(numbering);
    const LayoutState withLeader = laidOut(dotted);
    REQUIRE(item(withLeader, 0).fragment->lines[0].line->parts.size() == 3);
    const Box gap = placeOf(withLeader, 1);
    const Box dots = found(ink(painted(*withLeader.pages.at(0)), {gap.left + 1, 0, gap.right - 1, 1e4}));
    CHECK(gap.right == 110);
    CHECK(dots.left < gap.left + 12);
    CHECK(dots.right > gap.right - 12);
    CHECK(dots.bottom < baselineOf(withLeader) - 2);

    using enum TabLeader;
    for (const TabLeader leader : {None, Dot, Hyphen, Underscore, MiddleDot, Heavy}) {
        INFO("leader " << static_cast<int>(leader));
        const LayoutState state = laidOut(
            doc(with(only(&ParagraphProps::tabs, std::vector<TabStop>{{pt(150), TabKind::Start, leader}}),
                     p(u"H\tH"))));
        const Box place = placeOf(state, 1);
        const auto shown = ink(painted(*state.pages.at(0)), {place.left + 1, 0, place.right - 1, 1e4});
        CHECK(shown.has_value() == (leader != None));
        if (!shown)
            continue;
        const Box seen = found(shown);
        CHECK(seen.left < place.left + 12);
        CHECK(seen.right > place.right - 12);
        const bool isRaised = leader == Hyphen || leader == MiddleDot;
        CHECK((isRaised ? seen.bottom < baselineOf(state) - 2 : seen.top > baselineOf(state) - 3));
    }

    for (const bool isRight : {false, true}) {
        ParagraphProps props =
            only(&ParagraphProps::tabs, std::vector<TabStop>{{pt(250), TabKind::Bar, TabLeader::None}});
        props.rightToLeft = isRight;
        const LayoutState state = laidOut(doc(with(props, p(u"a\nb"))));
        const double x = isRight ? 10 + 300 - 250 : 10 + 250;
        const Box bar = found(ink(painted(*state.pages.at(0)), {x - 5, 0, x + 5, 1e4}));
        CHECK(std::abs((bar.left + bar.right) / 2 - x) < 1);
        CHECK(std::abs(bar.top - 10) < 0.5);
        const Fragment& fragment = *item(state, 0).fragment;
        CHECK(std::abs(bar.bottom - 10 - toPoints(fragment.lines[1].y + fragment.lines[1].line->height)) <
              0.5);
    }
}

TEST_CASE("paint: grey boxes stand for images and opaque content, and notes show their number") {
    const LayoutState image =
        laidOut(doc(p({obj(Image{{}, 0, 0, pt(60), pt(40), {}, {}, {}, {}}), r(u"H")})));
    const Box box = found(ink(painted(*image.pages.at(0)), placeOf(image, 0)));
    CHECK(std::abs(box.right - box.left - 60) < 1);
    CHECK(std::abs(box.bottom - box.top - 40) < 1);
    CHECK(std::abs(box.bottom - baselineOf(image)) < 1);

    OpaqueBlock chart = opaque();
    chart.xml = ref(OpaqueXml{"<x/>", {}, {}, u"Chart", {}});
    const LayoutState block = laidOut(doc(chart, p()));
    const QImage shown = painted(*block.pages.at(0));
    const Box place = placeOf(block, 0);
    const Box outside = found(ink(shown)), label = found(colored(shown, black));
    for (const auto edge : {&Box::left, &Box::top, &Box::right, &Box::bottom})
        CHECK(std::abs(outside.*edge - place.*edge) < 1);
    CHECK(std::abs((label.top + label.bottom) / 2 - (place.top + place.bottom) / 2) < 5);
    CHECK(label.right - label.left > 30);

    OpaqueInline shape;
    shape.xml = ref(OpaqueXml{"<x/>", {}, {}, u"Shape", {}});
    const LayoutState small = laidOut(doc(p({r(u"H"), obj(shape)})));
    const QImage inlined = painted(*small.pages.at(0));
    CHECK(colored(inlined, black, placeOf(small, 1)));
    CHECK(isClose(inlined.pixel(static_cast<int>((placeOf(small, 1).left + 1.5) * zoom),
                                static_cast<int>((baselineOf(small) - 17) * zoom)),
                  0xFFE6E6E6));

    const LayoutState note =
        laidOut(doc(p({r(u"H"), obj(NoteRef{{2}, false})}), story(StoryKind::Footnote, p(u"note"))));
    const QImage number = painted(*note.pages.at(0));
    CHECK(colored(number, black, placeOf(note, 1)));
    CHECK_FALSE(colored(number, 0xFFE6E6E6, {placeOf(note, 1).left, 0, placeOf(note, 1).right, 12}));
}

TEST_CASE("paint: small capitals are lower than capitals and stand on the same line") {
    RunProps props = underlined(UnderlineStyle::Single);
    props.smallCaps = true;
    const LayoutState state = laidOut(doc(p({r(u"H", props), r(u"\t", props), r(u"h\u00DF", props)})));
    const QImage image = painted(*state.pages.at(0));
    const double baseline = baselineOf(state);
    const auto above = [&](std::size_t index) {
        Box place = placeOf(state, index);
        place.bottom = baseline + 0.5;
        return baseline - found(ink(image, place)).top;
    };
    const double capital = 0.714 * 20; // Noto Sans
    CHECK(std::abs(above(0) - capital) < 0.6);
    CHECK(std::abs(above(2) - capital * 0.8) < 0.6);
    // The line below is straight through all of it.
    const Box large = placeOf(state, 0), small = placeOf(state, 2);
    const Box first = found(ink(image, {large.left, baseline + 1, large.right, 1e4}));
    const Box last = found(ink(image, {small.left, baseline + 1, small.right, 1e4}));
    CHECK(first.top == last.top);
    CHECK(first.bottom == last.bottom);
}

TEST_CASE("paint: stretched letters have another width and the same height at any size") {
    // A face, and one of which bold and italic are imitated. Qt takes outlines from 64 pixels on.
    for (const bool isImitated : {false, true})
        for (const double size : {10.5, 14.0, 20.0, 30.0}) {
            RunProps props = only(&RunProps::size, pt(size));
            props.bold = props.italic = isImitated;
            const auto inkOf = [&](std::uint32_t percent) {
                props.scalePercent = percent;
                return found(ink(painted(*laidOut(doc(p({r(u"HH", props)}))).pages.at(0))));
            };
            CAPTURE(isImitated, size);
            const Box plain = inkOf(100);
            for (const std::uint32_t percent : {50U, 200U, 300U}) {
                CAPTURE(percent);
                const Box seen = inkOf(percent);
                CHECK(std::abs((seen.right - seen.left) - (plain.right - plain.left) * percent / 100) <
                      0.5 + percent / 100.0); // the edges are soft
                CHECK(std::abs(seen.top - plain.top) <= 0.75);
                CHECK(std::abs(seen.bottom - plain.bottom) <= 0.75);
            }
        }
}

TEST_CASE("paint: text whose font is another one here is shaped again") {
    NumberingLevel level;
    level.text = u"%1Ab.";
    level.run = ref(only(&RunProps::verticalPosition, VerticalPosition::Superscript));
    RunProps raised = *level.run;
    raised.smallCaps = true;
    level.run = ref(raised);
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
    props.alignment = Alignment::Justify;
    Document document =
        doc(with(props, p({r(u"office "), r(u"Ab", only(&RunProps::smallCaps, true)),
                           r(u"i", only(&RunProps::scalePercent, 150U)),
                           r(u"2", only(&RunProps::verticalPosition, VerticalPosition::Superscript)),
                           r(u" \u0645\u0631\u062D\u0628\u0627 so ex\u00ADtra\u00ADordi\u00ADnary")})));
    document.numbering = ref(numbering);
    const LayoutState state = laidOut(document, 250);
    REQUIRE(item(state, 0).fragment->lines.size() == 2);
    const Fragment& original = *item(state, 0).fragment;
    REQUIRE(original.content->text[original.lines[0].line->end - 1] == u'\u00AD'); // shows as a hyphen

    // The glyphs of a font that is not here: other numbers, and another checksum.
    PageLayout other = *state.pages.at(0);
    Fragment fragment = *other.items.at(0).fragment;
    for (PlacedLine& placed : fragment.lines) {
        Line line = *placed.line;
        for (LinePart& each : line.parts)
            for (GlyphSpan& span : each.glyphs.visual) {
                span.font.headChecksum += 1;
                std::ranges::fill(span.glyphs, 5U);
            }
        placed.line = ref(line);
    }
    other.items[0].fragment = ref(fragment);
    const QImage expected = painted(*state.pages.at(0)), again = painted(other);
    std::size_t wrong = 0;
    for (int y = 0; y < expected.height(); ++y)
        for (int x = 0; x < expected.width(); ++x)
            wrong += std::abs(qGray(expected.pixel(x, y)) - qGray(again.pixel(x, y))) > 60 ? 1U : 0U;
    CHECK(wrong == 0);
}

// Whether painting one page takes less than so many times as long as another, at 200% on a sharp screen.
// Other programs can only make a time longer, so the shortest one counts, and there are more tries until it
// holds.
bool isPaintedWithin(double most, const PageLayout& page, const PageLayout& other) {
    const auto time = [](const PageLayout& each) {
        constexpr double sharp = 16.0 / 3;
        const auto start = std::chrono::steady_clock::now();
        painted(each, sharp);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    double shortest = 1e9, shortestOther = 1e9;
    for (int i = 0; i < 20; ++i) { // in turns, so that a busy moment meets both
        shortest = std::min(shortest, time(page));
        shortestOther = std::min(shortestOther, time(other));
        if (i >= 2 && shortest < most * shortestOther)
            return true;
    }
    UNSCOPED_INFO(shortest << " ms, and the other " << shortestOther << " ms");
    return false;
}

TEST_CASE("paint: a page full of waves takes not much longer than one full of dashes") {
    // Against the same page on the same machine, however slow that is. Waves take 2 and 6 times as long as
    // dashes; as one line for each stretch, they took 60 and 300 times as long.
    constexpr double most = 25;
    const auto pageOf = [](const std::vector<Block>& all) {
        return laidOut(withBody(doc(p()), Numberer(1).list(BlockList(all))), 450, 1200).pages.at(0);
    };
    const auto boxes = [&pageOf](BorderStyle style) {
        ParagraphProps props;
        props.borderTop = props.borderBottom = props.borderStart = props.borderEnd =
            Border{style, 4, pt(1), {}};
        std::vector<Block> all;
        for (int i = 0; i < 30; ++i) {
            props.indentStart = pt(i % 2); // so that no two share a box
            all.push_back(block(with(props, p({r(u"Text", only(&RunProps::size, pt(11)))}))));
        }
        return pageOf(all);
    };
    const auto lines = [&pageOf](UnderlineStyle style) {
        RunProps props = only(&RunProps::size, pt(11));
        props.underline = Underline{style, {}};
        return pageOf(std::vector<Block>(30, block(p({r(std::u16string(78, u'x'), props)}))));
    };
    CHECK(isPaintedWithin(most, *boxes(BorderStyle::Wave), *boxes(BorderStyle::Dashed)));
    CHECK(isPaintedWithin(most, *lines(UnderlineStyle::Wave), *lines(UnderlineStyle::Dashed)));
}

TEST_CASE("paint: only the lines in an area") {
    // The lines are too low for their text, which reaches into the others.
    const LayoutState state =
        laidOut(doc(with(only(&ParagraphProps::lineSpacing, LineSpacing{LineSpacingRule::Exactly, pt(12)}),
                         p(u"Hop\nHop\nHop"))));
    const QImage whole = painted(*state.pages.at(0));
    const Emu height = item(state, 0).fragment->lines[0].line->height;
    const Rect area{0, pt(10) + height, pt(30), height};
    const QImage some = painted(*state.pages.at(0), zoom, {area});
    const Box seen = found(ink(some));
    const Box in = boxOf(area);
    CHECK(seen.top >= in.top - 0.5);
    CHECK(seen.bottom <= in.bottom + 0.5);
    CHECK(seen.right <= 30.5);
    for (int y = static_cast<int>(in.top * zoom) + 1; y < static_cast<int>(in.bottom * zoom); ++y)
        for (int x = 0; x < 30 * zoom - 1; ++x)
            if (some.pixel(x, y) != whole.pixel(x, y))
                FAIL("different at " << x << ", " << y);
}

TEST_CASE("paint: the changed area of a page is enough to bring its picture up to date") {
    const auto text = [](Piece second) {
        return *laidOut(doc(p(u"One"), p({std::move(second)}), p(u"g\u0302j Three"), p(u"Four"))).pages.at(0);
    };
    const PageLayout before = text(r(u"Two\nlines"));
    CHECK_FALSE(changedArea(before, before));
    CHECK_FALSE(changedArea(before, text(r(u"Two\nlines"))));

    // One letter: not the last paragraph.
    const PageLayout typed = text(r(u"Two\nlinex"));
    const Rect area = found(changedArea(before, typed));
    CHECK(area.x == 0);
    CHECK(area.width == before.width);
    CHECK(area.y <= before.items.at(1).origin.y);
    CHECK(area.y + area.height >= before.items.at(2).origin.y);
    CHECK(area.y + area.height < before.items.at(3).origin.y + before.items.at(3).fragment->lines[0].y +
                                     2 * before.items.at(3).fragment->lines[0].line->height);

    // A border far above its text, which is all that changes.
    const auto topped = [](bool isRed) {
        Border high{BorderStyle::Single, 16, pt(31), isRed ? redText : Color{}};
        return *laidOut(doc(p(u"One"), with(only(&ParagraphProps::borderTop, high),
                                            p({r(u"Two", only(&RunProps::size, pt(8)))}))))
                    .pages.at(0);
    };
    const Rect redrawn = found(changedArea(topped(false), topped(true)));
    const PlacedFragment bordered = topped(true).items.at(1);
    CHECK(redrawn.y <= bordered.origin.y + found(bordered.fragment->box).rect.y);

    const auto framed = [](std::optional<Shading> shading) { // the box of the first two, or of the second
        ParagraphProps props = boxed();
        props.borderTop = line(BorderStyle::Triple);
        props.shading = shading;
        return *laidOut(doc(with(props, p(u"One")), with(props, p(u"Two\nlines")), p(u"Three"))).pages.at(0);
    };
    for (const PageLayout& after :
         {typed, text(r(u"One line")), text(r(u"Two\nlines", only(&RunProps::color, redText))),
          text(r(u"Larger", only(&RunProps::size, pt(40)))), *laidOut(doc(p(u"One"))).pages.at(0),
          framed(filled()), framed({})}) {
        const Rect changed = found(changedArea(before, after));
        QImage image = painted(before);
        QPainter painter(&image);
        painter.scale(zoom, zoom);
        const auto pixels = [](Emu length) { return toPoints(length) * zoom; };
        // Whole pixels, as the canvas does it.
        const QRect whole =
            QRectF(0, pixels(changed.y), pixels(changed.width), pixels(changed.height)).toAlignedRect();
        const Rect exact{fromPoints(static_cast<double>(whole.x()) / zoom),
                         fromPoints(static_cast<double>(whole.y()) / zoom),
                         fromPoints(static_cast<double>(whole.width()) / zoom),
                         fromPoints(static_cast<double>(whole.height()) / zoom)};
        painter.fillRect(
            QRectF(toPoints(exact.x), toPoints(exact.y), toPoints(exact.width), toPoints(exact.height)),
            Qt::white);
        PagePainter().paint(painter, after, {exact});
        painter.end();
        CHECK(image == painted(after));
    }
}

TEST_CASE("paint: a font with a senseless height does not blow up the line") {
    // FreeType gives this font of bitmaps 24 times its size. Elsewhere another font stands in for it.
    const RunProps emoji = only(&RunProps::fontAscii, u"Apple Color Emoji");
    const LayoutState state = laidOut(doc(p({r(u"a\U0001F600", emoji)})));
    CHECK(item(state, 0).fragment->lines.at(0).line->height < pt(40));
}

TEST_CASE("paint: documents with all kinds of content, and lengths that make no sense") {
    const LayoutState state = laidOut(everything());
    for (const Ref<PageLayout>& page : state.pages)
        CHECK(ink(painted(*page)));

    constexpr Emu huge = 1'000'000'000'000'000'000;
    RunProps wild = only(&RunProps::size, huge);
    wild.raise = -(huge);
    wild.underline = Underline{UnderlineStyle::Wave, {}};
    ParagraphProps props = only(&ParagraphProps::tabs, std::vector<TabStop>{{huge, TabKind::Bar, {}}});
    props.indentStart = -(huge);
    const LayoutState strange = laidOut(doc(with(
        props, p({r(u"a\tb", wild), obj(Image{{}, 0, 0, -5, huge, {}, {}, {}, {}}), r(u"\u05D0", wild)}))));
    for (const Ref<PageLayout>& page : strange.pages)
        painted(*page, 1);
}
