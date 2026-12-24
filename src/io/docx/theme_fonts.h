#pragma once

#include "io/docx/xml.h"

#include <string>
#include <string_view>

namespace de {

// The fonts of a theme, for w:asciiTheme and its like. Empty where the theme names none. The writer needs
// them too, to tell whether such an attribute still says what the model has.
struct ThemeFonts {
    struct Fonts {
        std::u16string latin, eastAsia, complex;
    };
    Fonts major, minor;

    // Of a name such as minorHAnsi. Empty if the theme has no font for it.
    std::u16string_view find(std::string_view name) const;
};

// The root is a:theme.
ThemeFonts themeFontsOf(const XmlElement& root);

} // namespace de
