#include "io/rtf/rtf_names.h"

#include <algorithm>

namespace de {

namespace {

// The first one with a language is the one that stands for others with it.
struct Language {
    int number;
    std::string_view name;
};
constexpr std::array languages{
    Language{1033, "en-US"},  Language{2057, "en-GB"},      Language{3081, "en-AU"},
    Language{4105, "en-CA"},  Language{5129, "en-NZ"},      Language{6153, "en-IE"},
    Language{7177, "en-ZA"},  Language{16393, "en-IN"},     Language{1031, "de-DE"},
    Language{2055, "de-CH"},  Language{3079, "de-AT"},      Language{1036, "fr-FR"},
    Language{2060, "fr-BE"},  Language{3084, "fr-CA"},      Language{4108, "fr-CH"},
    Language{3082, "es-ES"},  Language{1034, "es-ES"},      Language{2058, "es-MX"},
    Language{11274, "es-AR"}, Language{9226, "es-CO"},      Language{13322, "es-CL"},
    Language{21514, "es-US"}, Language{1040, "it-IT"},      Language{2064, "it-CH"},
    Language{2070, "pt-PT"},  Language{1046, "pt-BR"},      Language{1043, "nl-NL"},
    Language{2067, "nl-BE"},  Language{1030, "da-DK"},      Language{1053, "sv-SE"},
    Language{2077, "sv-FI"},  Language{1044, "nb-NO"},      Language{2068, "nn-NO"},
    Language{1035, "fi-FI"},  Language{1039, "is-IS"},      Language{1045, "pl-PL"},
    Language{1029, "cs-CZ"},  Language{1051, "sk-SK"},      Language{1060, "sl-SI"},
    Language{1038, "hu-HU"},  Language{1048, "ro-RO"},      Language{1026, "bg-BG"},
    Language{1050, "hr-HR"},  Language{9242, "sr-Latn-RS"}, Language{10266, "sr-Cyrl-RS"},
    Language{1061, "et-EE"},  Language{1062, "lv-LV"},      Language{1063, "lt-LT"},
    Language{1049, "ru-RU"},  Language{1058, "uk-UA"},      Language{1059, "be-BY"},
    Language{1032, "el-GR"},  Language{1055, "tr-TR"},      Language{1025, "ar-SA"},
    Language{3073, "ar-EG"},  Language{1037, "he-IL"},      Language{1065, "fa-IR"},
    Language{1056, "ur-PK"},  Language{1081, "hi-IN"},      Language{1093, "bn-IN"},
    Language{1097, "ta-IN"},  Language{1098, "te-IN"},      Language{1054, "th-TH"},
    Language{1066, "vi-VN"},  Language{1057, "id-ID"},      Language{1086, "ms-MY"},
    Language{1041, "ja-JP"},  Language{1042, "ko-KR"},      Language{2052, "zh-CN"},
    Language{1028, "zh-TW"},  Language{3076, "zh-HK"},      Language{1027, "ca-ES"},
    Language{1069, "eu-ES"},  Language{1110, "gl-ES"},      Language{1106, "cy-GB"},
    Language{2108, "ga-IE"},  Language{1078, "af-ZA"},      Language{1089, "sw-KE"},
    Language{1024, "x-none"}, Language{1142, "la-Latn"}};

} // namespace

std::string_view languageOf(int number) {
    const auto found = std::ranges::find(languages, number, &Language::number);
    return found == languages.end() ? std::string_view() : found->name;
}

std::optional<int> numberOfLanguage(std::string_view language) {
    const auto exact = std::ranges::find(languages, language, &Language::name);
    if (exact != languages.end())
        return exact->number;
    const std::string_view base = language.substr(0, language.find('-'));
    const auto near = std::ranges::find_if(languages, [&](const Language& each) {
        return !base.empty() && each.name.substr(0, each.name.find('-')) == base;
    });
    return near == languages.end() ? std::nullopt : std::optional(near->number);
}

} // namespace de
