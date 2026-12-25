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

// The root is a:theme. A theme can name a font for a script only; the languages, which are those of
// w:themeFontLang such as ja-JP, tell then which script is meant.
ThemeFonts themeFontsOf(const XmlElement& root, std::string_view eastAsia, std::string_view complex);

} // namespace de
