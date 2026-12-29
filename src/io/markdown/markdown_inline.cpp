#include "io/markdown/markdown_inline.h"

#include "core/text/graphemes.h"
#include "io/base/unicode.h"
#include "io/markdown/markdown_names.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>

namespace de {

namespace {

constexpr std::size_t longestBackticks = 31; // so that the ones around are at most 32, which md4c allows

bool isBlank(char16_t unit) { return unit == u' ' || unit == u'\t'; }
bool isAsciiLetterOrDigit(char16_t unit) {
    return (unit >= u'a' && unit <= u'z') || (unit >= u'A' && unit <= u'Z') || (unit >= u'0' && unit <= u'9');
}
// What counts as a space beside the signs of bold text.
bool isSpace(char16_t unit) {
    return isBlank(unit) || unit == u'\n' || unit == u'\u00A0' || unit == u'\u1680' ||
           (unit >= u'\u2000' && unit <= u'\u200A') || unit == u'\u202F' || unit == u'\u205F' ||
           unit == u'\u3000';
}

// For the rules about signs such as ** beside a character. Other: it depends on the version of Unicode.
enum class Kind : std::uint8_t { Space, Punctuation, Word, Other };
Kind kindOf(std::u16string_view character) {
    const char16_t unit = character.front();
    if (isSpace(unit))
        return Kind::Space;
    if (unit < 0x80)
        return isAsciiLetterOrDigit(unit) || unit == 0x7F ? Kind::Word : Kind::Punctuation;
    return wordAt(std::u16string(character) + u'a', 0).end == character.size() + 1 ? Kind::Word : Kind::Other;
}
std::u16string_view firstOf(std::u16string_view text) {
    return text.substr(0, text.size() > 1 && text[0] >= 0xD800 && text[0] <= 0xDBFF ? 2 : 1);
}
std::u16string_view lastOf(std::u16string_view text) {
    const bool isPair = text.size() > 1 && text.back() >= 0xDC00 && text.back() <= 0xDFFF;
    return text.substr(text.size() - (isPair ? 2 : 1));
}

// As labels of links are compared, or more alike: without spaces and large letters. Of the letters beyond
// ASCII only those matter that mean ASCII ones, as labels in the text with other letters are always escaped.
std::u16string folded(std::u16string_view label) {
    constexpr std::array<std::pair<char16_t, std::u16string_view>, 11> letters{{{u'\u017F', u"s"},
                                                                                {u'\u212A', u"k"},
                                                                                {u'\u00DF', u"ss"},
                                                                                {u'\u1E9E', u"ss"},
                                                                                {u'\uFB00', u"ff"},
                                                                                {u'\uFB01', u"fi"},
                                                                                {u'\uFB02', u"fl"},
                                                                                {u'\uFB03', u"ffi"},
                                                                                {u'\uFB04', u"ffl"},
                                                                                {u'\uFB05', u"st"},
                                                                                {u'\uFB06', u"st"}}};
    std::u16string result;
    for (const char16_t unit : label) {
        const auto letter = std::ranges::find(letters, unit, [](const auto& each) { return each.first; });
        if (letter != letters.end())
            result += letter->second;
        else if (!isSpace(unit))
            result += unit >= u'A' && unit <= u'Z' ? static_cast<char16_t>(unit - u'A' + u'a') : unit;
    }
    return result;
}

std::string entityOf(std::u16string_view character) {
    const char32_t value = utf8At(toUtf8(character), 0).value;
    return "&#" + std::to_string(static_cast<std::uint32_t>(value)) + ";";
}

// Whether an entity such as &amp; starts here.
bool startsEntity(std::u16string_view text) {
    const std::size_t end = text.substr(0, 60).find(u';');
    return end != std::u16string_view::npos && end > 1 &&
           std::ranges::all_of(text.substr(1, end - 1),
                               [](char16_t unit) { return unit == u'#' || isAsciiLetterOrDigit(unit); });
}

constexpr std::array<std::pair<std::uint8_t, std::string_view>, 3> signTexts{
    {{MarkdownLook::Bold, "**"}, {MarkdownLook::Italic, "_"}, {MarkdownLook::Strike, "~~"}}};

std::u16string addressOf(const Link* link) {
    if (link == nullptr)
        return {};
    return link->anchor.empty() ? link->url : link->url + u'#' + link->anchor;
}

// ---- What is written for each part ----

// Pieces of one look, a line break by itself.
using Pieces = std::vector<MarkdownPiece>;

bool isBreak(const MarkdownPiece& piece) { return piece.text == u"\n"; }
bool has(const MarkdownPiece& piece, std::uint8_t mark) { return (piece.look.marks & mark) != 0; }
bool isText(const MarkdownPiece& piece) {
    return !has(piece, MarkdownLook::Code | MarkdownLook::Picture) && !isBreak(piece);
}
bool looksLike(const MarkdownPiece& a, const MarkdownPiece& b) {
    return a.look.marks == b.look.marks && a.look.link == b.look.link;
}

Pieces joined(Pieces pieces, bool keepsBreaks) {
    Pieces result;
    for (MarkdownPiece& piece : pieces) {
        if (piece.text.empty())
            continue;
        if (!result.empty() && looksLike(result.back(), piece) &&
            !(keepsBreaks && (isBreak(piece) || isBreak(result.back()))))
            result.back().text += piece.text;
        else
            result.push_back(std::move(piece));
    }
    return result;
}

// Takes away what cannot be written.
Pieces writable(Pieces pieces) {
    constexpr auto without = [](MarkdownPiece& piece, unsigned marks) {
        piece.look.marks = static_cast<std::uint8_t>(piece.look.marks & ~marks);
    };
    for (MarkdownPiece& piece : pieces)
        if (addressOf(piece.look.link.get()).empty())
            piece.look.link = nullptr;
    pieces = joined(std::move(pieces), false);
    for (MarkdownPiece& piece : pieces) {
        if (has(piece, MarkdownLook::Picture))
            without(piece, picturesIn(piece.text) ? MarkdownLook::Code : MarkdownLook::Picture);
        // In a link that begins a paragraph, "]:" makes a definition of it, and code has no escapes.
        const bool isDefinition = piece.look.link && piece.text.find(u"]:") != std::u16string::npos;
        if (has(piece, MarkdownLook::Code) &&
            (isDefinition || longestRun(piece.text, u'`') > longestBackticks))
            without(piece, MarkdownLook::Code);
    }
    return joined(std::move(pieces), false);
}

// Spaces at the ends of a piece, and line breaks, as pieces of their own.
Pieces split(const Pieces& pieces) {
    Pieces result;
    for (const MarkdownPiece& piece : pieces) {
        if (has(piece, MarkdownLook::Picture)) {
            result.push_back(piece);
            continue;
        }
        std::u16string_view rest(piece.text);
        const auto take = [&](std::size_t length) {
            if (length > 0)
                result.push_back({std::u16string(rest.substr(0, length)), piece.look});
            rest.remove_prefix(length);
        };
        while (!rest.empty()) {
            const std::size_t line = std::min(rest.find(u'\n'), rest.size());
            const auto isInk = [](char16_t unit) { return !isSpace(unit); };
            const std::u16string_view inLine = rest.substr(0, line);
            const auto first = std::ranges::find_if(inLine, isInk);
            const auto start = static_cast<std::size_t>(first - inLine.begin());
            std::size_t end = line;
            while (end > start && isSpace(inLine[end - 1]))
                --end;
            take(start);
            take(end - start);
            take(line - std::max(start, end));
            take(std::min<std::size_t>(rest.size(), 1)); // the line break
        }
    }
    return result;
}

std::uint8_t allOf(const std::vector<std::uint8_t>& marks) {
    unsigned all = 0;
    for (const std::uint8_t mark : marks)
        all |= mark;
    return static_cast<std::uint8_t>(all);
}

// The signs that end and begin between two pieces of one link, when `open` are open.
struct Signs {
    std::vector<std::uint8_t> closed, opened;
};
Signs signsBetween(const std::vector<std::uint8_t>& open, std::uint8_t wanted) {
    Signs result;
    std::size_t stays = 0;
    while (stays < open.size() && (open[stays] & wanted) != 0)
        ++stays;
    result.closed.assign(open.rbegin(), open.rend() - static_cast<std::ptrdiff_t>(stays));
    const std::uint8_t kept = allOf({open.begin(), open.begin() + static_cast<std::ptrdiff_t>(stays)});
    for (const auto& mark : signTexts | std::views::keys)
        if ((wanted & mark) != 0 && (kept & mark) == 0)
            result.opened.push_back(mark);
    return result;
}

// The look after a piece with this one: which marks are open, the outermost first.
void change(std::vector<std::uint8_t>& open, const Signs& signs) {
    open.resize(open.size() - signs.closed.size());
    open.insert(open.end(), signs.opened.begin(), signs.opened.end());
}

// The signs around bold text may not stand between it and a space, so spaces are bold only between bold text.
void levelSpaces(Pieces& pieces) {
    const auto isSpaces = [&](std::size_t i) {
        return !has(pieces[i], MarkdownLook::Picture) && isSpace(pieces[i].text.front()) &&
               isSpace(pieces[i].text.back());
    };
    for (std::size_t from = 0; from < pieces.size(); ++from) {
        if (!isSpaces(from))
            continue;
        const Ref<Link> link = pieces[from].look.link;
        std::size_t to = from;
        unsigned marks = 0xFF;
        for (; to < pieces.size() && isSpaces(to) && pieces[to].look.link == link; ++to) {
            marks &= pieces[to].look.marks;
            if (isBreak(pieces[to]))
                marks &= ~unsigned{MarkdownLook::Code};
        }
        for (const std::size_t beside : {from - 1, to}) // -1 is past the end
            marks &=
                beside < pieces.size() && pieces[beside].look.link == link ? pieces[beside].look.marks : 0U;
        for (std::size_t i = from; i < to; ++i)
            pieces[i].look.marks = static_cast<std::uint8_t>(marks);
        from = to - 1;
    }

    // Nor may a sign begin again there because one around it has ended.
    std::vector<std::uint8_t> open;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (i > 0 && pieces[i].look.link != pieces[i - 1].look.link)
            open.clear();
        MarkdownLook& look = pieces[i].look;
        Signs signs = signsBetween(open, look.marks);
        if (isSpaces(i)) {
            look.marks = static_cast<std::uint8_t>(look.marks & ~unsigned{allOf(signs.opened)});
            signs.opened.clear();
        }
        change(open, signs);
    }
}

class InlineWriter {
public:
    InlineWriter(std::string& out, std::u16string& seen, const Pieces& pieces, MarkdownPlace place,
                 std::string_view prefix, const LinkLabels& labels)
        : out_(out), seen_(seen), pieces_(pieces), place_(place), prefix_(prefix), labels_(labels) {}

    void write() {
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const std::vector<std::uint8_t> closed = changeLook(i);
            const MarkdownPiece& piece = pieces_[i];
            if (isBreak(piece))
                writeBreak(i);
            else if (has(piece, MarkdownLook::Picture))
                writePictures(piece.text);
            else if (has(piece, MarkdownLook::Code))
                writeCode(piece.text);
            else
                writeText(i, closed);
            if (!has(piece, MarkdownLook::Picture))
                appendSeen(seen_, piece.text);
        }
        changeLook(pieces_.size());
    }

private:
    const MarkdownPiece* at(std::size_t index) const {
        return index < pieces_.size() ? &pieces_[index] : nullptr;
    }

    // ---- Signs ----

    // Whether a character beside these signs has to be written as an entity, which counts as punctuation.
    // `inner` is the piece on their other side.
    static bool mustHide(std::u16string_view outer, std::u16string_view inner, bool isInnerText,
                         std::uint8_t marks) {
        const Kind kind = kindOf(outer);
        if (marks == 0 || kind == Kind::Space || kind == Kind::Punctuation)
            return false;
        const bool isInWord = kind == Kind::Word && isInnerText && kindOf(inner) == Kind::Word;
        return !isInWord || marks != MarkdownLook::Bold;
    }

    // Whether a piece of one character may be an entity because of what is behind it.
    bool mayBeEntity(std::size_t index) const {
        const MarkdownPiece &piece = pieces_[index], *const after = at(index + 1);
        return firstOf(piece.text).size() == piece.text.size() && after &&
               (piece.look.marks & after->look.marks) == piece.look.marks;
    }

    void sign(std::uint8_t mark) {
        for (const auto& [each, text] : signTexts)
            if (each == mark)
                out_ += text;
        isLineStart_ = false;
    }

    // From the look of the piece before to that of this one. Gives the marks that ended right before it, if
    // nothing else is between.
    std::vector<std::uint8_t> changeLook(std::size_t index) {
        const MarkdownPiece* const now = at(index);
        const Link* const link = now ? now->look.link.get() : nullptr;
        const std::uint8_t wanted = now ? now->look.marks : std::uint8_t{0};
        const bool isOtherLink = link != link_;
        const Signs change = signsBetween(open_, isOtherLink ? std::uint8_t{0} : wanted);
        for (const std::uint8_t mark : change.closed) {
            sign(mark);
            open_.pop_back();
        }
        std::vector<std::uint8_t> opened = change.opened;
        if (isOtherLink) {
            if (link_)
                endLink(*link_);
            link_ = link;
            if (link_) {
                if (out_.ends_with('!'))
                    out_.insert(out_.size() - 1, 1, '\\');
                out_ += '[';
                isLineStart_ = false;
            }
            opened = signsBetween({}, wanted).opened;
        }
        for (const std::uint8_t mark : opened) {
            sign(mark);
            open_.push_back(mark);
        }
        return isOtherLink || !opened.empty() ? std::vector<std::uint8_t>{} : change.closed;
    }

    // ---- Links and pictures ----

    void endLink(const Link& link) {
        out_ += "](";
        writeAddress(addressOf(&link));
        if (!link.tooltip.empty()) {
            out_ += " \"";
            for (std::size_t i = 0; i < link.tooltip.size(); ++i) {
                const char16_t unit = link.tooltip[i];
                if (isSpace(unit) && unit < 0x80)
                    out_ += ' ';
                else
                    writeEscaped(link.tooltip, i, u"\\\"`[]<|");
            }
            out_ += '"';
        }
        out_ += ')';
    }

    void writeAddress(std::u16string_view address) {
        const bool isBare = !address.empty() && std::ranges::none_of(address, [](char16_t unit) {
            return unit == u' ' || unit == u'(' || unit == u')' || unit == u'<' || unit == u'>';
        });
        out_ += isBare ? "" : "<";
        for (std::size_t i = 0; i < address.size(); ++i) {
            if (address[i] == u'\n')
                out_ += "%0A";
            else if (address[i] == u'\t')
                out_ += "%09";
            else if (address[i] == u'\x7F')
                out_ += "%7F";
            else
                writeEscaped(address, i, u"\\`[]<>|");
        }
        out_ += isBare ? "" : ">";
    }

    void writePictures(std::u16string_view text) {
        for (const PictureName& picture : picturesIn(text).value_or(std::vector<PictureName>())) {
            out_ += "![";
            for (std::size_t i = 0; i < picture.alt.size(); ++i)
                writeEscaped(picture.alt, i, markup);
            out_ += "](";
            writeAddress(picture.address);
            out_ += ')';
        }
        isLineStart_ = false;
    }

    // ---- Text ----

    static constexpr std::u16string_view markup = u"\\*_`~[]<|";

    // The character at `i`, or half of one, with a backslash if it is one of `special` or starts an entity.
    void writeEscaped(std::u16string_view text, std::size_t i, std::u16string_view special) {
        const char16_t unit = text[i];
        const bool isSpecial = special.find(unit) != std::u16string_view::npos;
        const bool isHarmless =
            (unit == u'<' && special == markup && i + 1 < text.size() && isBlank(text[i + 1])) ||
            (unit == u'|' && place_ != MarkdownPlace::Cell);
        if ((isSpecial && !isHarmless) || (unit == u'&' && startsEntity(text.substr(i))))
            out_ += '\\';
        write(text.substr(i, 1));
    }
    // Keeps the first half of a surrogate pair until the other one comes.
    void write(std::u16string_view unit) {
        half_ += unit;
        if (half_.back() >= 0xD800 && half_.back() <= 0xDBFF)
            return;
        out_ += toUtf8(std::exchange(half_, {}));
    }

    void writeText(std::size_t index, const std::vector<std::uint8_t>& closed) {
        std::u16string_view text(pieces_[index].text);
        const MarkdownPiece* const before = at(index - 1); // -1 is past the end
        const MarkdownPiece* const after = at(index + 1);

        const std::u16string_view first = firstOf(text), last = lastOf(text);
        const bool hidesFirst = (isLineStart_ && isBlank(text.front())) ||
                                (before && mustHide(first, lastOf(before->text),
                                                    isText(*before) && !endsWithEntity_, allOf(closed)));
        bool hidesLast = isBlank(text.back()) && (!after || isLineBreak(index + 1));
        if (after && after->look.link == pieces_[index].look.link) {
            const Signs next = signsBetween(open_, after->look.marks);
            hidesLast =
                hidesLast || (next.closed.empty() &&
                              mustHide(last, firstOf(after->text), isText(*after) && !mayBeEntity(index + 1),
                                       allOf(next.opened)));
        }
        const bool isOne = first.size() == text.size();
        if (hidesFirst || (isOne && hidesLast)) {
            out_ += entityOf(first);
            text.remove_prefix(first.size());
            isLineStart_ = false;
        }
        endsWithEntity_ = text.empty() || hidesLast;
        if (text.empty())
            return;
        const bool endsHidden = hidesLast && !isOne;
        const std::size_t end = text.size() - (endsHidden ? last.size() : 0);
        const std::vector<bool> plain =
            plainBrackets(text, after && !isBreak(*after), pieces_[index].look.link != nullptr);
        std::size_t i = isLineStart_ ? writeLineStart(text) : 0;
        for (; i < end; ++i) {
            if (place_ == MarkdownPlace::Heading && !after && i + 1 == text.size() && text[i] == u'#')
                out_ += '\\'; // else it closes the heading
            if ((!plain.empty() && plain[i]) || isPlain(text.substr(0, end), i))
                write(text.substr(i, 1));
            else
                writeEscaped(text, i, markup);
        }
        if (endsHidden)
            out_ += entityOf(last);
        isLineStart_ = false;
    }

    // Whether a backslash or a line below cannot be markup there. What is beside it has to be in `text`, as
    // nobody knows how the rest is written.
    bool isPlain(std::u16string_view text, std::size_t i) const {
        if (text[i] == u'\\')
            return i + 1 < text.size() &&
                   (text[i + 1] >= 0x80 || isBlank(text[i + 1]) || isAsciiLetterOrDigit(text[i + 1]));
        if (text[i] != u'_')
            return false;
        std::size_t start = i, end = i;
        while (start > 0 && text[start - 1] == u'_')
            --start;
        while (end < text.size() && text[end] == u'_')
            ++end;
        // Behind a word it can only end something.
        return start > 0 && end < text.size() && kindOf(lastOf(text.substr(0, start))) == Kind::Word &&
               (kindOf(firstOf(text.substr(end))) == Kind::Word ||
                std::ranges::find(open_, std::uint8_t{MarkdownLook::Italic}) == open_.end());
    }

    // Which characters are brackets that cannot make a link or a definition. Empty: none.
    std::vector<bool> plainBrackets(std::u16string_view text, bool goesOn, bool isInLink) const {
        std::vector<bool> result;
        if (isInLink || text.find(u']') == std::u16string_view::npos)
            return result;
        result.resize(text.size());
        std::vector<std::size_t> open;
        std::size_t lastOpen = 0; // which has no other one behind it, if it is the last of `open`
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == u'[') {
                open.push_back(lastOpen = i);
            } else if (text[i] == u']' && !open.empty()) {
                const std::size_t start = open.back();
                open.pop_back();
                const std::u16string_view behind = text.substr(i + 1);
                const bool isLink = behind.empty() ? goesOn : behind.front() == u'(';
                const bool isDefinition =
                    start == 0 && isLineStart_ && behind.starts_with(u':') && mayBeAddress(behind.substr(1));
                // A label has no brackets.
                const bool isLabel = start == lastOpen && mayBeLabel(text.substr(start + 1, i - start - 1));
                if (!isLink && !isDefinition && !isLabel)
                    result[start] = result[i] = true;
            }
        }
        return result;
    }
    // Whether an address and nothing else but a title is there.
    static bool mayBeAddress(std::u16string_view text) {
        const auto skip = [&](bool blanks) {
            while (!text.empty() && isBlank(text.front()) == blanks)
                text.remove_prefix(1);
        };
        skip(true);
        if (text.starts_with(u'<'))
            return true;
        skip(false);
        skip(true);
        return text.empty() || std::u16string_view(u"\"'(").find(text.front()) != std::u16string_view::npos;
    }
    bool mayBeLabel(std::u16string_view text) const {
        const bool isSimple = std::ranges::all_of(text, [](char16_t unit) {
            return unit < 0x80 && std::u16string_view(u"\\*_`~<|&").find(unit) == std::u16string_view::npos;
        });
        return !labels_.empty() && (!isSimple || labels_.contains(folded(text)));
    }

    // Writes what would begin a list, a heading or the like, and gives how much that was.
    std::size_t writeLineStart(std::u16string_view text) {
        if (place_ == MarkdownPlace::Heading || place_ == MarkdownPlace::Cell)
            return 0;
        const auto take = [&](std::size_t length) {
            out_ += toUtf8(text.substr(0, length));
            return length;
        };
        if (std::u16string_view(u"#>-+=|").find(text.front()) != std::u16string_view::npos ||
            text.starts_with(u":-")) {
            out_ += '\\';
            return take(1);
        }
        std::size_t digits = 0;
        while (digits < text.size() && text[digits] >= u'0' && text[digits] <= u'9')
            ++digits;
        if (digits == 0 || digits > 9 || digits == text.size() ||
            (text[digits] != u'.' && text[digits] != u')') ||
            (digits + 1 < text.size() && !isBlank(text[digits + 1])))
            return 0;
        take(digits);
        out_ += '\\';
        return digits;
    }

    void writeCode(std::u16string_view text) {
        const std::string around(longestRun(text, u'`') + 1, '`');
        const bool isPadded = text.front() == u'`' || text.back() == u'`' ||
                              (text.front() == u' ' && text.back() == u' ' &&
                               text.find_first_not_of(u' ') != std::u16string_view::npos);
        out_ += around;
        out_ += isPadded ? " " : "";
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == u'|' && place_ == MarkdownPlace::Cell)
                out_ += '\\';
            write(text.substr(i, 1));
        }
        out_ += isPadded ? " " : "";
        out_ += around;
        isLineStart_ = false;
    }

    // A line break that has text on both sides, as a line of the file.
    bool isLineBreak(std::size_t index) const {
        const MarkdownPiece *const before = at(index - 1), *const after = at(index + 1);
        return isBreak(pieces_[index]) && before && after && !isBreak(*before) && !isBreak(*after) &&
               place_ != MarkdownPlace::Heading && place_ != MarkdownPlace::Cell;
    }
    void writeBreak(std::size_t index) {
        if (!isLineBreak(index)) {
            out_ += "&#10;";
            isLineStart_ = false;
            return;
        }
        out_ += "\\\n";
        out_ += prefix_;
        isLineStart_ = true;
    }

    std::string& out_;
    std::u16string& seen_;
    const Pieces& pieces_;
    MarkdownPlace place_;
    std::string_view prefix_;
    const LinkLabels& labels_;
    std::vector<std::uint8_t> open_; // the outermost first
    const Link* link_ = nullptr;
    std::u16string half_;
    bool isLineStart_ = true, endsWithEntity_ = false;
};

} // namespace

std::size_t longestRun(std::u16string_view text, char16_t of) {
    std::size_t longest = 0, now = 0;
    for (const char16_t unit : text) {
        now = unit == of ? now + 1 : 0;
        longest = std::max(longest, now);
    }
    return longest;
}

LinkLabels labelsOf(std::string_view definitions) {
    LinkLabels result;
    for (std::size_t at = 0; at < definitions.size(); at = definitions.find('\n', at) + 1) {
        std::size_t end = at + 1;
        while (end < definitions.size() && definitions[end] != ']')
            end += definitions[end] == '\\' ? 2 : 1;
        if (definitions[at] == '[' && end < definitions.size())
            result.insert(folded(toUtf16(definitions.substr(at + 1, end - at - 1))));
        if (definitions.find('\n', at) == std::string_view::npos)
            break;
    }
    return result;
}

void appendSeen(std::u16string& seen, std::u16string_view text) {
    std::ranges::copy_if(text, std::back_inserter(seen), [](char16_t unit) { return !isSpace(unit); });
}

void appendMarkdown(std::string& out, std::u16string& seen, std::vector<MarkdownPiece> pieces,
                    MarkdownPlace place, std::string_view prefix, const LinkLabels& labels) {
    pieces = split(writable(std::move(pieces)));
    levelSpaces(pieces);
    pieces = joined(std::move(pieces), true);
    InlineWriter(out, seen, pieces, place, prefix, labels).write();
}

} // namespace de
