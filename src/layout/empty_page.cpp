#include "layout/empty_page.h"

#include <cstdlib>
#include <optional>

namespace de {

PageLayout emptyPage(const SectionProps& section) {
    const auto size = [](std::optional<Emu> asked, Emu usual) {
        return asked.value_or(0) > 0 ? limited(*asked) : usual;
    };
    const auto margin = [](std::optional<Emu> asked) { // a negative one is as wide, but ignores the header
        return std::abs(limited(asked.value_or(fromPoints(72)), -maxLength));
    };
    PageLayout page;
    page.width = size(section.pageWidth, fromPoints(612));
    page.height = size(section.pageHeight, fromPoints(792));
    const Emu left = margin(section.marginLeft) + limited(section.gutter.value_or(0));
    const Emu top = margin(section.marginTop);
    page.body.rect = {left, top, page.width - left - margin(section.marginRight),
                      page.height - top - margin(section.marginBottom)};
    if (page.body.rect.width <= 0) {
        page.body.rect.x = 0;
        page.body.rect.width = page.width;
    }
    if (page.body.rect.height <= 0) {
        page.body.rect.y = 0;
        page.body.rect.height = page.height;
    }
    return page;
}

} // namespace de
