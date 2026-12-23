#include "core/text/legal_text.h"

namespace de {

std::u16string legalText(std::u16string_view text) {
    std::u16string result(text);
    for (std::size_t i = 0; i < result.size(); ++i) {
        const char16_t unit = result[i];
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < result.size() && result[i + 1] >= 0xDC00 &&
            result[i + 1] <= 0xDFFF) {
            ++i; // a valid pair stays
            continue;
        }
        const bool surrogate = unit >= 0xD800 && unit <= 0xDFFF;
        const bool control = unit < 0x20 && unit != u'\t' && unit != u'\n';
        if (surrogate || control || unit == 0xFFFC || unit >= 0xFFFE)
            result[i] = 0xFFFD;
    }
    return result;
}

bool insideSurrogatePair(std::u16string_view text, std::size_t offset) {
    return offset > 0 && offset < text.size() && text[offset - 1] >= 0xD800 && text[offset - 1] <= 0xDBFF &&
           text[offset] >= 0xDC00 && text[offset] <= 0xDFFF;
}

} // namespace de
