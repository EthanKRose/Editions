#include "platform/image_decoder.h"
#include "platform/image_source.h"
#include "platform/page_painter.h"
#include "platform/placed_images.h"

#include "layout/page_builder.h"
#include "support/fake_shaper.h"
#include "support/floats.h"
#include "support/headers.h"
#include "support/pages.h"
#include "support/pictures.h"
#include "support/tables.h"

#include <QColor>
#include <QImage>
#include <QPainter>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Pictures beside, in front of and behind the text of a page, one pixel for a point.

using namespace de;
using namespace de::test;

namespace {

class AtOnce : public ImageSource {
public:
    Answer find(const Image& image, QSize pixels) override {
        return {decodeImage(image.blob.bytes(), pixels), false};
    }
};

// 40 by 40 in one color. The column begins at (10, 10).
Image square(Qt::GlobalColor color, WrapMode wrap, double x, double y, std::uint32_t order = 0) {
    QImage pixels(4, 4, QImage::Format_RGB32);
    pixels.fill(color);
    Image result = imageOf(pixels);
    FloatLayout layout = floated(40, 40, wrap, x, y).layout.value_or(FloatLayout());
    layout.stackOrder = order;
    result.layout = layout;
    result.width = result.height = pt(40);
    return result;
}

LayoutState pagesOf(Document document) {
    document.finalSection = ref(section(300, 200));
    FakeShaper shaper;
    return layoutAll(document, computeDerivedData(document), shaper);
}
QColor colorAt(const LayoutState& state, int x, int y) {
    QImage image(300, 200, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    AtOnce source;
    PaintOptions options;
    options.images = &source;
    PagePainter().paint(painter, *state.pages.at(0), options);
    return image.pixelColor(x, y);
}
std::optional<Position> found(const LayoutState& state, double x, double y, bool isThroughText = false) {
    const auto image = imageAt(*state.pages.at(0), {pt(x), pt(y)}, isThroughText,
                               [](const PlacedImage& each) { return each.at; });
    return image ? image->at : std::nullopt;
}

} // namespace

TEST_CASE("paint: pictures lie over one another by their order, and those behind the text under it") {
    ParagraphProps grey;
    grey.shading = filled(0x808080);
    const LayoutState state =
        pagesOf(doc(with(grey, p({obj(square(Qt::red, WrapMode::InFront, 20, 0, 5)),
                                  obj(square(Qt::blue, WrapMode::InFront, 40, 0, 2)),
                                  obj(square(Qt::green, WrapMode::Behind, 100, 0, 9)), r(u"\n\nx")}))));
    CHECK(colorAt(state, 35, 20) == QColor(Qt::red));
    CHECK(colorAt(state, 60, 20) == QColor(Qt::red)); // over the blue one
    CHECK(colorAt(state, 80, 20) == QColor(Qt::blue));
    CHECK(colorAt(state, 130, 20) == QColor(0x80, 0x80, 0x80)); // the paragraph covers the green one
    CHECK(colorAt(state, 130, 45) == QColor(Qt::green));        // which is higher

    // From the lowest one to the front, and clicks find the one that shows.
    const std::vector<PlacedImage> all = placedImages(*state.pages.at(0));
    REQUIRE(all.size() == 3);
    CHECK(all[0].at == Position{{1}, 2});
    CHECK(all[1].at == Position{{1}, 1});
    CHECK(all[2].at == Position{{1}, 0});
    CHECK(found(state, 60, 20) == Position{{1}, 0});
    CHECK(found(state, 80, 20) == Position{{1}, 1});
    CHECK_FALSE(found(state, 130, 20)); // on the line, but through it
    CHECK(found(state, 130, 20, true) == Position{{1}, 2});
    CHECK_FALSE(found(state, 200, 20));
}

TEST_CASE("paint: text has the clicks before a picture behind it, and one in the line before both") {
    Image line = square(Qt::red, WrapMode::Behind, 0, 0);
    line.layout.reset();
    const LayoutState state =
        pagesOf(doc(p({obj(square(Qt::green, WrapMode::Behind, 0, 0)), r(u"ab cd"), obj(line)})));
    const double y = 45; // the line is as high as the picture in it
    CHECK_FALSE(found(state, 12, y));
    CHECK_FALSE(found(state, 22, y)); // on the space
    CHECK(found(state, 45, y) == Position{{1}, 6});
    CHECK(colorAt(state, 45, 30) == QColor(Qt::red)); // 35 to 75
    CHECK(colorAt(state, 32, 30) == QColor(Qt::green));

    // A line has its whole column, also without letters. The first two are over the picture.
    ParagraphProps props;
    props.indentStart = pt(20);
    const LayoutState low =
        pagesOf(doc(p({obj(square(Qt::green, WrapMode::Behind, 0, 0))}), with(props, p(u"ab"))));
    const PageLayout& page = *low.pages.at(0);
    const PlacedFragment& last = page.items.at(1);
    const double second = toPoints(last.origin.y),
                 end = second + toPoints(last.fragment->lines.at(0).line->height);
    REQUIRE(end < 48);
    for (const double at : {second - 2, second + 2, end - 2}) {
        CHECK_FALSE(found(low, 12, at));
        CHECK_FALSE(found(low, 48, at));
        CHECK(found(low, 12, at, true) == Position{{1}, 0}); // that looks through the text
    }
    CHECK(found(low, 12, end + 1) == Position{{1}, 0});
}

TEST_CASE("paint: the place that a picture has on the page can be given to it") {
    // One in the second line, in the body and in a cell.
    Image line = square(Qt::red, WrapMode::Square, 0, 0);
    line.layout.reset();
    ParagraphProps props;
    props.spaceBefore = pt(7);
    props.indentStart = pt(12);
    const auto documentWith = [&props](const Image& image, bool isInCell) {
        const Paragraph text = with(props, p({r(u"one\ntwo "), obj(image)}));
        return isInCell ? doc(p(u"x"), tableOf({}, {80, 150}, row(cell(p(u"y")), cell(text))), p())
                        : doc(p(u"x"), text);
    };
    for (const bool isInCell : {false, true}) {
        const LayoutState before = pagesOf(documentWith(line, isInCell));
        const PlacedImage old = placedImages(*before.pages.at(0)).at(0);
        for (const Point corner : {Point{old.rect.x, old.rect.y}, Point{pt(120), pt(60)}}) {
            const Point offset = old.offsetOf(corner);
            Image floating = line;
            FloatLayout layout;
            layout.wrap = WrapMode::InFront;
            layout.horizontal.offset = offset.x;
            layout.vertical.offset = offset.y;
            floating.layout = layout;
            const LayoutState after = pagesOf(documentWith(floating, isInCell));
            const PlacedImage now = placedImages(*after.pages.at(0)).at(0);
            CHECK(now.rect == Rect{corner.x, corner.y, pt(40), pt(40)});
            CHECK(now.from == old.from);
        }
    }
}

TEST_CASE("paint: pages with other pictures beside the text differ where these are") {
    const auto pageWith = [](double y) {
        return pagesOf(doc(p({obj(square(Qt::red, WrapMode::InFront, 0, y)), r(u"x")}))).pages.at(0);
    };
    const Rect area = changedArea(*pageWith(50), *pageWith(60)).value_or(Rect());
    CHECK(area.y <= pt(60));
    CHECK(area.y + area.height >= pt(110));
    CHECK(area.y + area.height < pt(130));
    CHECK_FALSE(changedArea(*pageWith(50), *pageWith(50)));
}

TEST_CASE("paint: a picture beside the text of a header is on its page, and one in a low cell is cut off") {
    Document document =
        doc(p(), story(StoryKind::Header, p({obj(square(Qt::red, WrapMode::Square, 50, 30))})));
    SectionProps props = section(300, 200);
    props.headerDefault = StoryId{2};
    document.finalSection = ref(props);
    FakeShaper shaper;
    const LayoutState headed = layoutAll(document, computeDerivedData(document), shaper);
    const std::vector<PlacedImage> all = placedImages(*headed.pages.at(0));
    REQUIRE(all.size() == 1);
    CHECK(all[0].region == RegionKind::Header);
    const auto middle = [](const Rect& rect) {
        return std::pair(static_cast<int>(toPoints(rect.x + rect.width / 2)),
                         static_cast<int>(toPoints(rect.y + rect.height / 2)));
    };
    CHECK(colorAt(headed, middle(all[0].rect).first, middle(all[0].rect).second) == QColor(Qt::red));

    Row low = with(rowHeight(20, HeightRule::Exactly),
                   row(cell(p({obj(square(Qt::red, WrapMode::Square, 0, 0)), r(u"a")}))));
    const LayoutState state = pagesOf(doc(tableOf({}, {120}, low), p()));
    const PlacedImage placed = placedImages(*state.pages.at(0)).at(0);
    CHECK(placed.shown.height <= pt(20));
    CHECK(colorAt(state, 30, 20) == QColor(Qt::red));
    CHECK(colorAt(state, 30, 40) == QColor(Qt::white));
}
