#include "layout/page_builder.h"
#include "platform/page_painter.h"
#include "platform/qt_text_shaper.h"
#include "support/carets.h"
#include "support/headers.h"
#include "support/tables.h"

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QRectF>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>
#include <string>
#include <utility>

// Tables on images of four pixels for a point; the body begins at 10, 10.

using namespace de;
using namespace de::test;

namespace {

constexpr QRgb black = 0xFF000000, white = 0xFFFFFFFF, yellow = 0xFFFFFF00, navy = 0xFF000080;

PageLayout pageOf(Table table, double fontSize = 10) {
    Document document = doc(std::move(table), p());
    StyleSheet sheet;
    RunProps run;
    run.fontAscii = run.fontHighAnsi = u"Noto Sans";
    run.size = pt(fontSize);
    sheet.defaultRun = ref(run);
    document.styles = ref(sheet);
    document.finalSection = ref(section(200, 150));
    const auto shaper = makeQtTextShaper();
    return *layoutAll(document, computeDerivedData(document), *shaper).pages.at(0);
}

QImage painted(const PageLayout& page, double scale = 4) {
    QImage image(static_cast<int>(std::ceil(toPoints(page.width) * scale)),
                 static_cast<int>(std::ceil(toPoints(page.height) * scale)), QImage::Format_RGB32);
    image.fill(white);
    QPainter painter(&image);
    painter.scale(scale, scale);
    PagePainter().paint(painter, page);
    return image;
}
QRgb at(const QImage& image, double x, double y, double scale = 4) {
    return image.pixel(static_cast<int>(std::lround(x * scale)), static_cast<int>(std::lround(y * scale)));
}
bool has(const QImage& image, QRgb color, const QRect& in) { // in points
    for (int y = in.top() * 4; y < (in.bottom() + 1) * 4; ++y)
        for (int x = in.left() * 4; x < (in.right() + 1) * 4; ++x)
            if (image.pixel(x, y) == color)
                return true;
    return false;
}
CellProps shaded(std::uint32_t rgb) { return only(&CellProps::shading, filled(rgb)); }

} // namespace

TEST_CASE("paint: a line stands between columns if the section says so") {
    SectionProps props = section(100, 50);
    props.columnCount = 2;
    props.columnSpacing = pt(20);
    // An empty line behind a break: nothing else shows.
    const Document document = doc(p({obj(Break{BreakKind::Column})}), p());
    const auto shaper = makeQtTextShaper();
    for (const bool isShown : {true, false}) {
        INFO("shown: " << isShown);
        props.columnSeparator = isShown;
        const Document next = inSection(document, props);
        const QImage image = painted(*layoutAll(next, computeDerivedData(next), *shaper).pages.at(0), 8);
        CHECK(at(image, 60, 9, 8) == white); // above the body
        CHECK((at(image, 60, 12, 8) == black) == isShown);
        CHECK(at(image, 58, 12, 8) == white);
        CHECK(at(image, 62, 12, 8) == white);
    }
}

TEST_CASE("paint: cells have their shading and borders") {
    const RowProps high = rowHeight(20);
    const PageLayout page =
        pageOf(tableOf(ruled(2), {50, 60}, with(high, row(with(shaded(0xFFFF00), cell(p())), cell(p()))),
                       with(high, row(cell(p()), cell(p())))));
    const QImage image = painted(page);
    CHECK(at(image, 35, 20) == yellow);
    CHECK(at(image, 58, 20) == yellow);
    CHECK(at(image, 62, 20) == white);
    CHECK(at(image, 35, 35) == white);
    // Borders of two points on the edges of the columns, 60, and at the top of the rows, 10 and 30.
    CHECK(at(image, 60, 20) == black);
    CHECK(at(image, 59.25, 20) == black);
    CHECK(at(image, 60.75, 20) == black);
    CHECK(at(image, 35, 11) == black);
    CHECK(at(image, 35, 31) == black);
    CHECK(at(image, 35, 51) == black);
    CHECK(at(image, 35, 52.5) == white);
}

TEST_CASE("paint: the borders of a table meet at its corners at any zoom") {
    for (const double width : {0.5, 1.0, 2.25})
        for (const double scale : {1.0, 1.1, 1.5, 2.0, 3.3}) {
            CAPTURE(width, scale);
            const PageLayout page =
                pageOf(tableOf(ruled(width), {50.3, 40.9}, with(rowHeight(20.7), row(cell(p()), cell(p()))),
                               with(rowHeight(20.7), row(cell(p()), cell(p())))));
            const QImage image = painted(page, scale);
            QRect ink;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixel(x, y) != white)
                        ink |= QRect(x, y, 1, 1);
            // The outline has no gap and nothing reaches over it.
            for (int x = ink.left(); x <= ink.right(); ++x)
                REQUIRE((image.pixel(x, ink.top()) == black && image.pixel(x, ink.bottom()) == black));
            for (int y = ink.top(); y <= ink.bottom(); ++y)
                REQUIRE((image.pixel(ink.left(), y) == black && image.pixel(ink.right(), y) == black));
        }
}

TEST_CASE("paint: text of automatic color is light in a dark cell, also in one around it") {
    const Table inner = tableOf(bare(), {40}, row(cell(p(u"HHH"))));
    const PageLayout page = pageOf(
        tableOf(bare(), {80, 60}, row(with(shaded(0x000080), cell(p(u"HHH"), inner, p())), cell(p(u"HHH")))));
    const QImage image = painted(page);
    CHECK(at(image, 85, 12) == navy);
    CHECK(has(image, white, {10, 10, 40, 12}));
    CHECK(has(image, white, {10, 26, 40, 12})); // the inner table
    CHECK_FALSE(has(image, black, {10, 10, 80, 40}));
    CHECK(has(image, black, {90, 10, 40, 14}));
}

TEST_CASE("paint: what does not fit in an exact height is cut off") {
    Table table = tableOf(bare(), {80}, with(rowHeight(8, HeightRule::Exactly), row(cell(p(u"HHH\nHHH")))));
    const QImage cut = painted(pageOf(table));
    CHECK(has(cut, black, {10, 10, 80, 8}));
    CHECK_FALSE(has(cut, black, {0, 19, 150, 60}));
    table.rows[0] = ref(with(rowHeight(8), row(cell(p(u"HHH\nHHH")))));
    CHECK(has(painted(pageOf(table)), black, {0, 19, 150, 60}));
}

TEST_CASE("paint: a header that is too high is cut off where the body begins") {
    Document document =
        doc(p(),
            story(StoryKind::Header,
                  tableOf(ruled(2), {80}, row(with(shaded(0xFFFF00), cell(p(u"HHH"), rows(9))))), p(u"HHH")));
    SectionProps props = headed();
    props.headerDefault = StoryId{2};
    document.finalSection = ref(props);
    const auto shaper = makeQtTextShaper();
    const PageLayout page = *layoutAll(document, computeDerivedData(document), *shaper).pages.at(0);
    REQUIRE(page.header.isCut);
    const QImage image = painted(page);
    const int end = static_cast<int>(toPoints(page.body.rect.y));
    CHECK(end == 80);
    CHECK(at(image, 85, 60) == yellow);
    CHECK(at(image, 85, end - 1) == yellow);
    CHECK(has(image, black, {8, end - 4, 4, 2})); // the border
    for (const QRgb color : {yellow, black})
        CHECK_FALSE(has(image, color, {0, end + 1, 119, 60}));
}

TEST_CASE("paint: more or less of a header that is cut off is in the changed area") {
    const auto with = [](double margin) {
        SectionProps props = headed();
        props.headerDefault = StoryId{2};
        props.marginTop = pt(margin);
        Document document = doc(test::with(only(&ParagraphProps::spaceBefore, pt(20)), p()),
                                story(StoryKind::Header, rows(40)));
        document.finalSection = ref(props);
        return laidOut(document).pages.at(0);
    };
    const PageLayout before = *with(20), after = *with(90);
    REQUIRE(before.body.rect.y == pt(80));
    REQUIRE(after.body.rect.y == pt(90));
    const Rect area = found(changedArea(before, after));
    CHECK(area.y <= pt(80));
    CHECK(area.y + area.height >= pt(120));
    CHECK_FALSE(changedArea(before, *with(20)));
}

TEST_CASE("paint: a cell or a border that changes is in the changed area") {
    const auto with = [](std::optional<std::uint32_t> color, double border) {
        CellProps props = color ? shaded(*color) : CellProps();
        return pageOf(tableOf(ruled(border), {50, 50}, test::with(rowHeight(20), row(cell(p()), cell(p()))),
                              test::with(rowHeight(20), row(test::with(props, cell(p())), cell(p())))));
    };
    const PageLayout before = with({}, 1);
    CHECK_FALSE(changedArea(before, with({}, 1)));
    const Rect area = found(changedArea(before, with(0xFFFF00, 1)));
    CHECK(area.y <= pt(30));
    CHECK(area.y >= pt(25)); // not the first row
    CHECK(area.y + area.height >= pt(50));
    CHECK(changedArea(before, with({}, 1.5)));
}
