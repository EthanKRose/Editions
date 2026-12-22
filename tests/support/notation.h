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
// After }   S section break, b bold mark, + mark inserted by Ann.
// In {...}  [ anchor and ] head of the selection, ^ both; *bold* $italic$ _link_ +inserted by Ann+; ( and )
//           inline content control; ~ line break, % page break, # note reference, <1 =1 >1 field markers of
//           pair 1.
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
            do {
                Cell each;
                each.id = newId();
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
        for (;; ++at_) {
            const char16_t flag = at_ < text_.size() ? text_[at_] : u'\0';
            if (flag == u'S')
                result.mark.sectionBreak = ref(SectionProps{});
            else if (flag == u'b')
                result.mark.props = ref(bold());
            else if (flag == u'+')
                result.mark.marks = insertedByAnn();
            else
                break;
        }
        return ref(std::move(result));
    }

    void content(Paragraph& result) {
        std::vector<Piece> pieces;
        std::vector<std::uint32_t> open;
        RunProps look;
        Run run;
        std::uint32_t offset = 0;
        const auto add = [&](Piece piece) {
            piece.run = run;
            piece.run.props = ref(look);
            offset += static_cast<std::uint32_t>(piece.text.size());
            pieces.push_back(std::move(piece));
        };
        const auto toggle = [](std::optional<bool>& value) {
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
                toggle(look.bold);
                break;
            case u'$':
                toggle(look.italic);
                break;
            case u'_':
                run.link = run.link ? nullptr : ref(Link{u"https://example.org", {}, {}});
                break;
            case u'+':
                run.marks = run.marks ? nullptr : insertedByAnn();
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
    Printer(const Document& document, const Selection& selection)
        : document_(document), selection_(selection) {}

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
            for (const Ref<Cell>& each : line->cells)
                result += (each == line->cells.front() ? "" : " | ") + blocks(each->children);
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
        result += "{" + content(node) + "}";
        if (node.mark.sectionBreak)
            result += 'S';
        if (node.mark.props->bold == true)
            result += 'b';
        if (node.mark.marks)
            result += '+';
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
                return std::array{each.props->bold == true, each.props->italic == true,
                                  each.marks != nullptr};
            };
            for (const auto& [index, sign] : {std::pair{0U, '*'}, std::pair{1U, '$'}, std::pair{2U, '+'}})
                if (look(last)[index] != look(now)[index])
                    result += sign;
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
    return notation::Printer(document, selection).blocks(story->blocks);
}
inline std::string print(const Marked& marked) { return print(marked.document, marked.selection); }

} // namespace de::test
