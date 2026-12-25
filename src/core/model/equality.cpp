#include "core/model/document.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

// Deep equality of every struct that holds pointers or block IDs. Each lists its members once, here, and both
// comparisons use that list. The structured bindings name all members, so a new member that is missing here
// does not compile. Structs without either compare with their own defaulted ==.

namespace de {

namespace {

// Properties and revisions
auto members(const SectionProps& v) {
    const auto& [start, pageWidth, pageHeight, landscape, marginTop, marginBottom, marginLeft, marginRight,
                 marginHeader, marginFooter, gutter, columnCount, columnSpacing, columnSeparator,
                 unequalColumns, headerDefault, headerFirst, headerEven, footerDefault, footerFirst,
                 footerEven, differentFirstPage, pageNumberFormat, pageNumberStart, footnotes, unknown,
                 propsChange] = v;
    return std::tie(start, pageWidth, pageHeight, landscape, marginTop, marginBottom, marginLeft, marginRight,
                    marginHeader, marginFooter, gutter, columnCount, columnSpacing, columnSeparator,
                    unequalColumns, headerDefault, headerFirst, headerEven, footerDefault, footerFirst,
                    footerEven, differentFirstPage, pageNumberFormat, pageNumberStart, footnotes, unknown,
                    propsChange);
}
auto members(const ChangeMark& v) {
    const auto& [info, move] = v;
    return std::tie(info, move);
}
template <class P> auto members(const PropsChange<P>& v) {
    const auto& [info, old] = v;
    return std::tie(info, old);
}
auto members(const RevisionMarks& v) {
    const auto& [inserted, deleted, formatted] = v;
    return std::tie(inserted, deleted, formatted);
}

// Inside a paragraph
auto members(const Run& v) {
    const auto& [end, props, marks, link] = v;
    return std::tie(end, props, marks, link);
}
auto members(const Image& v) {
    const auto& [blob, pixelWidth, pixelHeight, width, height, crop, altText, layout, original] = v;
    return std::tie(blob, pixelWidth, pixelHeight, width, height, crop, altText, layout, original);
}
auto members(const OpaqueInline& v) {
    const auto& [xml, role, pair] = v;
    return std::tie(xml, role, pair);
}
auto members(const InlineSlice& v) {
    const auto& [text, runs, objects] = v;
    return std::tie(text, runs, objects);
}
auto members(const Field& v) {
    const auto& [spec, cached, props] = v;
    return std::tie(spec, cached, props);
}

// Blocks
auto members(const ParagraphMark& v) {
    const auto& [props, marks, sectionBreak] = v;
    return std::tie(props, marks, sectionBreak);
}
auto members(const Paragraph& v) {
    const auto& [id, text, runs, objects, props, propsChange, mark] = v;
    return std::tie(id, text, runs, objects, props, propsChange, mark);
}
auto members(const Cell& v) {
    const auto& [id, props, children, marks, propsChange, shells] = v;
    return std::tie(id, props, children, marks, propsChange, shells);
}
auto members(const Row& v) {
    const auto& [id, props, cells, marks, propsChange, shells] = v;
    return std::tie(id, props, cells, marks, propsChange, shells);
}
auto members(const Table& v) {
    const auto& [id, props, grid, rows, propsChange] = v;
    return std::tie(id, props, grid, rows, propsChange);
}
auto members(const FieldBlock& v) {
    const auto& [id, field, children] = v;
    return std::tie(id, field, children);
}
auto members(const Wrapper& v) {
    const auto& [id, shell, children] = v;
    return std::tie(id, shell, children);
}
auto members(const OpaqueBlock& v) {
    const auto& [id, xml] = v;
    return std::tie(id, xml);
}
auto members(const Story& v) {
    const auto& [id, kind, blocks, docxId, numberLook, hasNumber] = v;
    return std::tie(id, kind, blocks, docxId, numberLook, hasNumber);
}

// Anchors
auto members(const Position& v) {
    const auto& [block, offset] = v;
    return std::tie(block, offset);
}
auto members(const Anchor& v) {
    const auto& [id, kind, start, end] = v;
    return std::tie(id, kind, start, end);
}
auto members(const AnchorPayload& v) {
    const auto& [name, xml, comment, unknown] = v;
    return std::tie(name, xml, comment, unknown);
}
auto members(const AnchorRecord& v) {
    const auto& [anchor, payload] = v;
    return std::tie(anchor, payload);
}

// Styles and lists
auto members(const TablePartStyle& v) {
    const auto& [part, paragraph, run, table, row, cell, unknown] = v;
    return std::tie(part, paragraph, run, table, row, cell, unknown);
}
auto members(const Style& v) {
    const auto& [id, kind, name, basedOn, next, link, isDefault, custom, hidden, quickStyle, priority,
                 paragraph, run, table, row, cell, parts, unknown] = v;
    return std::tie(id, kind, name, basedOn, next, link, isDefault, custom, hidden, quickStyle, priority,
                    paragraph, run, table, row, cell, parts, unknown);
}
auto members(const StyleSheet& v) {
    const auto& [defaultParagraph, defaultRun, styles, unknown] = v;
    return std::tie(defaultParagraph, defaultRun, styles, unknown);
}
auto members(const NumberingLevel& v) {
    const auto& [level, format, text, start, restartAfter, legal, suffix, alignment, paragraphStyle,
                 paragraph, run, unknown] = v;
    return std::tie(level, format, text, start, restartAfter, legal, suffix, alignment, paragraphStyle,
                    paragraph, run, unknown);
}
auto members(const AbstractNumbering& v) {
    const auto& [id, levels, styleLink, numStyleLink, unknown] = v;
    return std::tie(id, levels, styleLink, numStyleLink, unknown);
}
auto members(const LevelOverride& v) {
    const auto& [level, start, definition, unknown] = v;
    return std::tie(level, start, definition, unknown);
}
auto members(const NumberingInstance& v) {
    const auto& [id, abstractId, overrides, unknown] = v;
    return std::tie(id, abstractId, overrides, unknown);
}
auto members(const Numbering& v) {
    const auto& [abstracts, instances, unknown] = v;
    return std::tie(abstracts, instances, unknown);
}

auto members(const Document& v) {
    const auto& [stories, styles, numbering, anchors, comments, settings, finalSection, original, id] = v;
    return std::tie(stories, styles, numbering, anchors, comments, settings, finalSection, original);
}

template <class T>
concept HasMembers = requires(const T& value) { members(value); };

// What neighbours share by pointer is content, although the pointers themselves are not: runs with one link,
// rows or cells in one content control.
bool shareLink(const Run& a, const Run& b) { return a.link == b.link; }

using Shells = std::vector<Ref<OpaqueXml>>;

// Whether two neighbours are in the same control, for each level that both have.
std::vector<bool> sharedShells(const Shells& a, const Shells& b) {
    std::vector<bool> shared(std::min(a.size(), b.size()));
    for (std::size_t i = 0; i < shared.size(); ++i)
        shared[i] = a[i] == b[i];
    return shared;
}

// Whether tracking made the end of one paragraph and the formatting of the next in one action (SPEC 6.4).
bool shareRevision(const Block& block, const Block& next) {
    const auto* a = std::get_if<Ref<Paragraph>>(&block);
    const auto* b = std::get_if<Ref<Paragraph>>(&next);
    return a && b && *a && *b && (*a)->mark.marks && (*a)->mark.marks->inserted && (*b)->propsChange &&
           (*a)->mark.marks->inserted->info == (*b)->propsChange->info;
}

// Which block ID of one tree stands for which of the other.
struct Partners {
    std::unordered_map<BlockId, BlockId> ofA, ofB;
};

// One comparison of two trees. Given `partners`, block IDs need only correspond one to one. It then follows
// equal pointers too, because the IDs below them are part of that correspondence. Recurses with the nesting
// of blocks and fields, which importers and commands cap (SPEC 5.5, 8.6).
class Comparison {
public:
    explicit Comparison(Partners* partners) : partners_(partners) {}

    template <class T> bool same(const T& a, const T& b) {
        if constexpr (HasMembers<T>)
            return sameMembers(members(a), members(b));
        else
            return a == b;
    }

    bool same(const BlockId& a, const BlockId& b) {
        if (!partners_)
            return a == b;
        const auto forward = partners_->ofA.try_emplace(a, b).first;
        const auto backward = partners_->ofB.try_emplace(b, a).first;
        return forward->second == b && backward->second == a;
    }

    template <class T> bool same(const Ref<T>& a, const Ref<T>& b) {
        if (a == b && (!a || !partners_))
            return true;
        return a && b && same(*a, *b);
    }
    bool same(const Ref<OpcPackage>& a, const Ref<OpcPackage>& b) { return a == b; }

    template <class T> bool same(const std::vector<T>& a, const std::vector<T>& b) { return sameRange(a, b); }

    bool same(const std::vector<Run>& a, const std::vector<Run>& b) {
        return sameRange(a, b) && sameNeighbours(a, b, shareLink);
    }
    template <class Node>
        requires requires(const Node& node) { node.shells; }
    bool same(const std::vector<Ref<Node>>& a, const std::vector<Ref<Node>>& b) {
        return sameRange(a, b) && sameNeighbours(a, b, [](const Ref<Node>& left, const Ref<Node>& right) {
                   return left && right ? sharedShells(left->shells, right->shells) : std::vector<bool>();
               });
    }

    template <class T> bool same(const std::optional<T>& a, const std::optional<T>& b) {
        return a.has_value() == b.has_value() && (!a || same(*a, *b));
    }

    template <class... T> bool same(const std::variant<T...>& a, const std::variant<T...>& b) {
        return a.index() == b.index() &&
               std::visit(
                   [&](const auto& held) { return same(held, std::get<std::decay_t<decltype(held)>>(b)); },
                   a);
    }

    bool same(const BlockList& a, const BlockList& b) {
        return sameRange(a, b) && sameNeighbours(a, b, shareRevision);
    }
    bool same(const StoryMap& a, const StoryMap& b) { return sameRange(a.all(), b.all()); }

    bool same(const AnchorTable& a, const AnchorTable& b) {
        if (a.size() != b.size())
            return false;
        for (std::size_t i = 0; i < a.size(); ++i)
            if (!same(a.at(i), b.at(i)))
                return false;
        return true;
    }

private:
    template <class Tuple> bool sameMembers(const Tuple& a, const Tuple& b) {
        return std::apply(
            [&](const auto&... left) {
                return std::apply([&](const auto&... right) { return (same(left, right) && ...); }, b);
            },
            a);
    }

    template <class Range> bool sameRange(const Range& a, const Range& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                          [this](const auto& left, const auto& right) { return this->same(left, right); });
    }

    // Whether relation(neighbour, next) gives the same in both, which are equally long.
    template <class Range, class Relation>
    static bool sameNeighbours(const Range& a, const Range& b, Relation relation) {
        if (a.empty())
            return true;
        auto left = a.begin();
        auto right = b.begin();
        for (auto leftNext = std::next(left); leftNext != a.end(); left = leftNext++) {
            const auto rightNext = std::next(right);
            if (relation(*left, *leftNext) != relation(*right, *rightNext))
                return false;
            right = rightNext;
        }
        return true;
    }

    Partners* partners_;
};

template <class T> bool deepEqual(const T& a, const T& b) { return Comparison(nullptr).same(a, b); }

} // namespace

bool operator==(const SectionProps& a, const SectionProps& b) { return deepEqual(a, b); }
bool operator==(const ChangeMark& a, const ChangeMark& b) { return deepEqual(a, b); }
template <class P> bool operator==(const PropsChange<P>& a, const PropsChange<P>& b) {
    return deepEqual(a, b);
}
template bool operator==(const PropsChange<RunProps>&, const PropsChange<RunProps>&);
template bool operator==(const PropsChange<ParagraphProps>&, const PropsChange<ParagraphProps>&);
template bool operator==(const PropsChange<TableProps>&, const PropsChange<TableProps>&);
template bool operator==(const PropsChange<RowProps>&, const PropsChange<RowProps>&);
template bool operator==(const PropsChange<CellProps>&, const PropsChange<CellProps>&);
template bool operator==(const PropsChange<SectionProps>&, const PropsChange<SectionProps>&);
bool operator==(const RevisionMarks& a, const RevisionMarks& b) { return deepEqual(a, b); }

bool operator==(const Run& a, const Run& b) { return deepEqual(a, b); }
bool operator==(const Image& a, const Image& b) { return deepEqual(a, b); }
bool operator==(const OpaqueInline& a, const OpaqueInline& b) { return deepEqual(a, b); }
bool operator==(const InlineObject& a, const InlineObject& b) { return deepEqual(a, b); }
bool operator==(const InlineSlice& a, const InlineSlice& b) { return deepEqual(a, b); }
bool operator==(const Field& a, const Field& b) { return deepEqual(a, b); }

bool operator==(const Block& a, const Block& b) { return deepEqual(a, b); }
bool operator==(const BlockList& a, const BlockList& b) { return deepEqual(a, b); }
bool operator==(const ParagraphMark& a, const ParagraphMark& b) { return deepEqual(a, b); }
bool operator==(const Paragraph& a, const Paragraph& b) { return deepEqual(a, b); }
bool operator==(const Cell& a, const Cell& b) { return deepEqual(a, b); }
bool operator==(const Row& a, const Row& b) { return deepEqual(a, b); }
bool operator==(const Table& a, const Table& b) { return deepEqual(a, b); }
bool operator==(const FieldBlock& a, const FieldBlock& b) { return deepEqual(a, b); }
bool operator==(const Wrapper& a, const Wrapper& b) { return deepEqual(a, b); }
bool operator==(const OpaqueBlock& a, const OpaqueBlock& b) { return deepEqual(a, b); }
bool operator==(const Story& a, const Story& b) { return deepEqual(a, b); }

bool operator==(const AnchorPayload& a, const AnchorPayload& b) { return deepEqual(a, b); }
bool operator==(const AnchorRecord& a, const AnchorRecord& b) { return deepEqual(a, b); }
bool operator==(const AnchorTable& a, const AnchorTable& b) { return deepEqual(a, b); }

bool operator==(const TablePartStyle& a, const TablePartStyle& b) { return deepEqual(a, b); }
bool operator==(const Style& a, const Style& b) { return deepEqual(a, b); }
bool operator==(const StyleSheet& a, const StyleSheet& b) { return deepEqual(a, b); }
bool operator==(const NumberingLevel& a, const NumberingLevel& b) { return deepEqual(a, b); }
bool operator==(const AbstractNumbering& a, const AbstractNumbering& b) { return deepEqual(a, b); }
bool operator==(const LevelOverride& a, const LevelOverride& b) { return deepEqual(a, b); }
bool operator==(const NumberingInstance& a, const NumberingInstance& b) { return deepEqual(a, b); }
bool operator==(const Numbering& a, const Numbering& b) { return deepEqual(a, b); }

bool operator==(const StoryMap& a, const StoryMap& b) { return deepEqual(a, b); }
bool operator==(const Document& a, const Document& b) { return deepEqual(a, b); }

bool equalIgnoringBlockIds(const Document& a, const Document& b) {
    Partners partners;
    return Comparison(&partners).same(a, b);
}

} // namespace de
