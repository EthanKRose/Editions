#pragma once

#include "core/commands/draft.h"
#include "core/commands/sections.h"
#include "core/commands/tables.h"
#include "core/model/document.h"
#include "core/model/walk.h"
#include "support/build.h"
#include "support/random_documents.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <variant>
#include <vector>

// A plain model of rejecting and accepting all tracked changes, as SPEC 6.5 says: on a copy of the document,
// one block after the other from the last to the first. For tests of the commands that track them. It leaves
// anchors out and does not compute widths.
namespace de::test::revision_model {

inline bool isInserted(const Ref<RevisionMarks>& marks) { return marks && marks->inserted; }
inline bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

enum class Resolution : std::uint8_t { Reject, Accept };

class Model {
public:
    explicit Model(Resolution resolution) : isReject_(resolution == Resolution::Reject) {}

    Document resolved(Document document) const {
        const std::set<StoryId> before = labelled(document);
        const std::set<StoryId> notes = notesUsedIn(document);
        const Ref<StoryMap> stories = document.stories; // held, as the loop replaces it
        for (const Ref<Story>& old : stories->all()) {
            Story story = *old;
            story.blocks = list(story.blocks, false);
            document = withStory(std::move(document), std::move(story));
        }
        document.finalSection = section(document.finalSection);
        keepShown(document, before);
        dropNotes(document, notes);
        return random_documents::withoutAnchors(std::move(document));
    }

    static std::set<StoryId> notesUsedIn(const Document& document) {
        std::set<StoryId> result;
        for (const Ref<Story>& story : document.stories->all())
            walk(story->blocks, [&result](BlockId /*id*/, const Paragraph* paragraph) {
                if (paragraph)
                    eachNote(paragraph->objects, [&](const NoteRef& note) { result.insert(note.story); });
            });
        return result;
    }
    // Notes that have lost their last reference go, and with them those that only they refer to.
    static void dropNotes(Document& document, const std::set<StoryId>& before) {
        for (bool isDone = false; !isDone;) {
            isDone = true;
            const std::set<StoryId> used = notesUsedIn(document);
            for (const StoryId id : before) {
                const Ref<Story> note = used.contains(id) ? nullptr : document.stories->find(id);
                if (!note || note->kind != StoryKind::Footnote)
                    continue;
                document.stories = ref(document.stories->with(id, nullptr));
                isDone = false;
            }
        }
    }

    // The table without the rows and cells that go; the contents of the others stay as they are. Without
    // rows, null.
    Ref<Table> structure(const Table& table) const {
        // A column goes if a cell that goes covers it, but no other cell that lies in such columns alone.
        // Marks in rows that go count too: they may be the only ones.
        std::vector<bool> isGone(table.grid.size(), false);
        const auto eachCell = [&](const auto& visit) {
            for (const Ref<Row>& row : table.rows) {
                std::size_t column = row->props->gridBefore.value_or(0);
                for (const Ref<Cell>& cell : row->cells) {
                    const std::size_t end = column + cell->props->gridSpan.value_or(1);
                    if (goes(cell->marks) || !goes(row->marks))
                        visit(goes(cell->marks), column, end);
                    column = end;
                }
            }
        };
        eachCell([&](bool isGoing, std::size_t from, std::size_t to) {
            for (std::size_t i = from; isGoing && i < to; ++i)
                isGone.at(i) = true;
        });
        std::vector<bool> isKept(isGone.size(), false);
        eachCell([&](bool isGoing, std::size_t from, std::size_t to) {
            bool isInside = !isGoing;
            for (std::size_t i = from; i < to; ++i)
                isInside = isInside && isGone.at(i);
            for (std::size_t i = from; isInside && i < to; ++i)
                isKept.at(i) = true;
        });
        Table result = table;
        result.grid.clear();
        for (std::size_t i = 0; i < isGone.size(); ++i) {
            isGone[i] = isGone[i] && !isKept[i];
            if (!isGone[i])
                result.grid.push_back(table.grid[i]);
        }

        result.rows.clear();
        // Below these places a merge starts again: its start went, or the cell above in a row that stays,
        // whose place a neighbour gets. With a row that goes, what the merge shows is left for the next one.
        struct Lost {
            std::pair<std::size_t, std::size_t> place;
            std::optional<BlockList> shown;
        };
        std::vector<Lost> lost;
        for (const Ref<Row>& old : table.rows) {
            Row row = *old;
            RowProps props = isReject_ && row.propsChange ? *row.propsChange->old : *row.props;
            props.gridBefore = row.props->gridBefore;
            props.gridAfter = row.props->gridAfter;
            props.widthBefore = row.props->widthBefore;
            props.widthAfter = row.props->widthAfter;
            std::size_t column = 0;
            const auto left = [&](std::size_t span) {
                std::size_t count = 0;
                for (; span > 0; --span)
                    count += isGone.at(column++) ? 0U : 1U;
                return static_cast<std::uint32_t>(count);
            };
            const auto gap = [&](std::optional<std::uint32_t>& span) {
                if (const std::uint32_t now = left(span.value_or(0)); now > 0)
                    span = now;
                else
                    span.reset();
            };
            gap(props.gridBefore);
            row.cells.clear();
            std::vector<Lost> nextLost;
            const bool isRowLeft =
                !goes(row.marks) &&
                std::ranges::any_of(old->cells, [&](const Ref<Cell>& cell) { return !goes(cell->marks); });
            std::uint32_t spare = 0; // of cells that went before the first one left
            for (const Ref<Cell>& each : old->cells) {
                Cell cell = *each;
                CellProps look = isReject_ && cell.propsChange ? *cell.propsChange->old : *cell.props;
                look.gridSpan = cell.props->gridSpan;
                look.verticalMerge = cell.props->verticalMerge;
                look.width = cell.props->width;
                const std::pair place(column, column + look.gridSpan.value_or(1));
                std::uint32_t span = left(look.gridSpan.value_or(1));
                const auto above = std::ranges::find(lost, place, &Lost::place);
                const bool isLost = look.verticalMerge == VerticalMerge::Continue && above != lost.end();
                if (goes(row.marks) || goes(cell.marks)) {
                    if (isRowLeft || isLost || look.verticalMerge != VerticalMerge::Continue)
                        nextLost.push_back({place, !goes(row.marks) ? std::nullopt
                                                   : isLost         ? above->shown
                                                                    : std::optional(cell.children)});
                    if (row.cells.empty())
                        spare += span;
                    else
                        widen(row.cells.back(), span);
                    continue;
                }
                span += std::exchange(spare, 0U);
                look.gridSpan = span > 1 ? std::optional(span) : std::nullopt;
                if (isLost) {
                    look.verticalMerge = VerticalMerge::Start;
                    if (above->shown)
                        cell.children = joined(*above->shown, cell.children);
                }
                cell.props = ref(std::move(look));
                cell.marks = nullptr;
                cell.propsChange = nullptr;
                row.cells.push_back(ref(std::move(cell)));
            }
            lost = std::move(nextLost);
            gap(props.gridAfter);
            if (goes(row.marks) || (row.cells.empty() && !old->cells.empty()))
                continue;
            row.props = ref(std::move(props));
            row.marks = nullptr;
            row.propsChange = nullptr;
            result.rows.push_back(ref(std::move(row)));
        }
        if (isReject_ && result.propsChange) {
            TableProps props = *result.propsChange->old;
            props.width = result.props->width;
            result.props = ref(std::move(props));
        }
        result.propsChange = nullptr;
        if (result.rows.empty() && !table.rows.empty())
            return nullptr;
        return repairTable(ref(std::move(result)));
    }

    // What a cell shows that starts a merge again: hidden text comes last, and hidden empty paragraphs go.
    static BlockList joined(const BlockList& shown, const BlockList& hidden) {
        const auto isAny = [](const BlockList& blocks) {
            return std::ranges::any_of(blocks, [](const Block& block) {
                const auto* paragraph = std::get_if<Ref<Paragraph>>(&block);
                return !paragraph || !(*paragraph)->text.empty();
            });
        };
        if (!isAny(hidden))
            return shown;
        if (!isAny(shown))
            return hidden;
        std::vector<Block> result(shown.begin(), shown.end());
        result.insert(result.end(), hidden.begin(), hidden.end());
        return BlockList(result);
    }

    static bool names(const SectionProps& section, StoryId story) {
        return std::ranges::count(namedBy(section), std::optional(story)) > 0;
    }

private:
    // The headers and footers that a section names, or that it shows.
    using Headers = std::array<std::optional<StoryId>, 6>;
    static Headers namedBy(const SectionProps& section) {
        return {section.headerDefault, section.headerFirst, section.headerEven,
                section.footerDefault, section.footerFirst, section.footerEven};
    }
    // Those that the next section shows.
    static Headers shownWith(Headers shown, const Headers& named) {
        for (std::size_t i = 0; i < named.size(); ++i)
            if (named.at(i))
                shown.at(i) = named.at(i);
        return shown;
    }
    // Gives each section an object of its own and `change(section, shown before it)`, in reading order.
    template <class Change> static void eachSection(Document& document, const Change& change) {
        Headers shown;
        const auto next = [&](const Ref<SectionProps>& old) {
            SectionProps now = change(old, shown);
            shown = shownWith(shown, namedBy(now));
            return ref(std::move(now));
        };
        std::map<BlockId, Ref<SectionProps>> changed;
        eachNode(document.stories->body()->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->mark; })
                if (node->mark.sectionBreak)
                    changed.emplace(node->id, next(node->mark.sectionBreak));
        });
        for (const auto& [id, section] : changed)
            document =
                withBody(document,
                         withParagraph(document.stories->body()->blocks, id,
                                       [&](Paragraph& paragraph) { paragraph.mark.sectionBreak = section; }));
        document.finalSection = next(document.finalSection);
    }

    // Remembers the sections under their properties. Returns all stories that they name.
    std::set<StoryId> labelled(Document& document) const {
        eachSection(document, [](const Ref<SectionProps>& old, const Headers& /*shown*/) { return *old; });
        std::set<BlockId> inserted;
        eachNode(document.stories->body()->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->mark; })
                if (isInserted(node->mark.marks))
                    inserted.insert(node->id);
        });
        std::set<StoryId> result;
        sections_.clear();
        numbers_.clear();
        for (const SectionEnd& section : sectionsOf(document)) {
            numbers_[section.props] = sections_.size();
            sections_.push_back({namedBy(*section.props), isReject_ && inserted.contains(section.paragraph)});
            for (const std::optional<StoryId>& each : namedBy(*section.props))
                if (each)
                    result.insert(*each);
        }
        return result;
    }
    // A section that is left names what it showed, unless the one before it still shows that. What a rejected
    // insertion has named it takes only if no other names it. Stories that none names any more go.
    void keepShown(Document& document, const std::set<StoryId>& before) const {
        std::set<StoryId> unused = before;
        std::set<StoryId> named;
        std::set<std::size_t> left;
        for (const SectionEnd& section : sectionsOf(document)) {
            left.insert(numbers_.at(section.props));
            for (const std::optional<StoryId>& each : namedBy(*section.props))
                if (each)
                    named.insert(*each);
        }
        const auto use = [&unused](const SectionProps& section) {
            for (const std::optional<StoryId>& each : namedBy(section))
                if (each)
                    unused.erase(*each);
        };
        eachSection(document, [&](const Ref<SectionProps>& old, const Headers& shown) {
            SectionProps now = *old;
            const std::array fields{&now.headerDefault, &now.headerFirst, &now.headerEven,
                                    &now.footerDefault, &now.footerFirst, &now.footerEven};
            for (std::size_t i = 0; i < fields.size(); ++i) {
                // Back to the section that named what this one showed.
                std::size_t from = numbers_.at(old);
                while (from > 0 && !sections_.at(from).named.at(i))
                    --from;
                const auto& [names, isNew] = sections_.at(from);
                const std::optional<StoryId> wanted = names.at(i);
                if (!*fields.at(i) && wanted && wanted != shown.at(i) &&
                    !(isNew && !left.contains(from) && named.contains(*wanted)))
                    *fields.at(i) = wanted;
            }
            use(now);
            if (now.propsChange)
                use(*now.propsChange->old);
            return now;
        });
        for (const StoryId id : unused)
            document.stories = ref(document.stories->with(id, nullptr));
    }

    bool goes(const Ref<RevisionMarks>& marks) const {
        return isReject_ ? isInserted(marks) : isDeleted(marks);
    }

    // Which headers and footers it has stays.
    Ref<SectionProps> section(const Ref<SectionProps>& now) const {
        if (!now || !now->propsChange)
            return now;
        SectionProps result = isReject_ ? *now->propsChange->old : *now;
        result.headerDefault = now->headerDefault;
        result.headerFirst = now->headerFirst;
        result.headerEven = now->headerEven;
        result.footerDefault = now->footerDefault;
        result.footerFirst = now->footerFirst;
        result.footerEven = now->footerEven;
        result.propsChange = nullptr;
        const Ref<SectionProps> made = ref(std::move(result));
        numbers_[made] = numbers_.at(now);
        return made;
    }

    static void widen(Ref<Cell>& cell, std::uint32_t by) {
        Cell result = *cell;
        CellProps props = *result.props;
        if (by > 0)
            props.gridSpan = props.gridSpan.value_or(1) + by;
        result.props = ref(std::move(props));
        cell = ref(std::move(result));
    }

    static bool startsWithParagraph(const Block& block) {
        if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
            return startsWithParagraph((*wrapper)->children.at(0));
        return std::holds_alternative<Ref<Paragraph>>(block) ||
               std::holds_alternative<Ref<FieldBlock>>(block);
    }

    // `mustStart`: the list has to start with a paragraph.
    BlockList list(const BlockList& blocks, bool mustStart) const {
        std::vector<Block> result; // from the last to the first
        for (std::size_t i = blocks.size(); i-- > 0;) {
            const Block& block = blocks.at(i);
            if (const auto* held = std::get_if<Ref<Paragraph>>(&block)) {
                add(result, **held, mustStart && i == 0);
            } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                const Ref<Table> left = structure(**table);
                if (!left)
                    continue;
                Table copy = *left;
                for (Ref<Row>& row : copy.rows) {
                    Row line = *row;
                    for (Ref<Cell>& each : line.cells) {
                        Cell cell = *each;
                        cell.children = list(cell.children, false);
                        each = ref(std::move(cell));
                    }
                    row = ref(std::move(line));
                }
                result.emplace_back(ref(std::move(copy)));
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                Wrapper copy = **wrapper;
                copy.children = list(copy.children, mustStart && i == 0);
                result.emplace_back(ref(std::move(copy)));
            } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
                FieldBlock copy = **field;
                copy.children = list(copy.children, true);
                result.emplace_back(ref(std::move(copy)));
            } else {
                result.push_back(block);
            }
        }
        std::ranges::reverse(result);
        return BlockList(result);
    }

    // Text that goes and old formatting that returns, also in saved field results.
    Units left(const std::u16string& text, const std::vector<Run>& runs,
               const std::vector<InlineObject>& objects) const {
        Units units;
        for (Unit& unit : unitsOf(text, runs, objects)) {
            const Ref<RevisionMarks> marks = std::exchange(unit.attributes.marks, nullptr);
            if (goes(marks))
                continue;
            if (isReject_ && marks && marks->formatted)
                unit.attributes.props = marks->formatted->old;
            if (const auto* held = std::get_if<Ref<Field>>(&unit.object);
                held && unit.character == objectCharacter) {
                Field field = **held;
                Paragraph saved;
                setContent(saved, left(field.cached.text, field.cached.runs, field.cached.objects));
                field.cached = {std::move(saved.text), std::move(saved.runs), std::move(saved.objects)};
                unit.object = ref(std::move(field));
            }
            units.push_back(std::move(unit));
        }
        return units;
    }

    // The same for a paragraph, and an end that joins it to the next one.
    void add(std::vector<Block>& result, Paragraph paragraph, bool mustStay) const {
        Units units = left(paragraph.text, paragraph.runs, paragraph.objects);
        if (isReject_ && paragraph.propsChange)
            paragraph.props = paragraph.propsChange->old;
        paragraph.propsChange = nullptr;
        paragraph.mark.sectionBreak = section(paragraph.mark.sectionBreak);
        const Ref<RevisionMarks> marks = std::exchange(paragraph.mark.marks, nullptr);
        if (isReject_ && marks && marks->formatted)
            paragraph.mark.props = marks->formatted->old;
        if (goes(marks) && !result.empty()) {
            if (const auto* held = std::get_if<Ref<Paragraph>>(&result.back())) {
                const Paragraph next = **held;
                result.pop_back();
                if (units.empty())
                    paragraph.props = next.props;
                paragraph.mark = next.mark;
                for (Unit& unit : unitsOf(next.text, next.runs, next.objects))
                    units.push_back(std::move(unit));
            } else if (units.empty() && !(mustStay && !startsWithParagraph(result.back()))) {
                return;
            }
        }
        setContent(paragraph, units);
        result.emplace_back(ref(std::move(paragraph)));
    }

    bool isReject_;
    struct OldSection {
        Headers named;
        bool isNew = false; // its end was a tracked insertion
    };
    mutable std::vector<OldSection> sections_;
    mutable std::map<Ref<SectionProps>, std::size_t> numbers_;
};

inline Document rejected(Document document) {
    return Model(Resolution::Reject).resolved(std::move(document));
}
inline Document accepted(Document document) {
    return Model(Resolution::Accept).resolved(std::move(document));
}

// For comparing: without anchors and the widths of tables, which come from rounding, and with all stories,
// styles and lists that `like` has and no others, since those are not tracked.
inline Document comparable(Document document, const Document& like) {
    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& old : document.stories->all()) {
        if (!like.stories->find(old->id))
            continue;
        Story story = *old;
        story.blocks = withLists(story.blocks, {}, [](BlockList list, BlockId /*parent*/) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Block block = list.at(i);
                const auto* held = std::get_if<Ref<Table>>(&block);
                if (!held)
                    continue;
                Table table = **held;
                std::ranges::fill(table.grid, Emu{1});
                TableProps whole = *table.props;
                whole.width.reset();
                table.props = ref(std::move(whole));
                for (Ref<Row>& each : table.rows) {
                    Row row = *each;
                    RowProps props = *row.props;
                    props.widthBefore.reset();
                    props.widthAfter.reset();
                    row.props = ref(std::move(props));
                    for (Ref<Cell>& inner : row.cells) {
                        Cell cell = *inner;
                        CellProps look = *cell.props;
                        look.width.reset();
                        cell.props = ref(std::move(look));
                        inner = ref(std::move(cell));
                    }
                    each = ref(std::move(row));
                }
                list = list.replace(i, ref(std::move(table)));
            }
            return list;
        });
        stories.push_back(ref(std::move(story)));
    }
    document.stories = ref(StoryMap(std::move(stories)));
    document.styles = like.styles;
    document.numbering = like.numbering;
    document.comments = like.comments;
    return random_documents::withoutAnchors(std::move(document));
}

} // namespace de::test::revision_model
