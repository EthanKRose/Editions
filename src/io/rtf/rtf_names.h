#pragma once

#include "core/base/units.h"
#include "core/model/properties.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace de {

// Internal to src/io/rtf: what the reader and the writer call the values of the model.

template <class T> struct RtfName {
    std::string_view word;
    T value;
};

// The first name of a value is the one that is written.
inline constexpr std::array underlineWords{RtfName<UnderlineStyle>{"ul", UnderlineStyle::Single},
                                           RtfName<UnderlineStyle>{"ulnone", UnderlineStyle::None},
                                           RtfName<UnderlineStyle>{"ulw", UnderlineStyle::Words},
                                           RtfName<UnderlineStyle>{"uldb", UnderlineStyle::Double},
                                           RtfName<UnderlineStyle>{"ulth", UnderlineStyle::Thick},
                                           RtfName<UnderlineStyle>{"uld", UnderlineStyle::Dotted},
                                           RtfName<UnderlineStyle>{"uldash", UnderlineStyle::Dashed},
                                           RtfName<UnderlineStyle>{"uldashd", UnderlineStyle::DotDash},
                                           RtfName<UnderlineStyle>{"ulwave", UnderlineStyle::Wave},
                                           RtfName<UnderlineStyle>{"uldashdd", UnderlineStyle::DotDash},
                                           RtfName<UnderlineStyle>{"ulldash", UnderlineStyle::Dashed},
                                           RtfName<UnderlineStyle>{"ulthd", UnderlineStyle::Dotted},
                                           RtfName<UnderlineStyle>{"ulthdash", UnderlineStyle::Dashed},
                                           RtfName<UnderlineStyle>{"ulthldash", UnderlineStyle::Dashed},
                                           RtfName<UnderlineStyle>{"ulthdashd", UnderlineStyle::DotDash},
                                           RtfName<UnderlineStyle>{"ulthdashdd", UnderlineStyle::DotDash},
                                           RtfName<UnderlineStyle>{"ulhwave", UnderlineStyle::Wave},
                                           RtfName<UnderlineStyle>{"ululdbwave", UnderlineStyle::Wave}};

inline constexpr std::array borderWords{RtfName<BorderStyle>{"brdrs", BorderStyle::Single},
                                        RtfName<BorderStyle>{"brdrnone", BorderStyle::None},
                                        RtfName<BorderStyle>{"brdrth", BorderStyle::Thick},
                                        RtfName<BorderStyle>{"brdrdb", BorderStyle::Double},
                                        RtfName<BorderStyle>{"brdrtriple", BorderStyle::Triple},
                                        RtfName<BorderStyle>{"brdrdot", BorderStyle::Dotted},
                                        RtfName<BorderStyle>{"brdrdash", BorderStyle::Dashed},
                                        RtfName<BorderStyle>{"brdrdashd", BorderStyle::DotDash},
                                        RtfName<BorderStyle>{"brdrdashdd", BorderStyle::DotDotDash},
                                        RtfName<BorderStyle>{"brdrwavy", BorderStyle::Wave},
                                        RtfName<BorderStyle>{"brdrnil", BorderStyle::None},
                                        RtfName<BorderStyle>{"brdrtbl", BorderStyle::None},
                                        RtfName<BorderStyle>{"brdrhair", BorderStyle::Single},
                                        RtfName<BorderStyle>{"brdrdashsm", BorderStyle::Dashed},
                                        RtfName<BorderStyle>{"brdrwavydb", BorderStyle::Wave},
                                        RtfName<BorderStyle>{"brdrtnthsg", BorderStyle::Double},
                                        RtfName<BorderStyle>{"brdrthtnsg", BorderStyle::Double},
                                        RtfName<BorderStyle>{"brdrtnthtnsg", BorderStyle::Triple},
                                        RtfName<BorderStyle>{"brdremboss", BorderStyle::Single},
                                        RtfName<BorderStyle>{"brdrengrave", BorderStyle::Single},
                                        RtfName<BorderStyle>{"brdroutset", BorderStyle::Single},
                                        RtfName<BorderStyle>{"brdrinset", BorderStyle::Single}};

inline constexpr std::array tabLeaderWords{
    RtfName<TabLeader>{"tldot", TabLeader::Dot},       RtfName<TabLeader>{"tlhyph", TabLeader::Hyphen},
    RtfName<TabLeader>{"tlul", TabLeader::Underscore}, RtfName<TabLeader>{"tlmdot", TabLeader::MiddleDot},
    RtfName<TabLeader>{"tlth", TabLeader::Heavy},      RtfName<TabLeader>{"tleq", TabLeader::Hyphen}};

inline constexpr std::array tabKindWords{RtfName<TabKind>{"tqc", TabKind::Center},
                                         RtfName<TabKind>{"tqr", TabKind::End},
                                         RtfName<TabKind>{"tqdec", TabKind::Decimal}};

// Characters that have a word.
inline constexpr std::array characterWords{
    RtfName<char16_t>{"tab", u'\t'},           RtfName<char16_t>{"line", u'\n'},
    RtfName<char16_t>{"emdash", u'\u2014'},    RtfName<char16_t>{"endash", u'\u2013'},
    RtfName<char16_t>{"emspace", u'\u2003'},   RtfName<char16_t>{"enspace", u'\u2002'},
    RtfName<char16_t>{"qmspace", u'\u2005'},   RtfName<char16_t>{"bullet", u'\u2022'},
    RtfName<char16_t>{"lquote", u'\u2018'},    RtfName<char16_t>{"rquote", u'\u2019'},
    RtfName<char16_t>{"ldblquote", u'\u201C'}, RtfName<char16_t>{"rdblquote", u'\u201D'},
    RtfName<char16_t>{"zwj", u'\u200D'},       RtfName<char16_t>{"zwnj", u'\u200C'},
    RtfName<char16_t>{"zwbo", u'\u200B'},      RtfName<char16_t>{"zwnbo", u'\u2060'},
    RtfName<char16_t>{"ltrmark", u'\u200E'},   RtfName<char16_t>{"rtlmark", u'\u200F'}};

template <class T, std::size_t N>
constexpr std::string_view wordOf(const std::array<RtfName<T>, N>& names, T value) {
    for (const RtfName<T>& each : names)
        if (each.value == value)
            return each.word;
    return {};
}

// \levelnfc. The reader takes others for the nearest.
struct RtfNumberFormat {
    int number;
    NumberFormat format;
};
inline constexpr std::array numberFormats{
    RtfNumberFormat{0, NumberFormat::Decimal},      RtfNumberFormat{1, NumberFormat::UpperRoman},
    RtfNumberFormat{2, NumberFormat::LowerRoman},   RtfNumberFormat{3, NumberFormat::UpperLetter},
    RtfNumberFormat{4, NumberFormat::LowerLetter},  RtfNumberFormat{5, NumberFormat::Ordinal},
    RtfNumberFormat{6, NumberFormat::CardinalText}, RtfNumberFormat{7, NumberFormat::OrdinalText},
    RtfNumberFormat{22, NumberFormat::DecimalZero}, RtfNumberFormat{23, NumberFormat::Bullet},
    RtfNumberFormat{255, NumberFormat::None}};

// \highlight takes any color of the file, but programs offer these only.
struct RtfHighlight {
    Highlight value;
    std::uint32_t rgb;
};
inline constexpr std::array highlights{
    RtfHighlight{Highlight::Black, 0x000000},     RtfHighlight{Highlight::Blue, 0x0000FF},
    RtfHighlight{Highlight::Cyan, 0x00FFFF},      RtfHighlight{Highlight::Green, 0x00FF00},
    RtfHighlight{Highlight::Magenta, 0xFF00FF},   RtfHighlight{Highlight::Red, 0xFF0000},
    RtfHighlight{Highlight::Yellow, 0xFFFF00},    RtfHighlight{Highlight::White, 0xFFFFFF},
    RtfHighlight{Highlight::DarkBlue, 0x000080},  RtfHighlight{Highlight::DarkCyan, 0x008080},
    RtfHighlight{Highlight::DarkGreen, 0x008000}, RtfHighlight{Highlight::DarkMagenta, 0x800080},
    RtfHighlight{Highlight::DarkRed, 0x800000},   RtfHighlight{Highlight::DarkYellow, 0x808000},
    RtfHighlight{Highlight::DarkGray, 0x808080},  RtfHighlight{Highlight::LightGray, 0xC0C0C0}};

// Languages have numbers in RTF. None if it is not one that we know: for "de-LI", that of "de".
std::string_view languageOf(int number);
std::optional<int> numberOfLanguage(std::string_view language);

// The width of a line, which the model has in eighths of a point.
constexpr int twipsOfBorder(std::uint32_t eighths) { return static_cast<int>((eighths * 5 + 1) / 2); }
constexpr std::uint32_t eighthsOfBorder(int twips) { return static_cast<std::uint32_t>((twips * 2 + 2) / 5); }

} // namespace de
