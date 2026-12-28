#include "io/rtf/rtf_lexer.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <system_error>

namespace de {

namespace {

bool isLetter(char each) { return (each >= 'a' && each <= 'z') || (each >= 'A' && each <= 'Z'); }
bool isDigit(char each) { return each >= '0' && each <= '9'; }

} // namespace

RtfToken RtfLexer::next() {
    while (at_ < file_.size() && (file_[at_] == '\r' || file_[at_] == '\n'))
        ++at_;
    RtfToken result;
    if (at_ == file_.size())
        return result;
    const std::size_t start = at_;
    switch (file_[at_]) {
    case '{':
        result.kind = RtfToken::Kind::Open;
        ++at_;
        return result;
    case '}':
        result.kind = RtfToken::Kind::Close;
        ++at_;
        return result;
    case '\\':
        ++at_;
        return afterBackslash();
    default:
        at_ = std::min(file_.find_first_of("\\{}\r\n", at_), file_.size());
        result.kind = RtfToken::Kind::Text;
        result.text = file_.substr(start, at_ - start);
        return result;
    }
}

RtfToken RtfLexer::afterBackslash() {
    RtfToken result;
    if (at_ == file_.size())
        return result;
    const std::size_t start = at_;
    if (!isLetter(file_[at_])) {
        result.kind = RtfToken::Kind::Symbol;
        result.byte = static_cast<unsigned char>(file_[at_++]);
        if (result.byte == '\r' && at_ < file_.size() && file_[at_] == '\n')
            ++at_;
        if (result.byte != '\'')
            return result;
        const std::string_view digits = file_.substr(at_, 2);
        const char* const first = digits.data();
        const char* const end = first + digits.size();
        unsigned number = 0;
        if (const auto [read, error] = std::from_chars(first, end, number, 16);
            error == std::errc() && digits.size() == 2 && read == end) {
            result.kind = RtfToken::Kind::Hex;
            result.byte = static_cast<unsigned char>(number);
            at_ += 2;
        }
        return result;
    }
    while (at_ < file_.size() && isLetter(file_[at_]))
        ++at_;
    result.kind = RtfToken::Kind::Word;
    result.text = file_.substr(start, at_ - start);
    const std::size_t sign = at_;
    const bool isNegative = at_ < file_.size() && file_[at_] == '-';
    const std::size_t digits = sign + (isNegative ? 1 : 0);
    std::size_t end = digits;
    while (end < file_.size() && isDigit(file_[end]))
        ++end;
    if (end > digits) {
        int number = 0;
        const auto [read, error] = std::from_chars(file_.data() + digits, file_.data() + end, number);
        if (error != std::errc())
            number = std::numeric_limits<int>::max();
        result.number = isNegative ? -number : number;
        at_ = end;
    }
    if (at_ < file_.size() && file_[at_] == ' ')
        ++at_;
    return result;
}

std::string_view RtfLexer::take(std::size_t count) {
    const std::string_view result = file_.substr(at_, count);
    at_ += result.size();
    return result;
}

} // namespace de
