#pragma once

#include "core/edit/editor.h"
#include "core/model/document.h"
#include "support/build.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Documents with a selection as readable text, for tables of small cases:
//
//     Hc{one *bold* t[wo} T({a}|{b} / {c}{d]}|{}) {end}
//
// Blocks    {...} paragraph, T(cell | cell / next row) table, T() one without rows, W(...) Wrapper, F(...)
// FieldBlock, O opaque. Before {  H, L, N or Q style (Heading, whose next style is Normal; ListItem, which is
// in list 1; Quote),
//           c centred, n<number> list, l<number> list level, i indented; c, n, l and i are direct.
// After }   S section break, b bold mark; p and q tracked change of the paragraph by Ann and by Bo.
// In {...}  [ anchor and ] head of the selection, ^ both; *bold* $italic$ _link_; ( and ) inline content
//           control; ~ line break, % page break, # note reference, <1 =1 >1 field markers of
//           pair 1.
// Tracked   +inserted by Ann+ &by Bo&, -deleted by Ann- @by Bo@, "formatted by Ann" `by Bo`: in {...} around
//           text, after } of the mark, the first four before the first cell of a row, and these after a colon
//           before the content of a cell: T(+{of a new row} / :+{of a new column}|:-{of a deleted one}).
//           What was before a change of formatting reads as plain. Everybody but Bo prints as Ann.
//
// List 1 is numbered and list 2 bulleted, with nine levels each.
namespace de::test {

struct Marked {
    Document document;
    Selection selection;
};

namespace notation {

inline Ref<RevisionMarks> insertedByAnn() {
    static const Ref<RevisionMarks> marks =
        ref(RevisionMarks{ChangeMark{ref(RevisionInfo{u"Ann", "2026"}), {}}, {}, {}});
    return marks;
}

// The signs of tracked changes, and which of them hold for some marks.
inline constexpr std::string_view revisionSigns = "+&-@\"`";
using RevisionFlags = std::array<bool, revisionSigns.size()>;

// Who inserted what has these marks, and when, or null if it was not inserted.
inline Ref<RevisionInfo> insertionOf(const Ref<RevisionMarks>& marks) {
    return marks && marks->inserted ? marks->inserted->info : nullptr;
}

// The same for deleting.
inline Ref<RevisionInfo> deletionOf(const Ref<RevisionMarks>& marks) {
    return marks && marks->deleted ? marks->deleted->info : nullptr;
}

inline Ref<RevisionInfo> infoOf(bool isBo) {
    return isBo ? ref(RevisionInfo{u"Bo", "2026"}) : insertionOf(insertedByAnn());
}

inline Ref<RevisionMarks> marksOf(const RevisionFlags& flags) {
    if (flags == RevisionFlags{})
        return nullptr;
    if (flags == RevisionFlags{true})
        return insertedByAnn();
    RevisionMarks result;
    if (flags[0] || flags[1])
        result.inserted = ChangeMark{infoOf(flags[1]), {}};
    if (flags[2] || flags[3])
        result.deleted = ChangeMark{infoOf(flags[3]), {}};
    if (flags[4] || flags[5])
        result.formatted = ref(PropsChange<RunProps>{infoOf(flags[5]), emptyOf<RunProps>()});
    return ref(std::move(result));
}

inline RevisionFlags flagsOf(const Ref<RevisionMarks>& marks) {
    RevisionFlags result{};
    const auto set = [&result](std::size_t first, const Ref<RevisionInfo>& info) {
        result.at(first + (info->author == u"Bo" ? 1 : 0)) = true;
    };
    if (marks && marks->inserted)
        set(0, marks->inserted->info);
    if (marks && marks->deleted)
        set(2, marks->deleted->info);
    if (marks && marks->formatted)
        set(4, marks->formatted->info);
    return result;
}

// Switches the flag of the sign, if it is one.
inline bool toggle(RevisionFlags& flags, char16_t sign) {
    const std::size_t index = sign < 0x7F ? revisionSigns.find(static_cast<char>(sign)) : std::string::npos;
    if (index == std::string::npos)
        return false;
    flags.at(index) = !flags.at(index);
    return true;
}

inline Document emptyDocument() {
    Document result;
    StyleSheet sheet;
    const auto add = [&sheet](StyleId id, std::optional<StyleId> next, ParagraphProps props) {
        Style style;
        style.isDefault = id == "Normal";
        style.id = std::move(id);
        style.next = std::move(next);
        style.paragraph = ref(std::move(props));
        sheet.styles.push_back(ref(std::move(style)));
    };
    add("Normal", {}, {});
    add("Heading", "Normal", {});
    add("Quote", "Quote", {});
    add("ListItem", {}, only(&ParagraphProps::numbering, NumId{1}));
    Style strong;
    strong.id = "Strong";
    strong.kind = StyleKind::Character;
    sheet.styles.push_back(ref(std::move(strong)));
    result.styles = ref(std::move(sheet));

    Numbering numbering;
    for (std::uint64_t id = 1; id <= 2; ++id) {
        AbstractNumbering list;
        list.id = {id};
        for (std::uint32_t level = 0; level <= 8; ++level) {
            NumberingLevel each;
            each.level = level;
            each.format = id == 1 ? NumberFormat::Decimal : NumberFormat::Bullet;
            list.levels.push_back(std::move(each));
        }
        numbering.abstracts.push_back(std::move(list));
        numbering.instances.push_back({{id}, {id}, {}});
    }
    result.numbering = ref(std::move(numbering));
    return result;
}

class Parser {
public:
    static constexpr StoryId noteStory{2};

    explicit Parser(std::u16string_view text) : text_(text) {}

    Marked parse() {
        Story body{{1}, StoryKind::Body, BlockList(blocks()), {}};
        if (at_ != text_.size())
            throw std::invalid_argument("notation: a closing bracket too many");
        Marked result{emptyDocument(), {anchor_, head_}};
        result.document.stories = ref(StoryMap({ref(std::move(body))}));
        if (hasNote_) {
            Paragraph note = p(u"note");
            note.id = {200000};
            result.document =
                withStory(result.document, {noteStory, StoryKind::Footnote, test::blocks(note), {}});
        }
        result.document.anchors = ref(AnchorTable(std::move(controls_)));
        return result;
    }

private:
    char16_t peek() {
        while (at_ < text_.size() && text_[at_] == u' ')
            ++at_;
        return at_ < text_.size() ? text_[at_] : u'\0';
    }
    bool take(char16_t expected) {
        if (peek() != expected)
            return false;
        ++at_;
        return true;
    }
    void need(char16_t expected) {
        if (!take(expected))
            throw std::invalid_argument("notation: a bracket is missing at " + std::to_string(at_));
    }
    std::uint64_t number() {
        std::uint64_t result = 0;
        for (; at_ < text_.size() && text_[at_] >= u'0' && text_[at_] <= u'9'; ++at_)
            result = result * 10 + (text_[at_] - u'0');
        return result;
    }
    BlockId newId() { return {nextId_++}; }

    std::vector<Block> blocks() {
        std::vector<Block> result;
        for (char16_t next = peek(); next != u'\0' && next != u')' && next != u'|' && next != u'/';
             next = peek()) {
            if (take(u'T'))
                result.push_back(tableOf());
            else if (take(u'W'))
                result.push_back(holder(Wrapper()));
            else if (take(u'F'))
                result.push_back(holder(contents()));
            else if (take(u'O'))
                result.push_back(opaqueOf());
            else
                result.push_back(paragraph());
        }
        return result;
    }
    template <class Node> Block holder(Node node) {
        node.id = newId();
        need(u'(');
        node.children = BlockList(blocks());
        need(u')');
        return ref(std::move(node));
    }
    Block opaqueOf() {
        OpaqueBlock result = opaque();
        result.id = newId();
        return ref(std::move(result));
    }
    Block tableOf() {
        Table result;
        result.id = newId();
        need(u'(');
        if (take(u')')) // no rows
            return ref(std::move(result));
        do {
            Row line;
            line.id = newId();
            RevisionFlags flags{};
            while (toggle(flags, peek()))
                ++at_;
            line.marks = marksOf(flags);
            do {
                Cell each;
                each.id = newId();
                flags = {};
                for (bool isMarked = take(u':'); isMarked && toggle(flags, peek());)
                    ++at_;
                each.marks = marksOf(flags);
                each.children = BlockList(blocks());
                line.cells.push_back(ref(std::move(each)));
            } while (take(u'|'));
            result.grid.resize(std::max(result.grid.size(), line.cells.size()), fromPoints(72));
            result.rows.push_back(ref(std::move(line)));
        } while (take(u'/'));
        need(u')');
        return ref(std::move(result));
    }

    Block paragraph() {
        Paragraph result;
        result.id = newId();
        ParagraphProps props;
        while (!take(u'{')) {
            switch (text_.at(at_++)) {
            case u'H':
                props.style = "Heading";
                break;
            case u'L':
                props.style = "ListItem";
                break;
            case u'N':
                props.style = "Normal";
                break;
            case u'Q':
                props.style = "Quote";
                break;
            case u'c':
                props.alignment = Alignment::Center;
                break;
            case u'n':
                props.numbering = NumId{number()};
                break;
            case u'l':
                props.numberingLevel = static_cast<std::uint32_t>(number());
                break;
            case u'i':
                props.indentStart = fromPoints(10);
                break;
            default:
                throw std::invalid_argument("notation: unknown letter before " + std::to_string(at_));
            }
        }
        result.props = ref(std::move(props));
        content(result);
        RevisionFlags flags{};
        for (;; ++at_) {
            const char16_t flag = at_ < text_.size() ? text_[at_] : u'\0';
            if (flag == u'S')
                result.mark.sectionBreak = ref(SectionProps{});
            else if (flag == u'b')
                result.mark.props = ref(bold());
            else if (flag == u'p' || flag == u'q')
                result.propsChange =
                    ref(PropsChange<ParagraphProps>{infoOf(flag == u'q'), emptyOf<ParagraphProps>()});
            else if (!toggle(flags, flag))
                break;
        }
        result.mark.marks = marksOf(flags);
        return ref(std::move(result));
    }

    void content(Paragraph& result) {
        std::vector<Piece> pieces;
        std::vector<std::uint32_t> open;
        RunProps look;
        Run run;
        RevisionFlags flags{};
        std::uint32_t offset = 0;
        const auto add = [&](Piece piece) {
            piece.run = run;
            piece.run.props = ref(look);
            offset += static_cast<std::uint32_t>(piece.text.size());
            pieces.push_back(std::move(piece));
        };
        const auto turn = [](std::optional<bool>& value) {
            value = value ? std::nullopt : std::optional(true);
        };
        for (char16_t unit = text_.at(at_++); unit != u'}'; unit = text_.at(at_++)) {
            const Position here{result.id, offset};
            switch (unit) {
            case u'[':
                anchor_ = here;
                break;
            case u']':
                head_ = here;
                break;
            case u'^':
                anchor_ = head_ = here;
                break;
            case u'*':
                turn(look.bold);
                break;
            case u'$':
                turn(look.italic);
                break;
            case u'_':
                run.link = run.link ? nullptr : ref(Link{u"https://example.org", {}, {}});
                break;
            case u'(':
                open.push_back(offset);
                break;
            case u')':
                controls_.push_back(
                    {{{controls_.size() + 1}, AnchorKind::InlineWrapper, {result.id, open.back()}, here},
                     ref(AnchorPayload{{}, ref(OpaqueXml{"<w:sdt/>", {}, {}, {}, {}}), {}})});
                open.pop_back();
                break;
            case u'%':
                add(obj(Break{}));
                break;
            case u'#':
                add(obj(NoteRef{noteStory, false}));
                hasNote_ = true;
                break;
            case u'<':
            case u'=':
            case u'>': {
                OpaqueInline marker;
                marker.role = unit == u'<'   ? MarkerRole::FieldBegin
                              : unit == u'=' ? MarkerRole::FieldSeparate
                                             : MarkerRole::FieldEnd;
                marker.pair = {number()};
                add(obj(marker));
                break;
            }
            default:
                if (toggle(flags, unit))
                    run.marks = marksOf(flags);
                else
                    add(r(std::u16string(1, unit == u'~' ? u'\n' : unit)));
            }
        }
        InlineSlice slice = test::slice(pieces);
        result.text = std::move(slice.text);
        result.runs = std::move(slice.runs);
        result.objects = std::move(slice.objects);
    }

    std::u16string_view text_;
    std::size_t at_ = 0;
    std::uint64_t nextId_ = 1;
    Position anchor_, head_;
    bool hasNote_ = false;
    std::vector<AnchorRecord> controls_;
};

class Printer {
public:
    // Without `tellsAuthors`, text and paragraph ends with any tracked change just get a +, and nothing else
    // tells of one. This is the form for the reports of tests/property. It cannot be parsed, and also has all
    // the other formatting that their edits use: f and a length for the indent of the first line, s
    // for the space before, and {18pt h7 Strong} where the size, the highlight or the style of text changes.
    Printer(const Document& document, const Selection& selection, bool tellsAuthors = false)
        : document_(document), selection_(selection), tellsAuthors_(tellsAuthors) {}

    std::string blocks(const BlockList& list) {
        std::string result;
        for (const Block& child : list) {
            if (!result.empty())
                result += ' ';
            result += std::visit([this](const auto& node) { return this->print(*node); }, child);
        }
        return result;
    }

private:
    std::string print(const Wrapper& node) { return "W(" + blocks(node.children) + ")"; }
    std::string print(const FieldBlock& node) { return "F(" + blocks(node.children) + ")"; }
    std::string print(const OpaqueBlock& /*node*/) { return "O"; }
    std::string print(const Table& node) {
        std::string result = "T(";
        for (const Ref<Row>& line : node.rows) {
            result += line == node.rows.front() ? "" : " / ";
            if (tellsAuthors_)
                result += signs(line->marks);
            for (const Ref<Cell>& each : line->cells) {
                result += each == line->cells.front() ? "" : " | ";
                if (tellsAuthors_ && each->marks)
                    result += ":" + signs(each->marks);
                result += blocks(each->children);
            }
        }
        return result + ")";
    }

    std::string print(const Paragraph& node) {
        const ParagraphProps& props = *node.props;
        std::string result = props.style ? props.style->substr(0, 1) : "";
        if (props.alignment == Alignment::Center)
            result += 'c';
        if (props.numbering)
            result += "n" + std::to_string(props.numbering->value);
        if (props.numberingLevel)
            result += "l" + std::to_string(*props.numberingLevel);
        if (props.indentStart)
            result += 'i';
        if (!tellsAuthors_ && props.indentFirstLine)
            result += "f" + points(*props.indentFirstLine);
        if (!tellsAuthors_ && props.spaceBefore)
            result += "s" + points(*props.spaceBefore);
        result += "{" + content(node) + "}";
        if (node.mark.sectionBreak)
            result += 'S';
        if (node.mark.props->bold == true)
            result += 'b';
        if (const std::string look = otherLook(*node.mark.props); !tellsAuthors_ && look != "{}")
            result += look;
        result += signs(node.mark.marks);
        if (tellsAuthors_ && node.propsChange)
            result += node.propsChange->info->author == u"Bo" ? 'q' : 'p';
        return result;
    }
    // Whole points, or else the length itself: random documents have tiny ones to tell paragraphs apart.
    static std::string points(Emu length) {
        const bool isWhole = length % fromPoints(1) == 0;
        return isWhole ? std::to_string(length / fromPoints(1)) + "pt" : std::to_string(length) + "emu";
    }
    static std::string otherLook(const RunProps& props) {
        std::string result;
        if (props.size)
            result += " " + points(*props.size);
        if (props.highlight)
            result += " h" + std::to_string(static_cast<int>(*props.highlight));
        if (props.style)
            result += " " + *props.style;
        return "{" + (result.empty() ? result : result.substr(1)) + "}";
    }
    RevisionFlags shown(const Ref<RevisionMarks>& marks) const {
        return tellsAuthors_ ? flagsOf(marks) : RevisionFlags{marks != nullptr};
    }
    std::string signs(const Ref<RevisionMarks>& marks) const {
        const RevisionFlags flags = shown(marks);
        std::string result;
        for (std::size_t i = 0; i < flags.size(); ++i)
            if (flags.at(i))
                result += revisionSigns[i];
        return result;
    }

    std::string content(const Paragraph& node) {
        std::string result;
        std::size_t object = 0;
        Run last;
        auto run = node.runs.begin();
        for (std::uint32_t i = 0; i <= node.text.size(); ++i) {
            const Position here{node.id, i};
            if (run != node.runs.end() && run->end == i)
                ++run;
            const Run now = run == node.runs.end() ? Run() : *run;
            const auto look = [](const Run& each) {
                return std::array{each.props->bold == true, each.props->italic == true};
            };
            for (const auto& [index, sign] : {std::pair{0U, '*'}, std::pair{1U, '$'}})
                if (look(last)[index] != look(now)[index])
                    result += sign;
            if (const std::string other = otherLook(*now.props);
                !tellsAuthors_ && other != otherLook(*last.props))
                result += other;
            const RevisionFlags before = shown(last.marks);
            const RevisionFlags flags = shown(now.marks);
            for (std::size_t sign = 0; sign < flags.size(); ++sign)
                if (before.at(sign) != flags.at(sign))
                    result += revisionSigns[sign];
            if (last.link != now.link)
                result.append(last.link && now.link ? 2 : 1, '_');
            last = now;

            std::string starts;
            for (const Anchor& each : document_.anchors->anchors()) {
                if (each.kind != AnchorKind::InlineWrapper)
                    continue;
                if (each.start == here && each.end == here)
                    starts += "()";
                else if (each.start == here)
                    starts += '(';
                else if (each.end == here)
                    result += ')';
            }
            result += starts;
            if (selection_.anchor == here && selection_.head == here)
                result += '^';
            else if (selection_.anchor == here)
                result += '[';
            else if (selection_.head == here)
                result += ']';
            if (i < node.text.size())
                result +=
                    node.text[i] == objectCharacter ? print(node.objects.at(object++)) : letter(node.text[i]);
        }
        return result;
    }
    static std::string letter(char16_t unit) {
        if (unit == u'\n')
            return "~";
        if (unit >= 0x20 && unit < 0x7F)
            return {static_cast<char>(unit)};
        return "\\" + std::to_string(static_cast<unsigned>(unit)) + ";";
    }
    static std::string print(const InlineObject& object) {
        if (std::holds_alternative<Ref<Break>>(object))
            return "%";
        if (std::holds_alternative<Ref<NoteRef>>(object))
            return "#";
        const auto* marker = std::get_if<Ref<OpaqueInline>>(&object);
        if (!marker || (*marker)->role == MarkerRole::None)
            return "?";
        const std::string sign = (*marker)->role == MarkerRole::FieldBegin      ? "<"
                                 : (*marker)->role == MarkerRole::FieldSeparate ? "="
                                                                                : ">";
        return sign + std::to_string((*marker)->pair.value);
    }

    const Document& document_;
    const Selection& selection_;
    bool tellsAuthors_;
};

} // namespace notation

// The document, whose blocks are numbered 1, 2, 3, ... in reading order, a parent before its children.
inline Marked parse(std::u16string_view text) { return notation::Parser(text).parse(); }

// The body, or the last story of another kind, in the same notation. Parsing and printing a text brings it
// into one form for comparing.
inline std::string print(const Document& document, const Selection& selection,
                         StoryKind kind = StoryKind::Body) {
    Ref<Story> story;
    for (const Ref<Story>& each : document.stories->all())
        if (each->kind == kind)
            story = each;
    return notation::Printer(document, selection, true).blocks(story->blocks);
}
inline std::string print(const Marked& marked) { return print(marked.document, marked.selection); }

} // namespace de::test
