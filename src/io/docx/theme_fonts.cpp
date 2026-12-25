#include "io/docx/theme_fonts.h"

#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <array>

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

namespace {

struct ScriptOfLanguage {
    std::string_view language, script;
};

constexpr std::array scripts{
    ScriptOfLanguage{"ja", "Jpan"}, ScriptOfLanguage{"ko", "Hang"}, ScriptOfLanguage{"ar", "Arab"},
    ScriptOfLanguage{"fa", "Arab"}, ScriptOfLanguage{"ur", "Arab"}, ScriptOfLanguage{"ug", "Uigh"},
    ScriptOfLanguage{"he", "Hebr"}, ScriptOfLanguage{"th", "Thai"}, ScriptOfLanguage{"hi", "Deva"},
    ScriptOfLanguage{"mr", "Deva"}, ScriptOfLanguage{"bn", "Beng"}, ScriptOfLanguage{"gu", "Gujr"},
    ScriptOfLanguage{"kn", "Knda"}, ScriptOfLanguage{"km", "Khmr"}, ScriptOfLanguage{"lo", "Laoo"},
    ScriptOfLanguage{"ml", "Mlym"}, ScriptOfLanguage{"or", "Orya"}, ScriptOfLanguage{"pa", "Guru"},
    ScriptOfLanguage{"ta", "Taml"}, ScriptOfLanguage{"te", "Telu"}, ScriptOfLanguage{"bo", "Tibt"},
    ScriptOfLanguage{"am", "Ethi"}, ScriptOfLanguage{"dv", "Thaa"}, ScriptOfLanguage{"syr", "Syrc"},
    ScriptOfLanguage{"mn", "Mong"}, ScriptOfLanguage{"vi", "Viet"}};

std::string_view scriptOf(std::string_view language) {
    const std::string_view name = language.substr(0, language.find('-'));
    if (name == "zh") {
        const bool isTraditional = language.ends_with("-TW") || language.ends_with("-HK") ||
                                   language.ends_with("-MO") || language.find("-Hant") != language.npos;
        return isTraditional ? "Hant" : "Hans";
    }
    const auto found = std::ranges::find(scripts, name, &ScriptOfLanguage::language);
    return found == scripts.end() ? std::string_view() : found->script;
}

} // namespace

ThemeFonts themeFontsOf(const XmlElement& root, std::string_view eastAsia, std::string_view complex) {
    const auto child = [](const XmlElement& element, std::string_view name) {
        return element ? element.child(drawingUri, name) : XmlElement();
    };
    const XmlElement scheme = child(child(root, "themeElements"), "fontScheme");
    const auto read = [&](std::string_view name) {
        const XmlElement fonts = child(scheme, name);
        const auto face = [&](std::string_view kind, std::string_view script) {
            const XmlElement general = child(fonts, kind);
            std::string_view result = general ? general.attribute("", "typeface").value_or("") : "";
            if (!result.empty() || script.empty() || !fonts)
                return legalUtf16(result);
            for (XmlElement font = fonts.firstChild(); font; font = font.next())
                if (font.is(drawingUri, "font") && font.attribute("", "script") == script)
                    return legalUtf16(font.attribute("", "typeface").value_or(""));
            return std::u16string();
        };
        return ThemeFonts::Fonts{face("latin", ""), face("ea", scriptOf(eastAsia)),
                                 face("cs", scriptOf(complex))};
    };
    return {read("majorFont"), read("minorFont")};
}

} // namespace de
