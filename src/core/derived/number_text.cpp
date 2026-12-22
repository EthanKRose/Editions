#include "core/derived/number_text.h"

#include <algorithm>
#include <string_view>

namespace de {

namespace {

constexpr std::uint32_t maxRepeat = 30;    // "aaaa..." stops here
constexpr std::uint32_t maxWords = 999999; // the largest number written in words
constexpr std::uint32_t maxRoman = 32767;  // as far as Word goes

std::u16string digits(std::uint32_t value) {
    std::u16string result;
    do {
        result += static_cast<char16_t>(u'0' + value % 10);
        value /= 10;
    } while (value != 0);
    std::ranges::reverse(result);
    return result;
}

std::u16string letters(std::uint32_t value, char16_t first) {
    if (value == 0 || (value - 1) / 26 >= maxRepeat)
        return digits(value);
    std::u16string result;
    result.assign((value - 1) / 26 + 1, static_cast<char16_t>(first + (value - 1) % 26));
    return result;
}

std::u16string roman(std::uint32_t value, bool upper) {
    if (value == 0 || value > maxRoman)
        return digits(value);
    struct Numeral {
        std::uint32_t value;
        std::u16string_view lower, upper;
    };
    static constexpr Numeral numerals[] = {
        {1000, u"m", u"M"}, {900, u"cm", u"CM"}, {500, u"d", u"D"},  {400, u"cd", u"CD"}, {100, u"c", u"C"},
        {90, u"xc", u"XC"}, {50, u"l", u"L"},    {40, u"xl", u"XL"}, {10, u"x", u"X"},    {9, u"ix", u"IX"},
        {5, u"v", u"V"},    {4, u"iv", u"IV"},   {1, u"i", u"I"}};
    std::u16string result;
    for (const Numeral& numeral : numerals)
        for (; value >= numeral.value; value -= numeral.value)
            result += upper ? numeral.upper : numeral.lower;
    return result;
}

std::u16string ordinal(std::uint32_t value) {
    const bool teen = value % 100 >= 11 && value % 100 <= 13;
    const std::uint32_t last = teen ? 0 : value % 10;
    return digits(value) + (last == 1 ? u"st" : last == 2 ? u"nd" : last == 3 ? u"rd" : u"th");
}

// In lower case, for 1 to maxWords. `asOrdinal` makes the last word "first", "twentieth" and so on.
std::u16string words(std::uint32_t value, bool asOrdinal) {
    static constexpr std::u16string_view small[] = {
        u"",         u"one",     u"two",     u"three",     u"four",     u"five",    u"six",
        u"seven",    u"eight",   u"nine",    u"ten",       u"eleven",   u"twelve",  u"thirteen",
        u"fourteen", u"fifteen", u"sixteen", u"seventeen", u"eighteen", u"nineteen"};
    static constexpr std::u16string_view smallOrdinal[] = {
        u"",           u"first",     u"second",    u"third",       u"fourth",     u"fifth",     u"sixth",
        u"seventh",    u"eighth",    u"ninth",     u"tenth",       u"eleventh",   u"twelfth",   u"thirteenth",
        u"fourteenth", u"fifteenth", u"sixteenth", u"seventeenth", u"eighteenth", u"nineteenth"};
    static constexpr std::u16string_view tens[] = {u"",      u"",      u"twenty",  u"thirty", u"forty",
                                                   u"fifty", u"sixty", u"seventy", u"eighty", u"ninety"};
    std::u16string result;
    const auto add = [&result](std::u16string_view word) {
        if (!result.empty())
            result += u' ';
        result += word;
    };
    // The part of `value` below 1000; `last` if nothing follows it.
    const auto belowThousand = [&](std::uint32_t part, bool last) {
        const std::uint32_t rest = part % 100;
        if (part >= 100) {
            add(small[part / 100]);
            add(asOrdinal && last && rest == 0 ? u"hundredth" : u"hundred");
        }
        const bool ordinalHere = asOrdinal && last;
        if (rest >= 20) {
            const std::u16string_view ten = tens[rest / 10];
            if (rest % 10 != 0) {
                add(ten);
                result += u'-';
                result += ordinalHere ? smallOrdinal[rest % 10] : small[rest % 10];
            } else if (ordinalHere) {
                add(ten.substr(0, ten.size() - 1)); // "twent|y" -> "twentieth"
                result += u"ieth";
            } else {
                add(ten);
            }
        } else if (rest != 0) {
            add(ordinalHere ? smallOrdinal[rest] : small[rest]);
        }
    };
    if (value >= 1000) {
        belowThousand(value / 1000, false);
        add(asOrdinal && value % 1000 == 0 ? u"thousandth" : u"thousand");
    }
    belowThousand(value % 1000, true);
    return result;
}

std::u16string capitalized(std::u16string text) {
    if (!text.empty() && text.front() >= u'a' && text.front() <= u'z')
        text.front() = static_cast<char16_t>(text.front() - u'a' + u'A');
    return text;
}

} // namespace

std::u16string numberText(std::uint32_t value, NumberFormat format) {
    switch (format) {
    case NumberFormat::Decimal:
        return digits(value);
    case NumberFormat::DecimalZero:
        return value < 10 ? u"0" + digits(value) : digits(value);
    case NumberFormat::LowerLetter:
        return letters(value, u'a');
    case NumberFormat::UpperLetter:
        return letters(value, u'A');
    case NumberFormat::LowerRoman:
        return roman(value, false);
    case NumberFormat::UpperRoman:
        return roman(value, true);
    case NumberFormat::Ordinal:
        return ordinal(value);
    case NumberFormat::CardinalText:
        if (value > maxWords)
            return digits(value);
        return value == 0 ? u"Zero" : capitalized(words(value, false));
    case NumberFormat::OrdinalText:
        if (value == 0 || value > maxWords)
            return ordinal(value);
        return capitalized(words(value, true));
    case NumberFormat::Bullet:
    case NumberFormat::None:
        break;
    }
    return {};
}

} // namespace de
