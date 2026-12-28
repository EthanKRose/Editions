#include "io/base/text_form.h"

#include "core/text/legal_text.h"
#include "io/base/unicode.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <optional>

namespace de {

namespace {

constexpr const char16_t* noCharacter = u"characters that a document cannot hold";
constexpr std::string_view utf8Bom = "\xEF\xBB\xBF";

// The characters 0x80 to 0x9F. Five have none and stay the control characters that browsers take them for.
constexpr std::array<char16_t, 32> windows1252{
    u'\u20AC', u'\u0081', u'\u201A', u'\u0192', u'\u201E', u'\u2026', u'\u2020', u'\u2021',
    u'\u02C6', u'\u2030', u'\u0160', u'\u2039', u'\u0152', u'\u008D', u'\u017D', u'\u008F',
    u'\u0090', u'\u2018', u'\u2019', u'\u201C', u'\u201D', u'\u2022', u'\u2013', u'\u2014',
    u'\u02DC', u'\u2122', u'\u0161', u'\u203A', u'\u0153', u'\u009D', u'\u017E', u'\u0178'};

std::u16string fromWindows1252(std::string_view bytes) {
    std::u16string result;
    result.reserve(bytes.size());
    for (const char each : bytes) {
        const auto byte = static_cast<unsigned char>(each);
        result += byte >= 0x80 && byte < 0xA0 ? windows1252[byte - 0x80U] : static_cast<char16_t>(byte);
    }
    return result;
}

bool isControl(char16_t unit) {
    return unit < u' ' && unit != u'\t' && unit != u'\n' && unit != u'\r' && unit != u'\f';
}

// The escape character starts the colours of a log file, so it says nothing.
bool isBinary(std::u16string_view text) {
    std::size_t controls = 0;
    for (const char16_t unit : text) {
        if (unit == 0)
            return true;
        controls += isControl(unit) && unit != u'\x1B' ? 1 : 0;
    }
    return controls * 20 > text.size() || text.starts_with(u"%PDF-");
}

// Bytes that are no UTF-8, and characters of several bytes.
struct Utf8Count {
    std::size_t broken = 0, many = 0;
};
Utf8Count countUtf8(std::string_view text) {
    Utf8Count result;
    for (std::size_t at = 0; at < text.size();) {
        const Utf8Character next = utf8At(text, at);
        result.broken += next.valid ? 0 : 1;
        result.many += next.length > 1 ? 1 : 0;
        at += next.length;
    }
    return result;
}

// With a newline in the place of each line end. The kind that most lines have, and whether there are more.
struct Lines {
    LineEnding most = LineEnding::Lf;
    bool areMixed = false;
};
Lines useNewlines(std::u16string& text) {
    std::array<std::size_t, 3> counts{}; // by LineEnding
    std::size_t to = 0;
    for (std::size_t from = 0; from < text.size(); ++from) {
        char16_t unit = text[from];
        if (unit == u'\n') {
            ++counts[0];
        } else if (unit == u'\r') {
            const bool isPair = from + 1 < text.size() && text[from + 1] == u'\n';
            ++counts[isPair ? 1 : 2];
            from += isPair ? 1 : 0;
            unit = u'\n';
        }
        text[to++] = unit;
    }
    text.resize(to);
    const auto most = std::ranges::max_element(counts);
    return {static_cast<LineEnding>(most - counts.begin()),
            std::ranges::count_if(counts, [](std::size_t count) { return count > 0; }) > 1};
}

} // namespace

Result<DecodedText> decodeText(std::span<const std::byte> bytes, LossReport& report) {
    DecodedText result;
    const std::string_view raw(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (raw.starts_with("\xFF\xFE") || raw.starts_with("\xFE\xFF")) {
        const bool isLittle = raw.front() == '\xFF';
        result.form.encoding = isLittle ? TextEncoding::Utf16Little : TextEncoding::Utf16Big;
        result.form.hasBom = true;
        result.text = unitsOf(bytes.subspan(2), isLittle ? std::endian::little : std::endian::big);
        if (bytes.size() % 2 != 0)
            report.add(LossSeverity::Lost, LossCode::Encoding, noCharacter);
    } else if (const Utf8Count count = countUtf8(raw);
               count.broken == 0 || (count.many > 0 && count.broken <= raw.size() / 1000)) {
        for (std::size_t i = 0; i < count.broken; ++i)
            report.add(LossSeverity::Lost, LossCode::Encoding, u"bytes that are not UTF-8");
        result.form.hasBom = raw.starts_with(utf8Bom);
        result.text = toUtf16(raw.substr(result.form.hasBom ? utf8Bom.size() : 0));
    } else {
        result.text = fromWindows1252(raw);
        report.add(LossSeverity::Approximated, LossCode::Encoding,
                   u"read as Windows-1252, to be saved as UTF-8");
    }
    if (isBinary(result.text))
        return Error{ErrorCode::InvalidArgument, "it is not a text file", {}};

    const Lines lines = useNewlines(result.text);
    result.form.lineEnding = lines.most;
    if (lines.areMixed)
        report.add(LossSeverity::Approximated, LossCode::Encoding,
                   u"line ends of several kinds, to be saved as one");
    std::u16string legal = legalText(result.text); // of the same length
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const char16_t unit = result.text[i];
        if (unit == u'\f')
            legal[i] = unit;
        else if (legal[i] != unit)
            report.add(LossSeverity::Lost, LossCode::Encoding,
                       isControl(unit) ? u"control characters" : noCharacter);
    }
    result.text = std::move(legal);
    return result;
}

std::string encodeText(std::u16string_view text, const TextForm& form) {
    std::u16string lines;
    if (form.lineEnding != LineEnding::Lf) {
        lines.reserve(text.size());
        for (const char16_t unit : text) {
            if (unit == u'\n')
                lines += form.lineEnding == LineEnding::Cr ? u"\r" : u"\r\n";
            else
                lines += unit;
        }
        text = lines;
    }
    // One that belongs to the text would be taken for a mark of the file.
    const bool startsWithBom = text.starts_with(u'\uFEFF');
    if (form.encoding == TextEncoding::Utf8)
        return (form.hasBom || startsWithBom ? std::string(utf8Bom) : std::string()) + toUtf8(text);

    const bool isLittle = form.encoding == TextEncoding::Utf16Little;
    std::string result = isLittle ? "\xFF\xFE" : "\xFE\xFF";
    result.reserve(2 * text.size() + 2);
    for (const unsigned unit : text) {
        const char high = static_cast<char>(static_cast<unsigned char>(unit >> 8U));
        const char low = static_cast<char>(static_cast<unsigned char>(unit & 0xFFU));
        result += isLittle ? low : high;
        result += isLittle ? high : low;
    }
    return result;
}

} // namespace de
