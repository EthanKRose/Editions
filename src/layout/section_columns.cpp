#include "layout/section_columns.h"

#include "layout/empty_page.h"
#include "layout/region.h"

#include <algorithm>

namespace de {

namespace {

// Empty if fewer than two have a width.
std::vector<ColumnSpan> givenColumns(const std::vector<Column>& all, const Rect& body, Emu pageWidth) {
    std::vector<Column> columns;
    for (const Column& each : all)
        if (each.width > 0 && columns.size() < mostColumns)
            columns.push_back({limited(each.width), limited(each.spaceAfter)});
    if (columns.size() < 2)
        return {};
    columns.back().spaceAfter = 0;
    Emu total = 0;
    for (const Column& each : columns)
        total += each.width + each.spaceAfter;
    const bool isTooWide = body.x + total > pageWidth;
    std::vector<ColumnSpan> result;
    Emu x = body.x;
    for (const Column& each : columns) {
        const auto shown = [&](Emu length) { return isTooWide ? length * body.width / total : length; };
        result.push_back({x, std::max<Emu>(shown(each.width), 1)});
        x += shown(each.width) + shown(each.spaceAfter);
    }
    return result;
}

} // namespace

std::vector<ColumnSpan> columnsOf(const SectionProps& section) {
    const PageLayout page = emptyPage(section);
    const Rect& body = page.body.rect;
    if (section.unequalColumns)
        if (std::vector<ColumnSpan> given = givenColumns(*section.unequalColumns, body, page.width);
            !given.empty())
            return given;
    std::size_t count = std::clamp<std::size_t>(section.columnCount.value_or(1), 1, mostColumns);
    if (section.unequalColumns)
        count = 1;
    const Emu space = limited(section.columnSpacing.value_or(fromPoints(36)));
    const Emu width = (body.width - static_cast<Emu>(count - 1) * space) / static_cast<Emu>(count);
    if (width <= 0)
        return {{body.x, body.width}};
    std::vector<ColumnSpan> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
        result.push_back({body.x + static_cast<Emu>(i) * (width + space), width});
    return result;
}

bool haveOtherWidths(const std::vector<ColumnSpan>& columns) {
    return std::ranges::any_of(
        columns, [&columns](const ColumnSpan& each) { return each.width != columns.front().width; });
}

Emu narrowest(const std::vector<ColumnSpan>& columns) {
    return std::ranges::min(columns, {}, &ColumnSpan::width).width;
}

} // namespace de
