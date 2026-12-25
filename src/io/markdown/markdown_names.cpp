#include "io/markdown/markdown_names.h"

#include <algorithm>

namespace de {

bool isLanguage(std::string_view name) {
    return !name.empty() && name.size() <= longestLanguage && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' ||
               c == '#' || c == '-' || c == '_' || c == '.';
    });
}

std::u16string pictureText(const PictureName& picture) {
    std::u16string result = u"![";
    for (const char16_t unit : picture.alt) {
        if (unit == u'(' && result.ends_with(u']'))
            result += u' ';
        result += unit == u'\n' || unit == u'\t' ? u' ' : unit;
    }
    result += u"](";
    for (const char16_t unit : picture.address) {
        if (unit > u' ' && unit != u'\x7F' &&
            std::u16string_view(u"()<>\\|\"").find(unit) == std::u16string_view::npos) {
            result += unit;
            continue;
        }
        constexpr std::u16string_view digits = u"0123456789ABCDEF";
        result += u'%';
        result += digits[(unit >> 4U) & 0xFU];
        result += digits[unit & 0xFU];
    }
    return result + u')';
}

std::optional<std::vector<PictureName>> picturesIn(std::u16string_view text) {
    std::vector<PictureName> result;
    while (!text.empty()) {
        const std::size_t middle = text.find(u"]("), end = text.find(u')', middle);
        if (!text.starts_with(u"![") || middle == std::u16string_view::npos ||
            end == std::u16string_view::npos)
            return {};
        PictureName next{std::u16string(text.substr(2, middle - 2)),
                         std::u16string(text.substr(middle + 2, end - middle - 2))};
        if (pictureText(next) != text.substr(0, end + 1)) // changed by hand
            return {};
        result.push_back(std::move(next));
        text.remove_prefix(end + 1);
    }
    return result;
}

} // namespace de
