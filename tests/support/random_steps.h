#pragma once

#include "core/edit/step.h"
#include "support/build.h"
#include "support/random_anchors.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Random valid steps for step_random_test.cpp, and a plain model of what they must do.
namespace de::test {

// One UTF-16 unit with all that belongs to it. The tag follows it through all steps.
struct Unit {
    char16_t character = 0;
    Run attributes = {}; // its `end` is not used
    InlineObject object = Ref<Break>();
    std::uint64_t tag = 0;
};
using Units = std::vector<Unit>;
using Shadow = std::map<BlockId, Units>;

inline std::ptrdiff_t signedOf(std::size_t value) { return static_cast<std::ptrdiff_t>(value); }

inline Units unitsOf(const std::u16string& text, const std::vector<Run>& runs,
                     const std::vector<InlineObject>& objects) {
    Units result;
    std::size_t run = 0;
    std::size_t object = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        while (runs.at(run).end <= i)
            ++run;
        Unit unit;
        unit.character = text[i];
        unit.attributes = runs[run];
        if (text[i] == objectCharacter)
            unit.object = objects.at(object++);
        result.push_back(std::move(unit));
    }
    return result;
}

// Content that keeps to rule 2 of SPEC 4.3.
inline void setContent(Paragraph& paragraph, const Units& units) {
    paragraph.text.clear();
    paragraph.runs.clear();
    paragraph.objects.clear();
    for (const Unit& unit : units) {
        paragraph.text += unit.character;
        if (unit.character == objectCharacter)
            paragraph.objects.push_back(unit.object);
        if (paragraph.runs.empty() || !sameAttributes(paragraph.runs.back(), unit.attributes))
            paragraph.runs.push_back(unit.attributes);
        paragraph.runs.back().end = static_cast<std::uint32_t>(paragraph.text.size());
    }
}

// Rows and cells as the only table of a list, so that one function can walk and change all children.
inline BlockList asList(const Children& children) {
    if (const auto* blocks = std::get_if<std::vector<Block>>(&children))
        return BlockList(*blocks);
    Table holder;
    if (const auto* rows = std::get_if<std::vector<Ref<Row>>>(&children)) {
        holder.rows = *rows;
    } else {
        Row line;
        line.cells = std::get<std::vector<Ref<Cell>>>(children);
        holder.rows = {ref(std::move(line))};
    }
    return BlockList(std::vector<Block>{ref(std::move(holder))});
}
// Back from that to children of the kind of `like`.
inline Children fromList(const BlockList& list, const Children& like) {
    if (std::holds_alternative<std::vector<Block>>(like))
        return std::vector<Block>(list.begin(), list.end());
    const Table& holder = get<Table>(list, 0);
    if (std::holds_alternative<std::vector<Ref<Row>>>(like))
        return holder.rows;
    return holder.rows.front()->cells;
}

// Makes random valid steps, and does the same to a plain model of the text, unit by unit.
class RandomSteps {
public:
    RandomSteps(std::uint32_t seed, const Document& document) : anchors(seed), random_(seed) {
        for (const auto& [id, node] : paragraphsOf(document)) {
            shadow[id] = tagged(unitsOf(node->text, node->runs, node->objects));
            nextId_ = std::max(nextId_, id.value + 1000);
        }
    }

    Step next(const Document& document) {
        const Paragraphs all = paragraphsOf(document);
        Ref<Paragraph> target = std::next(all.begin(), signedOf(pick(all.size())))->second;
        if (const auto ranges = document.anchors->anchors(); !ranges.empty() && pick(3) > 0)
            target = all.at(ranges[pick(ranges.size())].start.block); // where there is more to go wrong
        touched = {target->id};
        replaced.clear();
        added.clear();
        fallback.reset();
        switch (pick(14)) {
        case 0:
            return setRuns(*target);
        case 1:
            return replaceObject(all, document);
        case 2:
            return split(*target, document);
        case 3:
            return join(document);
        case 4:
            return setAttrs(document);
        case 5:
        case 6:
        case 7:
            return replaceChildren(document);
        case 8:
            return setPart(document);
        case 9:
            return setStory(document);
        case 10:
        case 11:
            touched.clear();
            return anchors.next(document);
        default:
            return replaceText(*target, document);
        }
    }

    Shadow shadow;             // the document as it must be after the last step made
    std::set<BlockId> touched; // paragraphs, by the last step
    // Of the last step, if it replaced children or a story: all nodes in the old and in the new ones, and the
    // fallback if it named one.
    std::set<BlockId> replaced, added;
    std::optional<Position> fallback;
    RandomAnchors anchors;

private:
    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    Units tagged(Units units) {
        for (Unit& unit : units)
            unit.tag = nextTag_++;
        return units;
    }

    // New pointers each time for equal properties and marks, but only two links and few actions.
    Run attributes() {
        Run run;
        run.props = ref(pick(2) == 0 ? bold() : RunProps{});
        if (pick(4) == 0)
            run.marks = ref(RevisionMarks{ChangeMark{info(), {}}, {}, {}});
        if (pick(3) == 0)
            run.link = links_.at(pick(links_.size()));
        return run;
    }

    InlineObject object() {
        if (pick(2) == 0)
            return ref(Break{pick(2) == 0 ? BreakKind::Page : BreakKind::Column});
        Image image;
        image.width = static_cast<Emu>(pick(5));
        return ref(image);
    }

    const Ref<RevisionInfo>& info() { return infos_.at(pick(infos_.size())); }

    // The mark of a new paragraph end, often one that shares its action with what follows.
    ParagraphMark newMark() {
        ParagraphMark mark;
        if (pick(3) > 0)
            mark.marks = ref(RevisionMarks{ChangeMark{info(), {}}, {}, {}});
        return mark;
    }

    ParagraphAttrs attrs(const ParagraphMark& mark) {
        ParagraphAttrs result;
        result.props = ref(only(&ParagraphProps::numbering, NumId{0}));
        if (pick(2) == 0)
            result.propsChange = ref(PropsChange<ParagraphProps>{info(), ref(ParagraphProps{})});
        result.mark = mark;
        return result;
    }

    // An offset that is not inside a surrogate pair.
    std::uint32_t offsetIn(const std::u16string& text) {
        const std::size_t offset = pick(text.size() + 1);
        const bool low = offset < text.size() && text[offset] >= 0xDC00 && text[offset] <= 0xDFFF;
        return static_cast<std::uint32_t>(offset - (low ? 1 : 0));
    }
    std::pair<std::uint32_t, std::uint32_t> rangeIn(const std::u16string& text) {
        const std::uint32_t a = offsetIn(text);
        const std::uint32_t b = offsetIn(text);
        return std::minmax(a, b);
    }

    InlineSlice content() {
        InlineSlice slice;
        for (std::size_t pieces = pick(4); pieces > 0; --pieces) {
            const std::size_t kind = pick(5);
            if (kind == 0) {
                slice.text += objectCharacter;
                slice.objects.push_back(object());
            } else if (kind == 1) {
                slice.text += u"\U0001F469";
            } else {
                slice.text += std::u16string(1 + pick(3), static_cast<char16_t>(u'a' + pick(26)));
            }
            Run run = attributes();
            run.end = static_cast<std::uint32_t>(slice.text.size());
            slice.runs.push_back(run);
        }
        return slice;
    }
    Units newUnits(const InlineSlice& slice) {
        return tagged(unitsOf(slice.text, slice.runs, slice.objects));
    }

    // Often exactly where anchors start and end.
    Step replaceText(const Paragraph& target, const Document& document) {
        touched = {target.id};
        auto [from, to] = rangeIn(target.text);
        std::vector<std::uint32_t> ends;
        for (const Anchor& each : document.anchors->anchors())
            for (const Position& end : {each.start, each.end})
                if (end.block == target.id)
                    ends.push_back(end.offset);
        if (!ends.empty() && pick(3) > 0) {
            const std::uint32_t a = ends[pick(ends.size())];
            const std::uint32_t b = pick(2) == 0 ? a : ends[pick(ends.size())];
            from = std::min(a, b);
            to = std::max(a, b);
        }
        const InlineSlice slice = content();
        Units& units = shadow[target.id];
        const Units fresh = newUnits(slice);
        units.erase(units.begin() + signedOf(from), units.begin() + signedOf(to));
        units.insert(units.begin() + signedOf(from), fresh.begin(), fresh.end());
        return ReplaceText{target.id, from, to, slice};
    }

    Step setRuns(const Paragraph& target) {
        const auto [from, to] = rangeIn(target.text);
        SetRuns step{target.id, from, to, {}};
        Units& units = shadow[target.id];
        const std::u16string text = target.text.substr(from, to - from);
        std::uint32_t begin = 0;
        while (begin < text.size()) {
            Run run = attributes();
            run.end = std::max(offsetIn(text), begin);
            if (run.end == begin)
                run.end = static_cast<std::uint32_t>(text.size());
            for (; begin < run.end; ++begin)
                units[from + begin].attributes = run;
            step.runs.push_back(run);
        }
        return step;
    }

    Step replaceObject(const Paragraphs& all, const Document& document) {
        std::vector<Position> places;
        for (const auto& [id, node] : all)
            for (std::size_t i = 0; i < node->text.size(); ++i)
                if (node->text[i] == objectCharacter)
                    places.push_back({id, static_cast<std::uint32_t>(i)});
        if (places.empty())
            return replaceText(*all.begin()->second, document);
        const Position place = places[pick(places.size())];
        touched = {place.block};
        const InlineObject changed = object();
        shadow[place.block][place.offset].object = changed;
        return ReplaceObject{place.block, place.offset, changed};
    }

    Step split(const Paragraph& target, const Document& document) {
        std::uint32_t offset = offsetIn(target.text);
        for (bool isInside = true; isInside;) { // of an InlineWrapper, which steps refuse: try its start
            isInside = false;
            for (const Anchor& each : document.anchors->anchors()) {
                if (each.kind == AnchorKind::InlineWrapper && each.start.block == target.id &&
                    each.start.offset < offset && offset < each.end.offset) {
                    offset = each.start.offset;
                    isInside = true;
                }
            }
        }
        const BlockId half = newId();
        touched = {target.id, half};
        Units& first = shadow[target.id];
        shadow[half] = Units(first.begin() + signedOf(offset), first.end());
        first.resize(offset);
        return SplitParagraph{target.id, offset, attrs(newMark()), attrs(target.mark), half};
    }

    Step join(const Document& document) {
        std::vector<std::pair<Ref<Paragraph>, Ref<Paragraph>>> pairs;
        for (const Ref<Story>& story : document.stories->all()) {
            withLists(story->blocks, {}, [&pairs](BlockList list, BlockId /*parent*/) {
                Ref<Paragraph> last;
                for (const Block& child : list) {
                    const auto* node = std::get_if<Ref<Paragraph>>(&child);
                    if (node && last)
                        pairs.emplace_back(last, *node);
                    last = node ? *node : nullptr;
                }
                return list;
            });
        }
        if (pairs.empty())
            return split(*paragraphsOf(document).begin()->second, document);
        const auto [first, second] = pairs[pick(pairs.size())];
        touched = {first->id, second->id};
        Units& units = shadow[first->id];
        const Units moved = shadow[second->id];
        units.insert(units.end(), moved.begin(), moved.end());
        shadow.erase(second->id);
        return JoinParagraphs{first->id, second->id, attrs(second->mark)};
    }

    // --- New nodes. Paragraphs enter the shadow when they are made.

    BlockId newId() { return {nextId_++}; }

    Block newParagraph() {
        const ParagraphAttrs formatting = attrs(newMark());
        Paragraph result;
        result.id = newId();
        result.props = formatting.props;
        result.propsChange = formatting.propsChange;
        result.mark = formatting.mark;
        const Units units = newUnits(content());
        setContent(result, units);
        shadow[result.id] = units;
        return ref(std::move(result));
    }

    Ref<Cell> newCell(int depth) {
        Cell result;
        result.id = newId();
        std::vector<Block> children;
        if (pick(3) == 0)
            children.push_back(newBlock(depth + 1));
        children.push_back(newParagraph());
        result.children = BlockList(children);
        return ref(std::move(result));
    }

    Ref<Row> newRow(std::size_t columns, int depth) {
        Row result;
        result.id = newId();
        for (std::size_t cells = 1 + pick(columns); cells > 0; --cells)
            result.cells.push_back(newCell(depth));
        return ref(std::move(result));
    }

    Block newBlock(int depth = 0) {
        const std::size_t kind = depth > 2 ? 9 : pick(10);
        if (kind == 0) {
            Table result;
            result.id = newId();
            result.grid.assign(1 + pick(3), fromPoints(72));
            for (std::size_t rows = pick(3); rows > 0; --rows)
                result.rows.push_back(newRow(result.grid.size(), depth));
            return ref(std::move(result));
        }
        if (kind == 1) {
            OpaqueBlock result = opaque();
            result.id = newId();
            return ref(std::move(result));
        }
        if (kind == 2) {
            Wrapper result;
            result.id = newId();
            result.children = BlockList(std::vector{newBlock(depth + 1), newParagraph()});
            return ref(std::move(result));
        }
        if (kind == 3) {
            FieldBlock result;
            result.id = newId();
            result.children = BlockList(std::vector{newParagraph()});
            return ref(std::move(result));
        }
        return newParagraph();
    }

    // --- Attributes

    std::vector<Ref<OpaqueXml>> shells() {
        std::vector<Ref<OpaqueXml>> result;
        for (std::size_t count = pick(3); count > 0; --count)
            result.push_back(ref(OpaqueXml{"<w:sdt/>", {}, {}, {}, {}}));
        return result;
    }

    BlockAttrs attrsFor(const Paragraph& node) { return attrs(node.mark); }
    BlockAttrs attrsFor(const Table& node) {
        std::size_t columns = 1;
        for (const Ref<Row>& each : node.rows)
            columns = std::max(columns, each->cells.size());
        return TableAttrs{ref(TableProps{}), ref(PropsChange<TableProps>{info(), ref(TableProps{})}),
                          std::vector<Emu>(columns + pick(3), fromPoints(static_cast<double>(pick(9))))};
    }
    BlockAttrs attrsFor(const Row& /*node*/) {
        return RowAttrs{ref(RowProps{}), newMark().marks, ref(PropsChange<RowProps>{info(), ref(RowProps{})}),
                        shells()};
    }
    BlockAttrs attrsFor(const Cell& /*node*/) {
        return CellAttrs{ref(CellProps{}), newMark().marks,
                         ref(PropsChange<CellProps>{info(), ref(CellProps{})}), shells()};
    }
    BlockAttrs attrsFor(const Wrapper& /*node*/) {
        return WrapperAttrs{ref(OpaqueXml{std::to_string(pick(100)), {}, {}, {}, {}})};
    }
    BlockAttrs attrsFor(const FieldBlock& /*node*/) {
        return FieldBlockAttrs{ref(FieldSpec{FieldKind::Toc, u"TOC", {}, pick(2) == 0})};
    }

    Step setAttrs(const Document& document) {
        using Target =
            std::variant<Ref<Paragraph>, Ref<Table>, Ref<Row>, Ref<Cell>, Ref<Wrapper>, Ref<FieldBlock>>;
        std::vector<std::vector<Target>> byKind(std::variant_size_v<Target>);
        for (const Ref<Story>& story : document.stories->all()) {
            eachNode(story->blocks, [&byKind]([[maybe_unused]] const auto& node) {
                if constexpr (std::is_constructible_v<Target, decltype(node)>) {
                    const Target target = node;
                    byKind[target.index()].push_back(target);
                }
            });
        }
        std::erase_if(byKind, [](const auto& targets) { return targets.empty(); });
        const std::vector<Target>& targets = byKind[pick(byKind.size())];
        return std::visit(
            [this](const auto& node) -> Step {
                touched = {node->id};
                return SetBlockAttrs{node->id, attrsFor(*node)};
            },
            targets[pick(targets.size())]);
    }

    // --- Children and stories

    // Marks everything in the old children as gone; note() brings back what is in the new ones.
    void forget(const BlockList& old) {
        touched.clear();
        eachNode(old, [this](const auto& node) {
            if (node->id == BlockId{}) // from asList()
                return;
            replaced.insert(node->id);
            shadow.erase(node->id);
        });
        touched = replaced;
    }
    void note(const BlockList& now, const Shadow& units) {
        eachNode(now, [&](const auto& node) {
            if (node->id == BlockId{})
                return;
            added.insert(node->id);
            touched.insert(node->id);
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                shadow[node->id] = units.at(node->id);
        });
    }

    // Drops one of the nodes [first, last) and swaps two of them, sometimes.
    template <class Node> void shuffle(std::vector<Node>& nodes, std::size_t first, std::size_t last) {
        if (first < last && pick(2) == 0) {
            nodes.erase(nodes.begin() + signedOf(first + pick(last - first)));
            --last;
        }
        const std::size_t count = last > first ? last - first : 0;
        if (count >= 2 && pick(3) > 0) {
            const std::size_t a = pick(count);
            const std::size_t b = (a + 1 + pick(count - 1)) % count; // another one
            std::swap(nodes[first + a], nodes[first + b]);
        }
    }

    // The same nodes and IDs, but some paragraphs with a shorter or longer text, and in nested lists some
    // blocks dropped or moved. The first and last stay there, so the lists stay valid.
    BlockList rebuilt(const BlockList& old) {
        return withLists(old, {}, [this](BlockList list, BlockId parent) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Block child = list.at(i);
                const auto* node = std::get_if<Ref<Paragraph>>(&child);
                if (!node || pick(3) == 0)
                    continue;
                Paragraph copy = **node;
                Units& units = shadow[copy.id];
                if (pick(2) == 0) {
                    units.resize(offsetIn(copy.text));
                } else {
                    const Units more = newUnits(content());
                    units.insert(units.end(), more.begin(), more.end());
                }
                setContent(copy, units);
                list = list.replace(i, ref(std::move(copy)));
            }
            if (parent == BlockId{}) // the caller knows what it may do with these
                return list;
            std::vector<Block> nodes(list.begin(), list.end());
            shuffle(nodes, 1, std::max<std::size_t>(nodes.size(), 1) - 1);
            const BlockList changed(nodes);
            return sharesNodes(list, changed) ? list : changed;
        });
    }

    struct Parent {
        ParentId id = {};
        Children children = {};
        std::size_t columns = 0;   // the grid's, for a table or a row
        bool isFieldBlock = false; // must start with a paragraph
    };

    static std::vector<Parent> parentsOf(const Document& document) {
        std::vector<Parent> result;
        const auto listed = [](const BlockList& list) {
            return std::vector<Block>(list.begin(), list.end());
        };
        for (const Ref<Story>& story : document.stories->all()) {
            result.push_back({story->id, listed(story->blocks), 0, false});
            eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
                using Node = std::remove_cvref_t<decltype(*node)>;
                if constexpr (requires { node->children; })
                    result.push_back({node->id, listed(node->children), 0, std::is_same_v<Node, FieldBlock>});
                if constexpr (requires { node->rows; }) {
                    result.push_back({node->id, node->rows, node->grid.size(), false});
                    for (const Ref<Row>& each : node->rows)
                        result.push_back({each->id, each->cells, node->grid.size(), false});
                }
            });
        }
        return result;
    }

    // New children to follow `result`, such that the list stays valid.
    void addNew(std::vector<Block>& result, const Parent& parent, std::size_t index, bool atEnd) {
        if (parent.isFieldBlock && index == 0)
            result.insert(result.begin(), newParagraph());
        for (std::size_t count = pick(3); count > 0; --count)
            result.push_back(newBlock());
        const auto& old = std::get<std::vector<Block>>(parent.children);
        const Block* last = !result.empty() ? &result.back() : index > 0 ? &old[index - 1] : nullptr;
        if (atEnd && (!last || !std::holds_alternative<Ref<Paragraph>>(*last)))
            result.push_back(newParagraph());
    }
    void addNew(std::vector<Ref<Row>>& result, const Parent& parent, std::size_t /*index*/, bool /*atEnd*/) {
        for (std::size_t count = pick(3); count > 0; --count)
            result.push_back(newRow(parent.columns, 1));
    }
    void addNew(std::vector<Ref<Cell>>& result, const Parent& parent, std::size_t count, std::size_t old) {
        const std::size_t staying = std::get<std::vector<Ref<Cell>>>(parent.children).size() - old;
        for (; count > 0 && staying + result.size() < parent.columns; --count)
            result.push_back(newCell(1));
    }

    Step replaceChildren(const Document& document) {
        const std::vector<Parent> parents = parentsOf(document);
        const Parent& parent = parents[pick(parents.size())];
        return std::visit(
            [&](const auto& children) -> Step {
                using Nodes = std::remove_cvref_t<decltype(children)>;
                const std::size_t index = pick(children.size() + 1);
                const std::size_t count = pick(std::min<std::size_t>(children.size() - index, 5) + 1);
                const auto from = children.begin() + signedOf(index);
                const Children old = Nodes(from, from + signedOf(count));
                Nodes now;
                if (pick(2) == 0) { // the same nodes again, some with other text, some gone or moved
                    now = std::get<Nodes>(fromList(rebuilt(asList(old)), old));
                    shuffle(now, 0, now.size());
                }
                if constexpr (std::is_same_v<Nodes, std::vector<Ref<Cell>>>)
                    addNew(now, parent, pick(3), count);
                else
                    addNew(now, parent, index, index + count == children.size());

                const Shadow units = shadow;
                forget(asList(old));
                note(asList(now), units);
                ReplaceChildren step{parent.id, index, count, now, {}};
                if (pick(3) == 0)
                    step.fallback = fallback = placeBeside(document, parent.id);
                return step;
            },
            parent.children);
    }

    // A place in a paragraph of the parent's story that the step leaves alone, if there is one.
    std::optional<Position> placeBeside(const Document& document, const ParentId& parent) {
        std::vector<Position> places;
        for (const Ref<Story>& story : document.stories->all()) {
            bool here = parent == ParentId(story->id);
            std::vector<Position> found;
            eachNode(story->blocks, [&](const auto& node) {
                here = here || parent == ParentId(node->id);
                if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>)
                    if (!replaced.contains(node->id))
                        found.push_back({node->id, offsetIn(node->text)});
            });
            if (here)
                places = found;
        }
        return places.empty() ? std::nullopt : std::optional(places[pick(places.size())]);
    }

    Step setStory(const Document& document) {
        const auto all = document.stories->all();
        const std::size_t which = pick(all.size() + 1);
        const bool isNeeded = which < all.size() &&
                              (all[which]->kind == StoryKind::Body || all[which]->kind == StoryKind::Comment);
        if (which < all.size() && !isNeeded && pick(2) == 0) {
            forget(all[which]->blocks);
            return SetPart{RemoveStory{all[which]->id}};
        }
        Story story{{nextId_++}, StoryKind::Footer, {}, {}};
        BlockList old;
        if (which < all.size()) {
            story = *all[which];
            old = story.blocks;
            if (pick(4) == 0) {
                story.blocks = {};
            } else {
                const BlockList same = rebuilt(old);
                std::vector<Block> nodes(same.begin(), same.end());
                shuffle(nodes, 0, nodes.size() - 1); // the last may have to end the story
                story.blocks = BlockList(nodes);
            }
        }
        const std::vector<Block> more{newBlock(), newParagraph()};
        story.blocks = story.blocks.insert(pick(2) == 0 ? 0 : story.blocks.size(), more);
        const Shadow units = shadow;
        forget(old);
        note(story.blocks, units);
        return SetPart{SetStory{ref(std::move(story))}};
    }

    Step setPart(const Document& document) {
        touched.clear();
        switch (pick(6)) {
        case 0: {
            StyleSheet styles = *document.styles;
            styles.defaultRun = ref(bold());
            return SetPart{ref(std::move(styles))};
        }
        case 1:
            return SetPart{ref(Numbering{{{{pick(9)}, {}, {}, {}, {}}}, {}, {}})};
        case 2: {
            DocSettings settings;
            settings.defaultTabStop = static_cast<Emu>(pick(1000));
            return SetPart{ref(settings)};
        }
        case 3:
            return SetPart{ref(only(&SectionProps::pageWidth, static_cast<Emu>(pick(1000))))};
        case 4: {
            Document changed = document;
            for (int i = 0; i < 4; ++i)
                static_cast<void>(applyStep(changed, anchors.next(changed)));
            return SetPart{changed.anchors};
        }
        default: {
            std::vector<Comment> comments(document.comments->all().begin(), document.comments->all().end());
            for (Comment& comment : comments)
                comment.dateText = std::to_string(pick(1000));
            return SetPart{ref(CommentTable(std::move(comments)))};
        }
        }
    }

    std::mt19937 random_;
    std::uint64_t nextId_ = 1;
    std::uint64_t nextTag_ = 1;
    std::array<Ref<Link>, 2> links_{ref(Link{u"https://example.org", {}, {}}),
                                    ref(Link{u"https://example.org", {}, {}})};
    // Two are equal, so that a node with the wrong one looks right on its own.
    std::array<Ref<RevisionInfo>, 3> infos_{ref(RevisionInfo{u"Ann", "2026"}),
                                            ref(RevisionInfo{u"Ann", "2026"}),
                                            ref(RevisionInfo{u"Bob", "2026"})};
};

} // namespace de::test
