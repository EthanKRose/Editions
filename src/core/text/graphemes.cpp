#include "core/text/graphemes.h"

#include <utf8proc.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <utility>

namespace de {
namespace {

struct CodePoint {
    utf8proc_int32_t value;
    std::size_t length; // in code units
};

bool isHigh(char16_t unit) { return unit >= 0xD800 && unit <= 0xDBFF; }
bool isLow(char16_t unit) { return unit >= 0xDC00 && unit <= 0xDFFF; }

// The code point that starts at offset. An unpaired surrogate counts as one.
CodePoint codePointAt(std::u16string_view text, std::size_t offset) {
    const char16_t unit = text[offset];
    if (isHigh(unit) && offset + 1 < text.size() && isLow(text[offset + 1]))
        return {static_cast<utf8proc_int32_t>(0x10000U + ((unit - 0xD800U) << 10U) +
                                              (text[offset + 1] - 0xDC00U)),
                2};
    return {unit, 1};
}

// offset, or one less if it is inside a surrogate pair.
std::size_t codePointStart(std::u16string_view text, std::size_t offset) {
    const bool inside = offset > 0 && offset < text.size() && isLow(text[offset]) && isHigh(text[offset - 1]);
    return inside ? offset - 1 : offset;
}

int conjunctBreak(utf8proc_int32_t codePoint) {
    return utf8proc_get_property(codePoint)->indic_conjunct_break;
}

// SPEC 4.1: an inline object is one cluster, so there is a break on both sides whatever Unicode says.
bool isObject(utf8proc_int32_t codePoint) { return codePoint == 0xFFFC; }

// Whether there is a break at offset (a code point start inside the text) whatever came before, so that a
// walk may start there. The exceptions are the rules that look further back than one code point.
bool isSafeStart(std::u16string_view text, std::size_t offset) {
    std::size_t before = codePointStart(text, offset - 1);
    utf8proc_int32_t left = codePointAt(text, before).value;
    const utf8proc_int32_t right = codePointAt(text, offset).value;
    if (isObject(left) || isObject(right))
        return true;
    // Without state this also refuses two regional indicators: flags need the count from their start.
    if (!utf8proc_grapheme_break(left, right) || left == 0x200D) // ZWJ: emoji sequences
        return false;
    if (conjunctBreak(right) != UTF8PROC_INDIC_CONJUNCT_BREAK_CONSONANT)
        return true;
    // Indic conjuncts: a linker, then any number of extending characters, joins the consonant.
    while (conjunctBreak(left) == UTF8PROC_INDIC_CONJUNCT_BREAK_EXTEND && before > 0) {
        before = codePointStart(text, before - 1);
        left = codePointAt(text, before).value;
    }
    return conjunctBreak(left) != UTF8PROC_INDIC_CONJUNCT_BREAK_LINKER;
}

// The closest place at or before offset where a walk may start.
// shortcut: inside a long run of flags or of joined characters this returns to the start of the run, so
// walking such a run is quadratic. Cache the boundaries of a paragraph if that ever shows in a profile.
std::size_t safeStart(std::u16string_view text, std::size_t offset) {
    offset = codePointStart(text, offset);
    while (offset > 0 && (offset == text.size() || !isSafeStart(text, offset)))
        offset = codePointStart(text, offset - 1);
    return offset;
}

// The first boundary after start, which must be a boundary, given the state left by the walk up to it.
std::size_t boundaryAfter(std::u16string_view text, std::size_t start, utf8proc_int32_t& state) {
    CodePoint left = codePointAt(text, start);
    std::size_t offset = start + left.length;
    while (offset < text.size()) {
        const CodePoint right = codePointAt(text, offset);
        // The call comes first: it has to see every pair to keep its state.
        const bool breaks = utf8proc_grapheme_break_stateful(left.value, right.value, &state);
        if (isObject(left.value) || isObject(right.value)) {
            state = 0; // nothing on this side of an object affects the other
            break;
        }
        if (breaks)
            break;
        left = right;
        offset += right.length;
    }
    return offset;
}

enum class CharClass : std::uint8_t { Word, Space, Punctuation, Single };

// Format characters that sit inside words: soft hyphen, direction marks, word joiner and U+FEFF.
bool isInvisibleInWord(utf8proc_int32_t codePoint) {
    return codePoint == 0x00AD || codePoint == 0x200E || codePoint == 0x200F || codePoint == 0x2060 ||
           codePoint == 0xFEFF;
}

CharClass baseClass(utf8proc_int32_t codePoint) {
    if (codePoint == u'\n' || codePoint == 0xFFFC)
        return CharClass::Single;
    if (codePoint == u'\t')
        return CharClass::Space;
    if (isInvisibleInWord(codePoint))
        return CharClass::Word;
    const utf8proc_category_t category = utf8proc_category(codePoint);
    if (category == UTF8PROC_CATEGORY_ZS)
        return CharClass::Space;
    // Letters, marks, numbers and connectors such as the underscore are consecutive in the enum.
    if (category >= UTF8PROC_CATEGORY_LU && category <= UTF8PROC_CATEGORY_PC)
        return CharClass::Word;
    return CharClass::Punctuation;
}

constexpr auto unknown = std::u16string_view::npos;

// The class of the cluster [begin, end), decided by its first code point. previous is where the cluster
// before it starts, or unknown.
CharClass clusterClass(std::u16string_view text, std::size_t begin, std::size_t end, std::size_t previous) {
    const utf8proc_int32_t first = codePointAt(text, begin).value;
    // An apostrophe between letters belongs to the word.
    if ((first == u'\'' || first == 0x2019) && begin > 0 && end < text.size() &&
        baseClass(codePointAt(text, end).value) == CharClass::Word) {
        if (previous == unknown)
            previous = prevGrapheme(text, begin);
        if (baseClass(codePointAt(text, previous).value) == CharClass::Word)
            return CharClass::Word;
    }
    return baseClass(first);
}

// Where a walk over clusters stands: the run of one class that ends it, and the last cluster.
struct Run {
    std::size_t begin, end, last;
    CharClass kind;
    utf8proc_int32_t state;
};

// Walks once from the safe start `from` up to the cluster that holds offset.
Run runUpTo(std::u16string_view text, std::size_t from, std::size_t offset) {
    Run run{from, from, unknown, CharClass::Single, 0};
    do {
        const std::size_t begin = run.end;
        run.end = boundaryAfter(text, begin, run.state);
        const CharClass kind = clusterClass(text, begin, run.end, run.last);
        if (kind != run.kind || kind == CharClass::Single) {
            run.begin = begin;
            run.kind = kind;
        }
        run.last = begin;
    } while (run.end <= offset);
    return run;
}

void append(std::u16string& text, utf8proc_int32_t codePoint) {
    if (codePoint < 0x10000) {
        text += static_cast<char16_t>(codePoint);
        return;
    }
    text += static_cast<char16_t>(0xD7C0 + codePoint / 0x400);
    text += static_cast<char16_t>(0xDC00 + codePoint % 0x400);
}

// The full case folding of a character.
class Folding {
public:
    explicit Folding(utf8proc_int32_t codePoint) {
        if (codePoint < 0x80) {
            folded_.front() = utf8proc_tolower(codePoint);
            return;
        }
        int state = 0;
        const utf8proc_ssize_t count =
            utf8proc_decompose_char(codePoint, folded_.data(), most, UTF8PROC_CASEFOLD, &state);
        if (count > 0 && count <= most)
            count_ = static_cast<std::size_t>(count);
        else
            folded_.front() = codePoint; // a surrogate
    }
    std::span<const utf8proc_int32_t> codePoints() const { return std::span(folded_).first(count_); }

private:
    static constexpr utf8proc_ssize_t most = 8;
    std::array<utf8proc_int32_t, most> folded_{};
    std::size_t count_ = 1;
};

// utf8proc has no full upper-casing, but the letters without a capital fold to those that they are written
// with.
void appendUpper(std::u16string& text, utf8proc_int32_t codePoint) {
    const Folding folding(codePoint);
    if (folding.codePoints().size() < 2 || utf8proc_category(codePoint) == UTF8PROC_CATEGORY_LU) {
        append(text, utf8proc_toupper(codePoint));
        return;
    }
    for (const utf8proc_int32_t each : folding.codePoints())
        append(text, utf8proc_toupper(each));
}

// Marks and joiners, which are drawn with the letter before them.
bool isOnLetter(utf8proc_int32_t codePoint) {
    const utf8proc_category_t category = utf8proc_category(codePoint);
    return (category >= UTF8PROC_CATEGORY_MN && category <= UTF8PROC_CATEGORY_ME) ||
           category == UTF8PROC_CATEGORY_CF;
}

CharClass classAt(std::u16string_view text, std::size_t offset) {
    return baseClass(codePointAt(text, offset).value);
}

} // namespace

std::size_t nextGrapheme(std::u16string_view text, std::size_t offset) {
    if (offset >= text.size())
        return text.size();
    std::size_t boundary = safeStart(text, offset);
    utf8proc_int32_t state = 0;
    while (boundary <= offset)
        boundary = boundaryAfter(text, boundary, state);
    return boundary;
}

std::size_t prevGrapheme(std::u16string_view text, std::size_t offset) {
    offset = std::min(offset, text.size());
    if (offset == 0)
        return 0;
    std::size_t boundary = safeStart(text, offset - 1);
    utf8proc_int32_t state = 0;
    while (true) {
        const std::size_t next = boundaryAfter(text, boundary, state);
        if (next >= offset)
            return boundary;
        boundary = next;
    }
}

WordRange wordAt(std::u16string_view text, std::size_t offset) {
    if (text.empty())
        return {0, 0};
    offset = std::min(offset, text.size() - 1);
    // Every part of the run is walked once. Asking for one boundary at a time would return to the start of
    // a run of flags on each step.
    std::size_t from = safeStart(text, offset);
    Run run = runUpTo(text, from, offset);
    if (run.kind == CharClass::Single)
        return {run.begin, run.end};
    std::size_t begin = run.begin;
    while (begin == from && from > 0) { // the run may start before the place the walk started
        from = safeStart(text, begin - 1);
        const Run before = runUpTo(text, from, begin - 1);
        if (before.kind != run.kind)
            break;
        begin = before.begin;
    }
    while (run.end < text.size()) {
        const std::size_t next = boundaryAfter(text, run.end, run.state);
        if (clusterClass(text, run.end, next, run.last) != run.kind)
            break;
        run.last = run.end;
        run.end = next;
    }
    return {begin, run.end};
}

std::size_t prevWord(std::u16string_view text, std::size_t offset) {
    offset = std::min(offset, text.size());
    if (offset == 0)
        return 0;
    const std::size_t begin = wordAt(text, offset - 1).begin;
    if (begin == 0 || classAt(text, begin) != CharClass::Space)
        return begin;
    const std::size_t before = wordAt(text, begin - 1).begin;
    return classAt(text, before) == CharClass::Single ? begin : before;
}

std::size_t nextWord(std::u16string_view text, std::size_t offset) {
    if (offset >= text.size())
        return text.size();
    const WordRange word = wordAt(text, offset);
    if (word.end == text.size() || classAt(text, word.begin) != CharClass::Space ||
        classAt(text, word.end) == CharClass::Single)
        return word.end;
    return wordAt(text, word.end).end;
}

UpperText upperCase(std::u16string_view text) {
    UpperText result;
    for (std::size_t offset = 0; offset < text.size();) {
        const CodePoint each = codePointAt(text, offset);
        const std::size_t before = result.text.size();
        appendUpper(result.text, each.value);
        const auto length = static_cast<std::uint32_t>(each.length);
        const auto upperLength = static_cast<std::uint32_t>(result.text.size() - before);
        const bool hasOwnSize = !isOnLetter(each.value) || result.parts.empty();
        const bool isChanged = hasOwnSize
                                   ? result.text.compare(before, upperLength, text, offset, length) != 0
                                   : result.parts.back().isChanged;
        const auto isPlain = [](const UpperText::Part& part) { return part.length == part.upperLength; };
        const UpperText::Part part{length, upperLength, isChanged};
        if (!result.parts.empty() && isPlain(part) && isPlain(result.parts.back()) &&
            result.parts.back().isChanged == isChanged) {
            result.parts.back().length += length;
            result.parts.back().upperLength += upperLength;
        } else {
            result.parts.push_back(part);
        }
        offset += each.length;
    }
    return result;
}

FoldedText foldCase(std::u16string_view text) {
    FoldedText result;
    result.text.reserve(text.size());
    result.origins.reserve(text.size() + 1);
    for (std::size_t offset = 0; offset < text.size();) {
        const CodePoint each = codePointAt(text, offset);
        const Folding folding(each.value);
        for (const utf8proc_int32_t codePoint : folding.codePoints())
            append(result.text, codePoint);
        result.origins.resize(result.text.size(), static_cast<std::uint32_t>(offset));
        offset += each.length;
    }
    result.origins.push_back(static_cast<std::uint32_t>(text.size()));
    return result;
}

std::vector<TextBreak> breaksOf(std::u16string_view text) {
    std::vector<TextBreak> result(text.size() + 1);
    result.front() = result.back() = TextBreak::Word;
    utf8proc_int32_t state = 0;
    CharClass last = CharClass::Single;
    std::size_t previous = unknown;
    for (std::size_t begin = 0; begin < text.size();) {
        const std::size_t end = boundaryAfter(text, begin, state);
        const CharClass kind = clusterClass(text, begin, end, previous);
        result[begin] = kind != last || kind == CharClass::Single ? TextBreak::Word : TextBreak::Grapheme;
        last = kind;
        previous = std::exchange(begin, end);
    }
    return result;
}

} // namespace de
