#include "core/model/validate.h"

#include "support/everything.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using Paragraphs = std::map<BlockId, Ref<Paragraph>>;

Paragraphs paragraphsOf(const Document& document) {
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

// Inserts one UTF-16 unit, an object character if `object` is given, into the run at the offset.
void insertUnit(Paragraph& paragraph, std::size_t offset, char16_t unit,
                std::optional<InlineObject> object = {}) {
    if (object) {
        const auto before = std::count(
            paragraph.text.begin(), paragraph.text.begin() + static_cast<std::ptrdiff_t>(offset), u'\uFFFC');
        paragraph.objects.insert(paragraph.objects.begin() + before, *object);
    }
    paragraph.text.insert(offset, 1, unit);
    if (paragraph.runs.empty())
        paragraph.runs.emplace_back();
    bool grows = false;
    for (Run& run : paragraph.runs) {
        grows = grows || run.end >= offset;
        run.end += grows ? 1U : 0U;
    }
}

void eraseUnit(Paragraph& paragraph, std::size_t offset) {
    if (paragraph.text[offset] == u'\uFFFC')
        paragraph.objects.erase(paragraph.objects.begin() +
                                std::count(paragraph.text.begin(),
                                           paragraph.text.begin() + static_cast<std::ptrdiff_t>(offset),
                                           u'\uFFFC'));
    paragraph.text.erase(offset, 1);
    std::vector<Run> runs;
    std::uint32_t end = 0;
    for (Run run : paragraph.runs) {
        run.end -= run.end > offset ? 1U : 0U;
        if (run.end == end)
            continue;
        end = run.end;
        if (!runs.empty() && sameAttributes(runs.back(), run))
            runs.back().end = end;
        else
            runs.push_back(run);
    }
    paragraph.runs = std::move(runs);
}

// Small edits, right and wrong ones, to a document. Repeatable for a seed.
class RandomEdit {
public:
    explicit RandomEdit(std::uint32_t seed) : random_(seed) {}

    // Applies one edit and names it. At most one edit of a transaction may be a block move: two could change
    // the order of siblings, which validateTouched says it does not follow.
    std::string apply(Document& document, bool mayMoveBlock);

private:
    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    BlockId anyParagraph(const Document& document) {
        const Paragraphs all = paragraphsOf(document);
        return std::next(all.begin(), static_cast<std::ptrdiff_t>(pick(all.size())))->first;
    }

    Story anyStory(const Document& document) {
        const auto all = document.stories->all();
        return *all[pick(all.size())];
    }

    template <class Change> void change(Document& document, BlockId id, const Change& change) {
        for (const Ref<Story>& each :
             std::vector(document.stories->all().begin(), document.stories->all().end())) {
            Story copy = *each;
            copy.blocks = withParagraph(each->blocks, id, change);
            if (!sharesNodes(copy.blocks, each->blocks))
                document = withStory(document, copy);
        }
    }

    // Calls change(list) for one list of blocks, in any story, cell or container.
    template <class Change> void changeList(Document& document, const Change& change) {
        Story target = anyStory(document);
        std::size_t lists = 0;
        withLists(target.blocks, {}, [&lists](const BlockList& list, BlockId /*parent*/) {
            ++lists;
            return list;
        });
        std::size_t chosen = pick(lists);
        target.blocks = withLists(target.blocks, {}, [&](const BlockList& list, BlockId /*parent*/) {
            return chosen-- == 0 ? change(list) : list;
        });
        document = withStory(document, target);
    }

    void moveMarker(Document& document);
    void moveBlock(Document& document);
    void changeTable(Document& document);
    void changeAnchor(Document& document);

    std::mt19937 random_;
    std::uint64_t nextId_ = 1000; // of blocks and anchors
};

std::string RandomEdit::apply(Document& document, bool mayMoveBlock) {
    switch (pick(mayMoveBlock ? 16 : 15)) {
    case 0:
    case 1:
        change(document, anyParagraph(document), [this](Paragraph& v) {
            const char16_t unit = pick(20) == 0 ? u'\u0001' : u'x'; // the order of arguments is unspecified
            insertUnit(v, pick(v.text.size() + 1), unit);
        });
        return "type";
    case 2:
        change(document, anyParagraph(document), [this](Paragraph& v) {
            if (!v.text.empty())
                eraseUnit(v, pick(v.text.size()));
        });
        return "delete a character";
    case 3:
        change(document, anyParagraph(document), [this](Paragraph& v) {
            if (pick(2) == 0)
                v.runs.emplace_back();
            else
                v.props = ref(only(&ParagraphProps::numbering, NumId{pick(3)}));
        });
        return "break the runs or change the numbering";
    case 4:
        change(document, anyParagraph(document), [this](Paragraph& v) {
            v.mark.sectionBreak =
                v.mark.sectionBreak ? nullptr : ref(only(&SectionProps::headerEven, StoryId{3}));
            v.id = pick(4) == 0 ? BlockId{pick(30)} : v.id;
        });
        return "toggle a section break, perhaps with another ID";
    case 5:
    case 6:
    case 7:
        moveMarker(document);
        return "move a field marker";
    case 8: {
        Story changed = anyStory(document);
        changed.kind = static_cast<StoryKind>(pick(5));
        document = withStory(document, changed);
        return "change a story's kind";
    }
    case 9:
        changeTable(document);
        return "change a table";
    case 10:
    case 11:
        changeAnchor(document);
        return "change an anchor";
    case 12:
        changeList(document, [this](const BlockList& list) {
            Paragraph added = p(u"new");
            added.id = {nextId_++};
            return list.insert(pick(list.size() + 1), std::vector<Block>{block(added)});
        });
        return "insert a paragraph";
    case 13:
        changeList(document, [this](const BlockList& list) {
            return list.empty() ? list : list.erase(pick(list.size()));
        });
        return "erase a block";
    case 14:
        document.finalSection = ref(only(&SectionProps::headerDefault, StoryId{pick(7)}));
        return "change the final section";
    default:
        moveBlock(document);
        return "move a block";
    }
}

// Takes a marker out of one paragraph and puts it into another one, or drops it.
void RandomEdit::moveMarker(Document& document) {
    std::vector<std::pair<BlockId, std::size_t>> places;
    for (const auto& [id, paragraph] : paragraphsOf(document)) {
        std::size_t object = 0;
        for (std::size_t i = 0; i < paragraph->text.size(); ++i) {
            if (paragraph->text[i] != u'\uFFFC')
                continue;
            const auto* opaque = std::get_if<Ref<OpaqueInline>>(&paragraph->objects[object++]);
            if (opaque && (*opaque)->role != MarkerRole::None)
                places.emplace_back(id, i);
        }
    }
    if (places.empty())
        return;
    const auto [from, offset] = places[pick(places.size())];
    std::optional<InlineObject> marker;
    change(document, from, [&marker, at = offset](Paragraph& v) {
        if (at >= v.text.size() || v.text[at] != u'\uFFFC') // an earlier edit gave two paragraphs this ID
            return;
        marker = v.objects[static_cast<std::size_t>(
            std::count(v.text.begin(), v.text.begin() + static_cast<std::ptrdiff_t>(at), u'\uFFFC'))];
        eraseUnit(v, at);
    });
    if (pick(8) != 0)
        change(document, anyParagraph(document),
               [&](Paragraph& v) { insertUnit(v, pick(v.text.size() + 1), u'\uFFFC', marker); });
}

// Moves a block into another list, unchanged.
void RandomEdit::moveBlock(Document& document) {
    std::optional<Block> moved;
    std::optional<BlockId> home;
    Story from = anyStory(document);
    const BlockId wanted = anyParagraph(document);
    from.blocks = withLists(from.blocks, {}, [&](BlockList list, BlockId parent) {
        if (moved || !list.find(wanted))
            return list;
        moved = *list.find(wanted);
        home = parent;
        return list.erase(list.indexOf(wanted));
    });
    if (!moved)
        return;
    document = withStory(document, from);
    Story to = anyStory(document);
    const std::size_t skipped = pick(3);
    std::size_t seen = 0;
    to.blocks = withLists(to.blocks, {}, [&](BlockList list, BlockId parent) {
        const bool isHome = from.id == to.id && parent == *home;
        if (!moved || isHome || seen++ < skipped)
            return list;
        list = list.insert(pick(list.size() + 1), std::vector<Block>{*moved});
        moved.reset();
        return list;
    });
    document = withStory(document, to);
}

void RandomEdit::changeTable(Document& document) {
    if (!document.stories->body())
        return; // an earlier edit of this transaction changed its kind
    const std::size_t what = pick(5);
    BlockList blocks = body(document);
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        const auto* found = std::get_if<Ref<Table>>(&blocks.at(i));
        if (!found || (*found)->rows.empty())
            continue;
        Table copy = **found;
        const std::size_t at = pick(copy.rows.size());
        Row changed = *copy.rows[at];
        if (what == 0) {
            copy.rows.erase(copy.rows.begin() + static_cast<std::ptrdiff_t>(at));
        } else if (what == 1) {
            copy.grid.resize(pick(5));
        } else if (!changed.cells.empty()) {
            const std::size_t column = pick(changed.cells.size());
            Cell inside = *changed.cells[column];
            CellProps props = *inside.props;
            if (what == 2)
                props.gridSpan = static_cast<std::uint32_t>(pick(4));
            else if (what == 3)
                props.verticalMerge = pick(2) == 0 ? VerticalMerge::Start : VerticalMerge::Continue;
            inside.props = ref(props);
            if (what == 4)
                changed.cells.erase(changed.cells.begin() + static_cast<std::ptrdiff_t>(column));
            else
                changed.cells[column] = ref(inside);
            copy.rows[at] = ref(changed);
        }
        document = withBody(document, blocks.replace(i, block(copy)));
        return;
    }
}

void RandomEdit::changeAnchor(Document& document) {
    std::vector<AnchorRecord> records;
    records.reserve(document.anchors->size() + 1);
    for (std::size_t i = 0; i < document.anchors->size(); ++i)
        records.push_back(document.anchors->at(i));
    const std::size_t what = pick(4);
    if (what == 0 || records.empty()) { // a content control in one paragraph
        const BlockId id = anyParagraph(document);
        const std::size_t length = paragraphsOf(document).at(id)->text.size();
        const auto a = static_cast<std::uint32_t>(pick(length + 1));
        const auto b = static_cast<std::uint32_t>(pick(length + 1));
        records.push_back(
            {{{nextId_++}, AnchorKind::InlineWrapper, {id, std::min(a, b)}, {id, std::max(a, b)}},
             ref(AnchorPayload{{}, ref(OpaqueXml{}), {}})});
    } else if (what == 1) {
        records.erase(records.begin() + static_cast<std::ptrdiff_t>(pick(records.size())));
    } else {
        Anchor& anchor = records[pick(records.size())].anchor;
        Position& end = pick(2) == 0 ? anchor.start : anchor.end;
        if (what == 2)
            end.offset = static_cast<std::uint32_t>(pick(8));
        else
            end.block = anyParagraph(document);
    }
    document.anchors = ref(AnchorTable(records));
}

using Found = std::set<std::pair<int, BlockId>>;

Found summary(const std::vector<Violation>& violations) {
    Found result;
    for (const Violation& violation : violations)
        result.emplace(violation.invariant, violation.block);
    return result;
}

} // namespace

TEST_CASE("on random edits, touched validation finds what full validation finds") {
    constexpr std::uint32_t firstSeed = 20261221;
    std::map<int, int> foundByRule;
    int valid = 0;
    int excused = 0;
    for (std::uint32_t seed = firstSeed; seed < firstSeed + 60; ++seed) {
        RandomEdit edit(seed);
        std::mt19937 random(seed + 1000000);
        Document before = everything();
        for (int transaction = 0; transaction < 50; ++transaction) {
            Document after = before;
            std::string edits;
            const std::size_t count = random() % 4 == 0 ? 3 : 1;
            bool blockMoved = false;
            for (std::size_t i = 0; i < count; ++i) {
                const std::string name = edit.apply(after, !blockMoved);
                blockMoved = blockMoved || name == "move a block";
                edits += name + "; ";
            }
            INFO("seed " << seed << ", transaction " << transaction << ": " << edits);

            const Found all = summary(validate(after));
            const Found touched = summary(validateTouched(before, after));
            // It reports nothing that full validation does not, and all the rest except for one gap.
            REQUIRE(std::ranges::includes(all, touched));
            // validate.h names the gap: rule 6 in a paragraph that did not change itself.
            const Paragraphs old = paragraphsOf(before);
            const Paragraphs now = paragraphsOf(after);
            const auto isExcused = [&](const std::pair<int, BlockId>& found) {
                const auto a = old.find(found.second);
                const auto b = now.find(found.second);
                return found.first == 6 && a != old.end() && b != now.end() && a->second == b->second;
            };
            for (const auto& found : all) {
                if (touched.contains(found))
                    continue;
                INFO("rule " << found.first << " in block " << found.second.value);
                REQUIRE(isExcused(found));
                ++excused;
            }

            for (const auto& [rule, block] : all)
                ++foundByRule[rule];
            if (all.empty()) {
                ++valid;
                before = after;
            }
        }
    }
    // The edits must reach every rule, the gap, and enough valid documents.
    for (int rule = 0; rule <= 6; ++rule) {
        INFO("rule " << rule);
        CHECK(foundByRule[rule] >= 20);
    }
    CHECK(excused > 0);
    CHECK(valid >= 500);
}
