#pragma once

#include "core/model/document.h"
#include "core/style/stylesheet.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Short builders for test documents:
//
//     doc(p(u"text"), table(row(cell(p(u"a")))), story(StoryKind::Footnote, p(u"note")))
//
// Each returns a plain value that a test may change before passing it on. doc() then numbers all blocks that
// have no ID yet with 1, 2, 3, ... in reading order, a parent before its children, the body first. The body
// is story 1; the others follow as 2, 3, ... in the order given.
namespace de::test {

// Properties with one field set, such as only(&CellProps::gridSpan, 2).
template <class Props, class Value>
Props only(std::optional<Value> Props::* field, std::type_identity_t<Value> value) {
    Props result;
    result.*field = std::move(value);
    return result;
}

inline RunProps bold() { return only(&RunProps::bold, true); }

// Moves a value into the shared form that nodes hold.
template <class T> Ref<T> ref(T value) { return std::make_shared<const T>(std::move(value)); }

// A piece of paragraph content: r(u"text", bold()), or obj(...) for an inline object.
struct Piece {
    std::u16string text;
    Run run; // its `end` is computed by p()
    std::vector<InlineObject> objects;
};

inline Piece r(std::u16string text, RunProps props = {}) {
    Piece piece;
    piece.text = std::move(text);
    piece.run.props = ref(std::move(props));
    return piece;
}

template <class Object> Piece obj(Object object) {
    Piece piece = r(u"\uFFFC");
    piece.objects.emplace_back(ref(std::move(object)));
    return piece;
}

// Joins the pieces, merging neighbours with equal attributes as rule 2 asks.
inline InlineSlice slice(const std::vector<Piece>& pieces) {
    InlineSlice result;
    for (const Piece& piece : pieces) {
        if (piece.text.empty())
            continue;
        result.text += piece.text;
        result.objects.insert(result.objects.end(), piece.objects.begin(), piece.objects.end());
        if (result.runs.empty() || !sameAttributes(result.runs.back(), piece.run))
            result.runs.push_back(piece.run);
        result.runs.back().end = static_cast<std::uint32_t>(result.text.size());
    }
    return result;
}

inline Paragraph p(const std::vector<Piece>& pieces) {
    InlineSlice content = slice(pieces);
    Paragraph result;
    result.text = std::move(content.text);
    result.runs = std::move(content.runs);
    result.objects = std::move(content.objects);
    return result;
}

inline Paragraph p(std::u16string text = {}) { return p(std::vector<Piece>{r(std::move(text))}); }

// A block from a node or from a finished block.
inline Block block(Block value) { return value; }
template <class Node>
    requires(!std::is_convertible_v<Node, Block>)
Block block(Node node) {
    return ref(std::move(node));
}

template <class... Blocks> BlockList blocks(Blocks... children) {
    return BlockList(std::vector<Block>{block(std::move(children))...});
}

template <class... Blocks> Cell cell(Blocks... children) {
    Cell result;
    result.children = blocks(std::move(children)...);
    return result;
}

template <class... Cells> Row row(Cells... cells) {
    Row result;
    result.cells = {ref(std::move(cells))...};
    return result;
}

// The grid gets one column of one inch per cell of the first row.
template <class... Rows> Table table(Rows... rows) {
    Table result;
    result.rows = {ref(std::move(rows))...};
    if (!result.rows.empty())
        result.grid.assign(result.rows.front()->cells.size(), fromPoints(72));
    return result;
}

template <class... Blocks> Wrapper wrapper(Blocks... children) {
    Wrapper result;
    result.children = blocks(std::move(children)...);
    return result;
}

// A table of contents.
template <class... Blocks> FieldBlock contents(Blocks... children) {
    FieldBlock result;
    result.field = ref(FieldSpec{FieldKind::Toc, u"TOC \\o", {}, false});
    result.children = blocks(std::move(children)...);
    return result;
}

inline OpaqueBlock opaque(std::string xml = "<w:unknown/>") {
    OpaqueBlock result;
    result.xml = ref(OpaqueXml{std::move(xml), {}, {}, {}, {}});
    return result;
}

template <class... Blocks> Story story(StoryKind kind, Blocks... children) {
    return {{}, kind, blocks(std::move(children)...), {}};
}

// Gives blocks without an ID the next one, counting up from `next`.
class Numberer {
public:
    explicit Numberer(std::uint64_t next) : next_(next) {}

    BlockList list(const BlockList& original) {
        std::vector<Block> result;
        for (const Block& child : original)
            result.push_back(std::visit([this](const auto& held) { return Block(node(held)); }, child));
        return BlockList(result);
    }

private:
    template <class Node> Ref<Node> node(const Ref<Node>& original) {
        if (!original)
            return original;
        Node copy = *original;
        if (copy.id == BlockId{})
            copy.id = {next_++};
        if constexpr (requires { copy.children; })
            copy.children = list(copy.children);
        if constexpr (requires { copy.rows; })
            for (auto& child : copy.rows)
                child = node(child);
        if constexpr (requires { copy.cells; })
            for (auto& child : copy.cells)
                child = node(child);
        return ref(std::move(copy));
    }

    std::uint64_t next_;
};

template <class... Parts> Document doc(Parts... parts) {
    std::vector<Block> main;
    std::vector<Story> stories(1);
    [[maybe_unused]] const auto add = [&](auto part) {
        if constexpr (std::is_same_v<decltype(part), Story>)
            stories.push_back(std::move(part));
        else
            main.push_back(block(std::move(part)));
    };
    (add(std::move(parts)), ...);
    stories.front().blocks = BlockList(main);

    Numberer numberer(1);
    std::vector<Ref<Story>> numbered;
    for (Story& each : stories) {
        each.id = {numbered.size() + 1};
        each.blocks = numberer.list(each.blocks);
        numbered.push_back(ref(std::move(each)));
    }
    Document result;
    result.stories = ref(StoryMap(std::move(numbered)));
    // On in a real document that says nothing. The tests of pages count lines without it, and switch it on in
    // the paragraphs that need it.
    StyleSheet sheet;
    sheet.defaultParagraph = ref(only(&ParagraphProps::widowControl, false));
    result.styles = ref(std::move(sheet));
    return result;
}

inline const BlockList& body(const Document& document) { return document.stories->body()->blocks; }

// The node of this type at `index` in the list.
template <class Node> const Node& get(const BlockList& list, std::size_t index) {
    return *std::get<Ref<Node>>(list.at(index));
}

// The document with another version of one story, or with one more story.
inline Document withStory(Document document, Story added) {
    const StoryId id = added.id;
    document.stories = ref(document.stories->with(id, ref(std::move(added))));
    return document;
}

inline Document withBody(Document document, BlockList changed) {
    Story result = *document.stories->body();
    result.blocks = std::move(changed);
    return withStory(std::move(document), std::move(result));
}

// Whether both lists hold the very same nodes.
inline bool sharesNodes(const BlockList& a, const BlockList& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), sameNode);
}

// The list after change(BlockList, BlockId parent) on it and on every list nested in it, the innermost first.
// `parent` names the cell or container that holds the list. Nodes in which nothing changes stay shared.
template <class Change> BlockList withLists(BlockList list, BlockId parent, const Change& change) {
    const auto nested = [&change](auto holder) { // a cell or a container
        holder.children = withLists(holder.children, holder.id, change);
        return holder;
    };
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Block child = list.at(i);
        std::visit(
            [&](const auto& held) {
                if constexpr (requires { held->children; }) {
                    auto copy = nested(*held);
                    if (!sharesNodes(copy.children, held->children))
                        list = list.replace(i, ref(std::move(copy)));
                } else if constexpr (requires { held->rows; }) {
                    Table copy = *held;
                    for (auto& eachRow : copy.rows) {
                        Row newRow = *eachRow;
                        for (auto& eachCell : newRow.cells) {
                            Cell newCell = nested(*eachCell);
                            if (!sharesNodes(newCell.children, eachCell->children))
                                eachCell = ref(std::move(newCell));
                        }
                        if (newRow.cells != eachRow->cells)
                            eachRow = ref(std::move(newRow));
                    }
                    if (copy.rows != held->rows)
                        list = list.replace(i, ref(std::move(copy)));
                }
            },
            child);
    }
    return change(std::move(list), parent);
}

// The list with one paragraph changed by change(Paragraph&), wherever it is nested.
template <class Change> BlockList withParagraph(const BlockList& list, BlockId id, const Change& change) {
    return withLists(list, {}, [&](BlockList each, BlockId /*parent*/) {
        const Block* found = each.find(id);
        if (!found || !std::holds_alternative<Ref<Paragraph>>(*found))
            return each;
        Paragraph copy = *std::get<Ref<Paragraph>>(*found);
        change(copy);
        return each.replace(each.indexOf(id), block(std::move(copy)));
    });
}

// Calls visit(Ref<Node>) for every node in the list, at any depth and in reading order, a parent first.
template <class Visit> void eachNode(const BlockList& list, const Visit& visit) {
    const auto down = [&visit]([[maybe_unused]] const auto& self, const auto& node) -> void {
        visit(node);
        if constexpr (requires { node->children; })
            eachNode(node->children, visit);
        if constexpr (requires { node->rows; })
            for (const auto& child : node->rows)
                self(self, child);
        if constexpr (requires { node->cells; })
            for (const auto& child : node->cells)
                self(self, child);
    };
    for (const Block& child : list)
        std::visit([&down](const auto& node) { down(down, node); }, child);
}

using Paragraphs = std::map<BlockId, Ref<Paragraph>>;

// All paragraphs of all stories, wherever they are nested.
inline Paragraphs paragraphsOf(const Document& document) {
    Paragraphs result;
    for (const Ref<Story>& each : document.stories->all()) {
        withLists(each->blocks, {}, [&](BlockList list, BlockId /*parent*/) {
            for (const Block& child : list)
                if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&child))
                    result.emplace((*paragraph)->id, *paragraph);
            return list;
        });
    }
    return result;
}

} // namespace de::test
