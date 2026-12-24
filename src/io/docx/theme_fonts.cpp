#include "io/docx/theme_fonts.h"

#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

namespace de {

std::u16string_view ThemeFonts::find(std::string_view name) const {
    const Fonts& fonts = name.starts_with("major") ? major : minor;
    if (name == "majorAscii" || name == "majorHAnsi" || name == "minorAscii" || name == "minorHAnsi")
        return fonts.latin;
    if (name == "majorEastAsia" || name == "minorEastAsia")
        return fonts.eastAsia;
    if (name == "majorBidi" || name == "minorBidi")
        return fonts.complex;
    return {};
}

ThemeFonts themeFontsOf(const XmlElement& root) {
    const auto child = [](const XmlElement& element, std::string_view name) {
        return element ? element.child(drawingUri, name) : XmlElement();
    };
    const XmlElement scheme = child(child(root, "themeElements"), "fontScheme");
    const auto read = [&](std::string_view name) {
        const XmlElement fonts = child(scheme, name);
        const auto face = [&](std::string_view script) {
            const XmlElement font = child(fonts, script);
            return font ? legalUtf16(font.attribute("", "typeface").value_or("")) : std::u16string();
        };
        return ThemeFonts::Fonts{face("latin"), face("ea"), face("cs")};
    };
    return {read("majorFont"), read("minorFont")};
}

} // namespace de
