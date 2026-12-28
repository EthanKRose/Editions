#include "io/markdown/markdown_kept.h"

#include <md4c.h>

#include <algorithm>
#include <functional>

namespace de {

namespace {

constexpr std::size_t mostKept = 10'000;
constexpr int mostLines = 10; // of one definition

std::size_t endOfLine(std::string_view text, std::size_t from) {
    return std::min(text.find('\n', from), text.size());
}
// Without the spaces at its end.
std::string_view lineAt(std::string_view text, std::size_t from) {
    const std::string_view line = text.substr(from, endOfLine(text, from) - from);
    return line.substr(0, line.find_last_not_of(" \t") + 1);
}

// Past the signs of quotes and items of lists, and spaces.
std::size_t skipSigns(std::string_view text, std::size_t at, std::size_t end) {
    while (at < end) {
        const char c = text[at];
        const bool isBeforeSpace = at + 1 < end && (text[at + 1] == ' ' || text[at + 1] == '\t');
        if (c == ' ' || c == '\t' || c == '>' || ((c == '-' || c == '+' || c == '*') && isBeforeSpace)) {
            ++at;
        } else if (c >= '0' && c <= '9') {
            const std::size_t sign = text.find_first_not_of("0123456789", at);
            if (sign >= end || (text[sign] != '.' && text[sign] != ')'))
                return at;
            at = sign + 1;
        } else {
            return at;
        }
    }
    return at;
}

// Whether a line that begins with a bracket may begin a definition. The label can go on in the next line.
bool mayDefine(std::string_view line) {
    for (std::size_t i = 1; i < line.size(); ++i) {
        if (line[i] == '\\')
            ++i;
        else if (line[i] == '[')
            return false;
        else if (line[i] == ']')
            return i + 1 < line.size() && line[i + 1] == ':';
    }
    return true;
}

// Whether md4c finds only definitions there.
bool isInvisible(const std::string& text) {
    MD_PARSER parser{};
    parser.flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH;
    parser.enter_block = [](MD_BLOCKTYPE type, void*, void*) { return type == MD_BLOCK_DOC ? 0 : 1; };
    parser.leave_block = [](MD_BLOCKTYPE, void*, void*) { return 0; };
    parser.enter_span = [](MD_SPANTYPE, void*, void*) { return 1; };
    parser.leave_span = [](MD_SPANTYPE, void*, void*) { return 1; };
    parser.text = [](MD_TEXTTYPE, const MD_CHAR*, MD_SIZE, void*) { return 1; };
    return md_parse(text.data(), static_cast<MD_SIZE>(text.size()), &parser, nullptr) == 0;
}

} // namespace

std::size_t frontMatterIn(std::string_view file) {
    if (lineAt(file, 0) != "---")
        return 0;
    for (std::size_t at = endOfLine(file, 0) + 1; at < file.size(); at = endOfLine(file, at) + 1) {
        const std::string_view line = lineAt(file, at);
        if (line != "---" && line != "...")
            continue;
        do
            at = std::min(endOfLine(file, at) + 1, file.size());
        while (at < file.size() && lineAt(file, at).empty());
        return at;
    }
    return 0;
}

LinkDefinitions::LinkDefinitions(std::string_view source) : source_(source) {
    for (std::size_t at = 0; at < source.size(); at = endOfLine(source, at) + 1) {
        const std::size_t end = endOfLine(source, at);
        const std::size_t start = skipSigns(source, at, end);
        if (start < end && source[start] == '[' && mayDefine(source.substr(start, end - start)))
            lines_.push_back({start, end});
    }
}

void LinkDefinitions::mark(std::string_view piece, bool Line::* as) {
    const char* const place = piece.data();
    const std::less<> isBefore;
    if (place == nullptr || isBefore(place, source_.data()) ||
        !isBefore(place, source_.data() + source_.size()))
        return;
    const auto at = static_cast<std::size_t>(place - source_.data());
    const auto next = std::ranges::upper_bound(lines_, at, {}, &Line::start);
    if (next != lines_.begin() && at < std::prev(next)->end)
        (*std::prev(next)).*as = true;
}

std::string LinkDefinitions::unused(bool& isComplete) const {
    std::string result;
    std::size_t count = 0;
    isComplete = true;
    for (std::size_t i = 0; i < lines_.size(); ++i) {
        const Line& line = lines_[i];
        if (line.isText || line.isUsed)
            continue;
        if (++count > mostKept) {
            isComplete = false;
            break;
        }
        // The address and the title may be in the next lines: as many as belong to it.
        const std::size_t last = i + 1 < lines_.size() ? lines_[i + 1].start : source_.size();
        std::string text, longest;
        std::size_t at = line.start;
        for (int lines = 0; lines < mostLines && at < last; ++lines) {
            const std::size_t end = endOfLine(source_, at);
            if (lineAt(source_, at).empty() || end > last)
                break;
            text += source_.substr(at, end - at);
            text += '\n';
            if (isInvisible(text))
                longest = text;
            at = end + 1;
            while (at < last && (source_[at] == ' ' || source_[at] == '\t' || source_[at] == '>'))
                ++at;
        }
        isComplete = isComplete && !longest.empty();
        result += longest;
    }
    return result;
}

} // namespace de
