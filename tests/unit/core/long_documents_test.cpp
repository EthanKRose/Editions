#include "core/edit/block_path.h"
#include "core/edit/editor.h"
#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Lists of many chunks, in which a search begins where the last one ended. Nobody may see that from what it
// finds or from what a step does.

using namespace de;
using namespace de::test;

namespace {

// ---- Searching ----

using Way = std::vector<std::pair<BlockId, std::size_t>>; // the node, its parent and so on, with their places

BlockId idOf(const TreeNode& node) {
    return std::visit([](const auto& held) { return held->id; }, node);
}

// The way to each node in and below these, by a plain walk.
template <class Nodes> void addWays(std::map<BlockId, Way>& ways, const Nodes& nodes, const Way& parent) {
    std::size_t index = 0;
    const auto add = [&](const auto& node) {
        Way way{{node->id, index++}};
        way.insert(way.end(), parent.begin(), parent.end());
        if constexpr (!isLeaf<std::remove_cvref_t<decltype(*node)>>)
            addWays(ways, childrenOf(*node), way);
        ways.emplace(node->id, std::move(way));
    };
    for (const auto& each : nodes) {
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(each)>, Block>)
            std::visit(add, each);
        else
            add(each);
    }
}

struct Searched {
    explicit Searched(Document searched) : document(std::move(searched)) {
        for (const Ref<Story>& story : document.stories->all())
            addWays(ways[story->id], story->blocks, {});
    }

    bool finds(BlockId id) const {
        const std::optional<BlockPath> path = findNode(document, id);
        for (const auto& [story, its] : ways) {
            const auto way = its.find(id);
            if (way == its.end())
                continue;
            return path && path->story->id == story &&
                   std::ranges::equal(path->levels, way->second, [](const auto& level, const auto& expected) {
                       return idOf(level.node) == expected.first && level.index == expected.second;
                   });
        }
        return !path;
    }

    Document document;
    std::map<StoryId, std::map<BlockId, Way>> ways;
};

// Paragraphs, and among them tables and containers, some with tables or many blocks in them.
BlockList mixed(std::size_t count) {
    std::vector<Block> result;
    for (std::size_t i = 0; i < count; ++i) {
        if (i % 400 == 390) {
            std::vector<Block> many(500, block(p(u"entry")));
            FieldBlock list = contents();
            list.children = BlockList(many);
            result.push_back(block(std::move(list)));
        } else if (i % 11 == 5) {
            result.push_back(block(table(row(cell(p(u"a")), cell(p(u"b"), p(u"c"))))));
        } else if (i % 7 == 3) {
            result.push_back(block(wrapper(p(u"d"), table(row(cell(p(u"e")))), wrapper(p(u"f")), p(u"g"))));
        } else {
            result.push_back(block(p(u"text")));
        }
    }
    result.push_back(block(p(u"end")));
    return BlockList(result);
}

// ---- Steps ----

using Steps = std::vector<Step>;

// Makes steps for paragraphs that are not nested, and does the same to a plain vector.
class LongList {
public:
    explicit LongList(std::size_t count) {
        for (std::size_t i = 0; i < count; ++i)
            nodes.push_back(fresh());
    }

    Document document() const {
        return withStory(doc(p()), {{1}, StoryKind::Body, BlockList(asBlocks(nodes)), "document.xml"});
    }

    void align(std::size_t at) {
        Paragraph changed = *nodes[at];
        changed.props = ref(only(&ParagraphProps::alignment, Alignment::Center));
        steps.emplace_back(SetBlockAttrs{changed.id, attrsOf(changed)});
        nodes[at] = ref(std::move(changed));
    }
    void type(std::size_t at) {
        Paragraph changed = *nodes[at];
        const InlineSlice added = slice({r(u"new ")});
        steps.emplace_back(ReplaceText{changed.id, 0, 0, added});
        changed.text.insert(0, added.text);
        changed.runs.front().end += static_cast<std::uint32_t>(added.text.size()); // all text looks the same
        nodes[at] = ref(std::move(changed));
    }
    void insert(std::size_t at, std::size_t count) {
        std::vector<Ref<Paragraph>> added;
        for (; count > 0; --count)
            added.push_back(fresh());
        steps.emplace_back(ReplaceChildren{StoryId{1}, at, 0, asBlocks(added), {}});
        nodes.insert(nodes.begin() + signedOf(at), added.begin(), added.end());
    }
    void remove(std::size_t at, std::size_t count) {
        steps.emplace_back(ReplaceChildren{StoryId{1}, at, count, std::vector<Block>(), {}});
        nodes.erase(nodes.begin() + signedOf(at), nodes.begin() + signedOf(at + count));
    }
    void split(std::size_t at) {
        Paragraph first = *nodes[at];
        Paragraph second = first;
        second.id = {++lastId_};
        steps.emplace_back(SplitParagraph{first.id, 1, attrsOf(first), attrsOf(second), second.id});
        second.text = first.text.substr(1);
        second.runs.front().end -= 1;
        first.text.resize(1);
        first.runs.front().end = 1;
        nodes[at] = ref(std::move(first));
        nodes.insert(nodes.begin() + signedOf(at + 1), ref(std::move(second)));
    }
    void join(std::size_t at) { // with the next one
        Paragraph joined = *nodes[at];
        const Paragraph& second = *nodes[at + 1];
        steps.emplace_back(JoinParagraphs{joined.id, second.id, attrsOf(joined)});
        joined.text += second.text;
        joined.runs.front().end += second.runs.front().end;
        nodes[at] = ref(std::move(joined));
        nodes.erase(nodes.begin() + signedOf(at + 1));
    }

    std::vector<Ref<Paragraph>> nodes;
    Steps steps;

private:
    static std::ptrdiff_t signedOf(std::size_t value) { return static_cast<std::ptrdiff_t>(value); }
    static std::vector<Block> asBlocks(const std::vector<Ref<Paragraph>>& nodes) {
        return {nodes.begin(), nodes.end()};
    }
    Ref<Paragraph> fresh() {
        Paragraph result = p(u"some text");
        result.id = {++lastId_};
        return ref(std::move(result));
    }

    std::uint64_t lastId_ = 1000;
};

// With a bookmark over every tenth paragraph and the one behind it.
Document withBookmarks(Document document, const std::vector<Ref<Paragraph>>& nodes) {
    std::vector<AnchorRecord> records;
    for (std::size_t i = 0; i + 1 < nodes.size(); i += 10) {
        AnchorPayload payload;
        payload.name = u"mark";
        for (std::size_t rest = i; rest > 0; rest /= 10)
            payload.name += static_cast<char16_t>(u'0' + rest % 10);
        records.push_back({{AnchorId{i + 1}, AnchorKind::Bookmark, {nodes[i]->id, 2}, {nodes[i + 1]->id, 3}},
                           ref(std::move(payload))});
    }
    document.anchors = ref(AnchorTable(std::move(records)));
    return document;
}

// Runs the steps in an editor, takes them back and does them again. Then each alone, with a search at another
// end of the document before it.
void check(const Document& before, const LongList& expected) {
    REQUIRE(validate(before).empty());
    Editor editor(before);
    const Result<void> done = editor.run({expected.steps, {}});
    INFO((done ? std::string() : done.error().message));
    REQUIRE(done.ok());
    const Document after = editor.document();
    REQUIRE(*after.stories->body() == *expected.document().stories->body()); // its name in the file too
    REQUIRE(validate(after).empty());
    REQUIRE(editor.undo());
    REQUIRE(editor.document() == before);
    REQUIRE(editor.redo());
    REQUIRE(editor.document() == after);

    Document alone = before;
    std::vector<Applied> applied;
    bool isFirst = false;
    const auto searchElsewhere = [&alone, &isFirst] {
        isFirst = !isFirst;
        REQUIRE(findNode(alone, blockId(isFirst ? body(alone).front() : body(alone).back())));
    };
    for (const Step& step : expected.steps) {
        searchElsewhere();
        Result<Applied> result = applyStep(alone, step);
        REQUIRE(result.ok());
        applied.push_back(std::move(result).value());
    }
    REQUIRE(alone == after);
    for (; !applied.empty(); applied.pop_back()) {
        searchElsewhere();
        REQUIRE(undoStep(alone, applied.back()).ok());
    }
    REQUIRE(alone == before);
}

} // namespace

TEST_CASE("a node of a long document is found wherever the search before it ended") {
    Document document = withBody(doc(p()), Numberer(1).list(mixed(1500)));
    document = withStory(document, {{2}, StoryKind::Header, Numberer(100'000).list(mixed(700)), {}});
    const Searched whole(document);
    // Another version, with the same nodes at other places.
    const Searched other(withBody(document, body(document).erase(200, 600)));

    std::vector<BlockId> all{BlockId{99'999}}; // which is nowhere
    for (const auto& [story, ways] : whole.ways)
        for (const auto& [id, way] : ways)
            all.push_back(id);
    REQUIRE(all.size() > 5000);
    const auto check = [&](const Searched& searched, BlockId id) {
        if (searched.finds(id))
            return; // messages for all would take most of the time
        INFO("block " << id.value);
        REQUIRE(searched.finds(id));
    };
    for (const BlockId id : all)
        check(whole, id);
    for (auto id = all.rbegin(); id != all.rend(); ++id)
        check(whole, *id);
    for (const BlockId id : all) { // the guess is always from the version before
        check(whole, id);
        check(other, id);
    }
    for (std::uint32_t seed = 1; seed <= 3; ++seed) {
        std::mt19937 random(seed);
        for (int i = 0; i < 1000; ++i)
            check(random() % 2 == 0 ? whole : other, all[random() % all.size()]);
    }
}

TEST_CASE("steps over a whole long document, in order and backwards") {
    LongList list(1000);
    const Document before = withBookmarks(list.document(), list.nodes);
    for (std::size_t i = 0; i < list.nodes.size(); ++i) {
        list.align(i);
        list.type(i);
    }
    for (std::size_t i = list.nodes.size(); i-- > 0;)
        list.type(i);
    check(before, list);
}

TEST_CASE("steps at random places of a long document, with blocks inserted and removed between them") {
    for (std::uint32_t seed = 1; seed <= 5; ++seed) {
        INFO("seed " << seed);
        std::mt19937 random(seed);
        const auto pick = [&random](std::size_t count) { return static_cast<std::size_t>(random() % count); };
        LongList list(900);
        const Document before = withBookmarks(list.document(), list.nodes);
        std::size_t at = 0;
        for (int i = 0; i < 300; ++i) {
            const std::size_t size = list.nodes.size();
            at = pick(4) == 0 ? pick(size) : (at + 1) % size; // mostly the next one
            switch (pick(12)) {
            case 0:
                list.insert(at, 1 + pick(300));
                break;
            case 1:
                if (size > 600)
                    list.remove(at, std::min(1 + pick(300), size - at));
                break;
            case 2:
                list.split(at);
                break;
            case 3:
                if (at + 1 < size)
                    list.join(at);
                break;
            case 4:
            case 5:
            case 6:
                list.type(at);
                break;
            default:
                list.align(at);
                break;
            }
        }
        check(before, list);
    }
}
