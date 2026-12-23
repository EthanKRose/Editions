#pragma once

#include "core/commands/tables.h"
#include "core/model/document.h"
#include "support/build.h"
#include "support/random_documents.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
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
        for (const Ref<Story>& old : document.stories->all()) {
            Story story = *old;
            story.blocks = list(story.blocks, false);
            document = withStory(std::move(document), std::move(story));
        }
        document.finalSection = section(document.finalSection);
        return random_documents::withoutAnchors(std::move(document));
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
        // whose place a neighbour gets.
        std::vector<std::pair<std::size_t, std::size_t>> lost;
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
            std::vector<std::pair<std::size_t, std::size_t>> nextLost;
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
                const bool isLost = look.verticalMerge == VerticalMerge::Continue &&
                                    std::ranges::find(lost, place) != lost.end();
                if (goes(row.marks) || goes(cell.marks)) {
                    if (isRowLeft || isLost || look.verticalMerge != VerticalMerge::Continue)
                        nextLost.push_back(place);
                    if (row.cells.empty())
                        spare += span;
                    else
                        widen(row.cells.back(), span);
                    continue;
                }
                span += std::exchange(spare, 0U);
                look.gridSpan = span > 1 ? std::optional(span) : std::nullopt;
                if (isLost)
                    look.verticalMerge = VerticalMerge::Start;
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

private:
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
        return ref(std::move(result));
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
