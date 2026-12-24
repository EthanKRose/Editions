#include "platform/image_painter.h"
#include "platform/image_source.h"
#include "platform/page_painter.h"
#include "platform/placed_images.h"

#include "layout/page_builder.h"
#include "platform/image_decoder.h"
#include "support/fake_shaper.h"
#include "support/headers.h"
#include "support/pages.h"
#include "support/pictures.h"
#include "support/tables.h"

#include <QColor>
#include <QImage>
#include <QPainter>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Pictures on pages. The documents have no text, so no fonts matter. An image has `zoom` pixels for a point.

using namespace de;
using namespace de::test;

namespace {

constexpr int zoom = 4;

// Decodes at once, and remembers for what it was asked.
class AtOnce : public ImageSource {
public:
    Answer find(const Image& image, QSize pixels) override {
        asked.push_back(pixels);
        const QImage found = decodeImage(image.blob.bytes(), isWhole ? QSize(10'000, 10'000) : pixels);
        return {found, found.isNull()};
    }
    std::vector<QSize> asked;
    bool isWhole = false;
};
// Has a picture of just the size that it is asked for, in which no two neighbours among the rows or the
// columns are alike.
class Lines : public ImageSource {
public:
    Answer find(const Image& /*image*/, QSize pixels) override {
        shown = QImage(pixels, QImage::Format_RGB32);
        for (int y = 0; y < shown.height(); ++y)
            for (int x = 0; x < shown.width(); ++x)
                shown.setPixel(x, y, qRgb(x % 200, y % 200, 100));
        return {shown, false};
    }
    QImage shown;
};
// Never has any.
class NotYet : public ImageSource {
public:
    Answer find(const Image& /*image*/, QSize /*pixels*/) override { return {}; }
};

LayoutState pagesOf(Document document, SectionProps section) {
    document.finalSection = ref(std::move(section));
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}
LayoutState pagesOf(Document document) { return pagesOf(std::move(document), section(300, 200)); }

QImage painted(const PageLayout& page, ImageSource* source, std::optional<Rect> area = {},
               double scale = zoom) {
    QImage image(static_cast<int>(std::ceil(toPoints(page.width) * scale)),
                 static_cast<int>(std::ceil(toPoints(page.height) * scale)), QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.scale(scale, scale);
    PaintOptions options;
    options.area = area;
    options.images = source;
    PagePainter().paint(painter, page, options);
    return image;
}
QColor at(const QImage& image, double x, double y) { // in points
    return image.pixelColor(static_cast<int>(x * zoom), static_cast<int>(y * zoom));
}
// The colors in the middle of the quarters of this place, by their first letters.
std::string quartersAt(const QImage& image, const Rect& rect) {
    std::string result;
    for (const double down : {0.25, 0.75})
        for (const double right : {0.25, 0.75}) {
            const QColor color = at(image, toPoints(rect.x) + toPoints(rect.width) * right,
                                    toPoints(rect.y) + toPoints(rect.height) * down);
            result += color == QColor(Qt::red)      ? 'r'
                      : color == QColor(Qt::green)  ? 'g'
                      : color == QColor(Qt::blue)   ? 'b'
                      : color == QColor(Qt::yellow) ? 'y'
                      : color == QColor(Qt::white)  ? '-'
                                                    : '?';
        }
    return result;
}
PlacedImage onlyOne(const LayoutState& state) {
    const std::vector<PlacedImage> all = placedImages(*state.pages.at(0));
    REQUIRE(all.size() == 1);
    return all.front();
}

} // namespace

TEST_CASE("paint: a picture is where the layout has its place", "[pictures]") {
    const Image image = imageOf(quarters(60, 40));
    AtOnce source;
    SECTION("in the text") {
        const LayoutState state = pagesOf(doc(p(), p({obj(image)})));
        const PlacedImage placed = onlyOne(state);
        CHECK(placed.rect.x == pt(10));
        CHECK((placed.rect.width == pt(60) && placed.rect.height == pt(40)));
        CHECK(quartersAt(painted(*state.pages.at(0), &source), placed.rect) == "rgby");
        CHECK(source.asked == std::vector<QSize>{QSize(240, 160)});
    }
    SECTION("in a cell") {
        Table grid = table(row(cell(p()), cell(p({obj(image)}))));
        grid.grid.assign(2, pt(120));
        grid.props = ref(only(&TableProps::fixedLayout, true));
        const LayoutState state = pagesOf(doc(grid, p()));
        const PlacedImage placed = onlyOne(state);
        CHECK(placed.rect.x > pt(125));
        CHECK(quartersAt(painted(*state.pages.at(0), &source), placed.rect) == "rgby");
    }
    SECTION("in a header and a footer") {
        SectionProps both = section(300, 200);
        both.marginTop = both.marginBottom = pt(20);
        both.marginHeader = both.marginFooter = pt(5);
        both.headerDefault = StoryId{2};
        both.footerDefault = StoryId{3};
        const LayoutState state = pagesOf(
            doc(p(), story(StoryKind::Header, p({obj(image)})), story(StoryKind::Footer, p({obj(image)}))),
            both);
        const std::vector<PlacedImage> placed = placedImages(*state.pages.at(0));
        REQUIRE(placed.size() == 2);
        CHECK((placed[0].region == RegionKind::Header && placed[1].region == RegionKind::Footer));
        const QImage shown = painted(*state.pages.at(0), &source);
        CHECK(quartersAt(shown, placed[0].rect) == "rgby");
        CHECK(quartersAt(shown, placed[1].rect) == "rgby");
    }
    SECTION("one that floats, at its anchor") {
        Image floating = image;
        floating.layout = FloatLayout();
        const LayoutState state = pagesOf(doc(p({obj(floating)})));
        CHECK(quartersAt(painted(*state.pages.at(0), &source), onlyOne(state).rect) == "rgby");
    }
}

TEST_CASE("paint: pictures know their place in the text", "[pictures]") {
    const Image image = imageOf(quarters(20, 20));
    Paragraph hiddenBefore = p({r(u"ab", only(&RunProps::hidden, true)), obj(image), r(u"c"), obj(image)});
    const LayoutState state =
        pagesOf(doc(hiddenBefore, p({field(FieldKind::Unknown, u" INCLUDEPICTURE x ", {}, u"")})));
    const std::vector<PlacedImage> placed = placedImages(*state.pages.at(0));
    REQUIRE(placed.size() == 2);
    CHECK(placed[0].at == Position{{1}, 2});
    CHECK(placed[1].at == Position{{1}, 4});
    CHECK(placed[1].rect.x == placed[0].rect.x + placed[0].rect.width + pt(5));

    Field shows;
    shows.spec.kind = FieldKind::Unknown;
    shows.cached = slice({obj(image)});
    const LayoutState inField = pagesOf(doc(p({obj(shows), obj(image)})));
    const std::vector<PlacedImage> both = placedImages(*inField.pages.at(0));
    REQUIRE(both.size() == 2);
    CHECK_FALSE(both[0].at); // and not the place of the one behind it
    CHECK(both[1].at == Position{{1}, 1});
}

TEST_CASE("paint: what is cut off from a picture does not show", "[pictures]") {
    Row low = row(cell(p({obj(imageOf(quarters(60, 80)))})));
    RowProps props;
    props.height = pt(40);
    props.heightRule = HeightRule::Exactly;
    low.props = ref(props);
    Table grid = table(low);
    grid.grid.assign(1, pt(120));
    const LayoutState state = pagesOf(doc(grid, p()));
    const PlacedImage placed = onlyOne(state);
    CHECK(placed.rect.height == pt(80));
    CHECK(placed.shown.height <= pt(40));
    AtOnce source;
    CHECK(quartersAt(painted(*state.pages.at(0), &source), placed.rect) == "rg--");
}

TEST_CASE("paint: pixels are not mixed, wherever the picture begins", "[pictures]") {
    QImage dots(40, 40, QImage::Format_RGB32);
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x)
            dots.setPixel(x, y, (x + y) % 2 == 0 ? 0xFF000000 : 0xFFFFFFFF);
    Image image = imageOf(dots);
    image.width = image.height = pt(10); // one pixel each
    SectionProps odd = section(300, 200);
    odd.marginLeft = pt(10.13);
    odd.marginTop = pt(10.09);
    const LayoutState state = pagesOf(doc(p({obj(image)})), odd);
    AtOnce source;
    const QImage shown = painted(*state.pages.at(0), &source);
    const Rect place = onlyOne(state).rect;
    const QPoint corner(qRound(toPoints(place.x) * zoom), qRound(toPoints(place.y) * zoom));
    CHECK(shown.copy(QRect(corner, dots.size())) == dots);
    CHECK(shown.pixelColor(corner - QPoint(1, 0)) == QColor(Qt::white));
}

TEST_CASE("paint: each row and column of a picture shows once, wherever it begins", "[pictures]") {
    for (const double screen : {1.0, 1.25, 1.5, 1.75, 2.0})
        for (int step = 0; step < 24; ++step) {
            const double scale = screen * 96 / 72;
            CAPTURE(screen, step);
            SectionProps odd = section(300, 200);
            odd.marginLeft = pt(10 + step / 11.0);
            odd.marginTop = pt(10 + step / 13.0);
            const auto placeOf = [scale](const LayoutState& state) {
                const Rect rect = onlyOne(state).rect;
                return pixelsOf({toPoints(rect.x) * scale, toPoints(rect.y) * scale,
                                 toPoints(rect.width) * scale, toPoints(rect.height) * scale});
            };

            // As many pixels as it has on the page.
            QImage dots(41, 37, QImage::Format_RGB32);
            for (int y = 0; y < dots.height(); ++y)
                for (int x = 0; x < dots.width(); ++x)
                    dots.setPixel(x, y, (x + y) % 2 == 0 ? 0xFF000000 : 0xFFFFFFFF);
            Image fitting = imageOf(dots);
            fitting.width = pt(dots.width() / scale);
            fitting.height = pt(dots.height() / scale);
            const LayoutState fits = pagesOf(doc(p({obj(fitting)})), odd);
            AtOnce decoder;
            CHECK(painted(*fits.pages.at(0), &decoder, {}, scale).copy(placeOf(fits)) == dots);

            // More pixels than that, so that it is made smaller, and any size on the page.
            Image large = fitting;
            large.width = pt(30 + step / 7.0);
            large.height = pt(25 + step / 9.0);
            Lines lines;
            const LayoutState whole = pagesOf(doc(p({obj(large)})), odd);
            const QImage all = painted(*whole.pages.at(0), &lines, {}, scale);
            CHECK(lines.shown.size() == placeOf(whole).size());
            CHECK(all.copy(placeOf(whole)) == lines.shown);

            large.crop = {20'000, 10'000, 30'000, 15'000};
            const LayoutState cropped = pagesOf(doc(p({obj(large)})), odd);
            const QImage some = painted(*cropped.pages.at(0), &lines, {}, scale).copy(placeOf(cropped));
            const QRgb first = some.pixel(0, 0);
            CHECK(some == lines.shown.copy({QPoint(qRed(first), qGreen(first)), some.size()}));
        }
}

TEST_CASE("paint: a picture and its grey box take the same whole pixels", "[pictures]") {
    // Three beside each other, which begin and end between two pixels.
    QImage red(200, 150, QImage::Format_RGB32);
    red.fill(Qt::red);
    NotYet notYet;
    AtOnce exact, whole;
    whole.isWhole = true;
    for (const double scale : {1.25, 1.5, 1.75, 2.2, 5.0 / 3})
        for (int step = 0; step < 24; ++step) {
            CAPTURE(scale, step);
            std::vector<Piece> pieces;
            for (int i = 0; i < 3; ++i) {
                Image image = imageOf(red);
                image.width = pt(20 + (step + i) / 8.0);
                image.height = pt(15 + step / 7.0);
                if (i == 1)
                    image.crop.left = 30'000;
                pieces.push_back(obj(image));
            }
            const LayoutState state = pagesOf(doc(p(pieces)));
            const PageLayout& page = *state.pages.at(0);
            const QImage grey = painted(page, &notYet, {}, scale);
            for (AtOnce* source : {&exact, &whole}) {
                const QImage shown = painted(page, source, {}, scale);
                std::size_t reds = 0, others = 0;
                for (int y = 0; y < shown.height(); ++y)
                    for (int x = 0; x < shown.width(); ++x) {
                        const bool isPlace = grey.pixelColor(x, y) != QColor(Qt::white);
                        reds += isPlace ? 1U : 0U;
                        others += shown.pixelColor(x, y) != QColor(isPlace ? Qt::red : Qt::white) ? 1U : 0U;
                    }
                CHECK(reds > 0);
                CHECK(others == 0);
            }
        }
}

TEST_CASE("paint: a picture of another size fills its place", "[pictures]") {
    const LayoutState state = pagesOf(doc(p({obj(imageOf(quarters(60, 40)))})));
    AtOnce source;
    source.isWhole = true;
    const Rect place = onlyOne(state).rect;
    const QImage shown = painted(*state.pages.at(0), &source);
    CHECK(quartersAt(shown, place) == "rgby");
    CHECK(at(shown, 10.5, toPoints(place.y) + 0.5) == QColor(Qt::red));
    CHECK(at(shown, 69.5, toPoints(place.y) + 39.5) == QColor(Qt::yellow));
    CHECK(at(shown, 70.5, toPoints(place.y) + 39.5) == QColor(Qt::white));
}

TEST_CASE("paint: a crop", "[pictures]") {
    const auto shown = [](Crop crop, AtOnce& source) {
        Image image = imageOf(quarters(80, 80));
        image.crop = crop;
        const LayoutState state = pagesOf(doc(p({obj(std::move(image))})));
        return quartersAt(painted(*state.pages.at(0), &source), onlyOne(state).rect);
    };
    AtOnce source;
    CHECK(shown({50'000, 0, 0, 0}, source) == "ggyy");
    CHECK(source.asked == std::vector<QSize>{QSize(640, 320)}); // the half that shows is as sharp as ever
    CHECK(shown({0, 50'000, 0, 0}, source) == "byby");
    CHECK(shown({0, 0, 50'000, 50'000}, source) == "rrrr");
    CHECK(shown({-100'000, 0, 0, 0}, source) == "-?-?"); // space to the left; the middle is a corner
    source.isWhole = true;
    CHECK(shown({50'000, 0, 0, 0}, source) == "ggyy");
    CHECK(shown({0, -100'000, -100'000, 0}, source) == "--?-");
    source.asked.clear();
    CHECK(shown({60'000, 0, 60'000, 0}, source) == "????"); // nothing is left: a grey box
    CHECK(shown({-2'000'000'000, 0, -2'000'000'000, 0}, source) == "----");
    CHECK(shown({99'999, 99'999, 0, 0}, source) == "yyyy");
    for (const QSize& size : source.asked)
        CHECK((size.width() > 0 && size.width() <= 1'000'000 && size.height() <= 1'000'000));
}

TEST_CASE("paint: one sees through a picture", "[pictures]") {
    QImage glass(60, 40, QImage::Format_ARGB32);
    glass.fill(Qt::transparent);
    for (int y = 0; y < 40; ++y)
        for (int x = 30; x < 60; ++x)
            glass.setPixelColor(x, y, QColor(0, 0, 0, 128));
    ParagraphProps yellow;
    yellow.shading = filled(0xFFFF00);
    const LayoutState state = pagesOf(doc(with(yellow, p({obj(imageOf(glass))}))));
    AtOnce source;
    const QImage shown = painted(*state.pages.at(0), &source);
    const double y = toPoints(onlyOne(state).rect.y) + 20;
    CHECK(at(shown, 20, y) == QColor(Qt::yellow));
    CHECK(std::abs(at(shown, 60, y).red() - 127) < 3);
}

TEST_CASE("paint: a picture that is not there yet is a grey box, a damaged one has a sign in it",
          "[pictures]") {
    const Image damaged = imageOf(bytesOf("no picture"), 60, 40);
    const auto colorsIn = [](const LayoutState& state, ImageSource* source) {
        const Rect place = onlyOne(state).rect;
        const QImage shown = painted(*state.pages.at(0), source);
        std::vector<QRgb> result;
        for (int y = 8; y < 4 * 38; ++y)
            for (int x = 8; x < 4 * 58; ++x)
                if (const QRgb color =
                        at(shown, toPoints(place.x) + x / 4.0, toPoints(place.y) + y / 4.0).rgb();
                    std::ranges::find(result, color) == result.end())
                    result.push_back(color);
        return result;
    };
    const LayoutState state = pagesOf(doc(p({obj(damaged)})));
    NotYet notYet;
    AtOnce source;
    CHECK(colorsIn(state, nullptr) == std::vector<QRgb>{0xFFE6E6E6});
    CHECK(colorsIn(state, &notYet) == std::vector<QRgb>{0xFFE6E6E6});
    CHECK(colorsIn(state, &source).size() > 1);
    for (const double side : {0.01, 1.0, 8.0}) { // where there is little room
        Image tiny = damaged;
        tiny.width = tiny.height = pt(side);
        painted(*pagesOf(doc(p({obj(tiny)}))).pages.at(0), &source);
    }
}

TEST_CASE("paint: only pictures in the area are asked for", "[pictures]") {
    const Image image = imageOf(quarters(60, 40));
    const LayoutState state = pagesOf(doc(p({obj(image), obj(image)}), p({obj(image)})));
    AtOnce source;
    const PageLayout& page = *state.pages.at(0);
    painted(page, &source, Rect{pt(15), pt(15), pt(20), pt(10)});
    CHECK(source.asked.size() == 1);
    const QImage whole = painted(page, &source);
    CHECK(source.asked.size() == 4);
    // A part looks as it does in the whole.
    const QImage part = painted(page, &source, Rect{pt(15), pt(15), pt(20), pt(10)});
    CHECK(part.copy(60, 60, 80, 40) == whole.copy(60, 60, 80, 40));
}
