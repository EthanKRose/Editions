#include "core/derived/field_instruction.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace de {

namespace {

bool isSpace(char16_t c) { return c == u' ' || c == u'\t' || c == u'\n' || c == 0xA0; }

// The word at `at`, which moves behind it.
std::u16string wordAt(std::u16string_view text, std::size_t& at) {
    std::u16string result;
    if (text[at] != u'"') {
        for (; at < text.size() && !isSpace(text[at]) && text[at] != u'\\'; ++at)
            result += text[at];
        return result;
    }
    for (++at; at < text.size() && text[at] != u'"'; ++at) {
        const bool isEscape =
            text[at] == u'\\' && at + 1 < text.size() && (text[at + 1] == u'"' || text[at + 1] == u'\\');
        at += isEscape ? 1 : 0;
        result += text[at];
    }
    at = std::min(at + 1, text.size());
    return result;
}

} // namespace

char16_t lowerCase(char16_t c) { return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c - u'A' + u'a') : c; }

const FieldSwitch* FieldInstruction::find(char16_t letter) const {
    const auto found = std::ranges::find(switches, letter, &FieldSwitch::letter);
    return found == switches.end() ? nullptr : &*found;
}

FieldInstruction parseInstruction(std::u16string_view text, std::u16string_view withValue) {
    FieldInstruction result;
    bool isValueNext = false;
    for (std::size_t at = 0; at < text.size();) {
        if (isSpace(text[at])) {
            ++at;
        } else if (text[at] == u'\\') {
            if (++at == text.size())
                break;
            const char16_t letter = lowerCase(text[at++]);
            result.switches.push_back({letter});
            isValueNext = withValue.find(letter) != std::u16string_view::npos;
        } else {
            std::u16string word = wordAt(text, at);
            if (isValueNext)
                result.switches.back().value = std::move(word);
            else
                result.words.push_back(std::move(word));
            isValueNext = false;
        }
    }
    return result;
}

std::u16string withWords(std::u16string_view text, const RenameWord& renamed) {
    std::u16string result;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t begin = at;
        std::optional<std::u16string> now;
        if (isSpace(text[at]))
            ++at;
        else if (text[at] == u'\\')
            at = std::min(at + 2, text.size()); // a switch
        else
            now = renamed(wordAt(text, at));
        if (now && text[begin] == u'"')
            now = u'"' + *now + u'"';
        result += now ? std::u16string_view(*now) : text.substr(begin, at - begin);
    }
    return result;
}

std::optional<std::uint32_t> parseNumber(std::u16string_view text) {
    if (text.empty())
        return {};
    constexpr std::uint64_t most = std::numeric_limits<std::uint32_t>::max();
    std::uint64_t result = 0;
    for (const char16_t c : text) {
        if (c < u'0' || c > u'9')
            return {};
        result = std::min(most, result * 10 + static_cast<std::uint64_t>(c - u'0'));
    }
    return static_cast<std::uint32_t>(result);
}

LevelRange parseLevels(std::u16string_view text) {
    const std::size_t dash = text.find(u'-');
    const std::optional<std::uint32_t> first = parseNumber(text.substr(0, dash));
    const std::optional<std::uint32_t> last =
        dash == std::u16string_view::npos ? first : parseNumber(text.substr(dash + 1));
    const LevelRange all;
    if (!first || !last || *first < all.first || *first > std::min(*last, all.last))
        return all;
    return {*first, std::min(*last, all.last)};
}

std::u16string foldedName(std::u16string_view name) {
    std::u16string result(name);
    std::ranges::transform(result, result.begin(), lowerCase);
    return result;
}

bool equalIgnoringCase(std::u16string_view a, std::u16string_view b) {
    return std::ranges::equal(a, b, {}, lowerCase, lowerCase);
}

} // namespace de
