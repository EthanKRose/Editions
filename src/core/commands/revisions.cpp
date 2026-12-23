#include "core/commands/revisions.h"

#include "core/commands/change_resolver.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace de {

namespace {

// The record of a formatting change: the first old properties stay, and none is needed for a change back to
// them.
template <class P>
Ref<PropsChange<P>> recordOf(const Ref<PropsChange<P>>& old, const Ref<P>& before, const P& now,
                             const Ref<RevisionInfo>& info) {
    const Ref<P>& first = old ? old->old : before;
    if (*first == now)
        return nullptr;
    return std::make_shared<const PropsChange<P>>(PropsChange<P>{info, first});
}

// Marks without anything in them are none.
Ref<RevisionMarks> shared(RevisionMarks marks) {
    if (!marks.inserted && !marks.deleted && !marks.formatted)
        return nullptr;
    return std::make_shared<const RevisionMarks>(std::move(marks));
}

bool isInSameMinute(std::string_view a, std::string_view b) {
    constexpr std::size_t length = std::string_view("2026-12-22T14:05").size();
    return a.size() >= length && a.substr(0, length) == b.substr(0, length);
}

// The caret at `at` after the range was deleted for real.
Position mappedOver(const Document& document, const Range& range, Position at) {
    Draft draft(document, at);
    deleteRange(draft, range);
    return draft.caret();
}

} // namespace

std::string revisionDate(std::chrono::system_clock::time_point time) {
    const auto day = std::chrono::floor<std::chrono::days>(time);
    const std::chrono::year_month_day date(day);
    const std::chrono::hh_mm_ss clock(std::chrono::floor<std::chrono::seconds>(time - day));
    const auto digits = [](auto value, std::size_t count) {
        const std::string text = std::to_string(value);
        return std::string(count - std::min(count, text.size()), '0') + text;
    };
    return digits(static_cast<int>(date.year()), 4) + '-' + digits(static_cast<unsigned>(date.month()), 2) +
           '-' + digits(static_cast<unsigned>(date.day()), 2) + 'T' + digits(clock.hours().count(), 2) + ':' +
           digits(clock.minutes().count(), 2) + ':' + digits(clock.seconds().count(), 2) + 'Z';
}

const Ref<RevisionInfo>& Revisions::info() {
    if (!info_)
        info_ = std::make_shared<const RevisionInfo>(
            RevisionInfo{context_.author, revisionDate(context_.wallClock())});
    return info_;
}

bool Revisions::isMine(const Ref<RevisionMarks>& marks) const {
    return marks && marks->inserted && marks->inserted->info->author == context_.author;
}

bool Revisions::isEmpty(const Paragraph& paragraph) const {
    return isOn() ? isAllDeleted(paragraph) : paragraph.text.empty();
}

bool Revisions::isReplaceable(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) const {
    if (!isOn() || from == to)
        return true;
    std::uint32_t begin = 0;
    for (const Run& run : paragraph.runs) {
        if (begin < to && run.end > from && !isMine(run.marks))
            return false;
        begin = run.end;
    }
    PairCounts pairs; // their partners may have to be marked
    countPairs(sliceOf(paragraph, from, to).objects, pairs);
    return pairs.empty();
}

void Revisions::removeEmptyParagraph(Draft& draft, BlockId id) {
    if (!isOn())
        return de::removeEmptyParagraph(draft, id);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (paragraph && isEmpty(*paragraph) && mayGoIfEmpty(draft.document(), id, true))
        deleteMark(draft, id);
}

Position Revisions::placeBehind(const Document& document, const Range& range, bool isSelection,
                                const Draft& untracked) {
    const auto& [from, to] = range;
    const Position caret = untracked.caret();
    if (from.block == to.block || (isSelection && coversStory(document, range)) ||
        mappedOver(document, range, to) == caret) // they are joined
        return to;

    // What is left of a cell or container in which the range ends or starts is one paragraph, joined with the
    // last one there. If the range goes on inside it, the paragraph stays before a table or container.
    const std::optional<BlockPath> left = findNode(untracked.document(), caret.block);
    const std::optional<BlockPath> end = findNode(document, to.block);
    BlockId block = caret.block;
    if (left && end && left->levels.size() > 1) {
        const auto idOf = [](const BlockPath::Level& level) {
            return std::visit([](const auto& node) { return node->id; }, level.node);
        };
        const BlockId holder = idOf(left->levels[1]);
        const std::optional<BlockPath> old = findNode(document, holder);
        if (old && std::ranges::find(end->levels, holder, idOf) == end->levels.end())
            std::visit(
                [&block]([[maybe_unused]] const auto& node) {
                    if constexpr (holdsBlocks<std::remove_cvref_t<decltype(*node)>>)
                        walk(node->children, [&block](BlockId id, const Paragraph* paragraph) {
                            if (paragraph)
                                block = id;
                        });
                },
                old->levels.front().node);
    }
    const std::optional<BlockPath> path = findNode(document, block);
    if (!path)
        return to;
    // If the end of the paragraph is deleted already, it will be joined with the next one.
    const BlockList& siblings = *path->siblings();
    const Paragraph* paragraph = nullptr;
    for (std::size_t i = path->levels.front().index; i < siblings.size(); ++i) {
        const auto* next = std::get_if<Ref<Paragraph>>(&siblings.at(i));
        if (!next)
            break;
        paragraph = next->get();
        if (!paragraph->mark.marks || !paragraph->mark.marks->deleted)
            break;
    }
    return paragraph ? Position{paragraph->id, static_cast<std::uint32_t>(paragraph->text.size())} : to;
}

Draft Revisions::withMarks(const Range& range, bool isSelection, const Draft& untracked) {
    const Position place = placeBehind(context_.document, range, isSelection, untracked);
    Draft result(context_.document, place);
    deleteRange(result, range, isSelection, place.block);
    return result;
}

Run Revisions::inserted(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to, Run run) {
    if (!isOn())
        return run;
    Ref<RevisionInfo> by = info();
    for (const std::uint32_t offset : std::array{from > 0 ? from - 1 : from, from, to}) {
        if (offset >= paragraph.text.size())
            continue;
        const Ref<RevisionMarks>& marks = runAt(paragraph, offset).marks;
        if (isMine(marks) && marks->inserted &&
            isInSameMinute(marks->inserted->info->dateText, by->dateText)) {
            by = marks->inserted->info;
            break;
        }
    }
    run.marks = shared({ChangeMark{std::move(by), {}}, {}, {}});
    return run;
}

Ref<RevisionMarks> Revisions::insertedMark(const ParagraphMark& old) {
    return isOn() ? shared({ChangeMark{info(), {}}, {}, old.marks ? old.marks->formatted : nullptr})
                  : nullptr;
}

Ref<RevisionMarks> Revisions::formattedMarks(const Ref<RevisionMarks>& marks, const RunProps& now,
                                             const Ref<RunProps>& before) {
    if (!isOn() || *before == now)
        return marks;
    RevisionMarks result = marks ? *marks : RevisionMarks();
    const Ref<PropsChange<RunProps>> record = recordOf(result.formatted, before, now, info());
    if (isMine(marks) && record)
        return marks;
    result.formatted = record;
    return shared(std::move(result));
}

Run Revisions::formatted(Run run, const Ref<RunProps>& now) {
    run.marks = formattedMarks(run.marks, *now, run.props);
    run.props = now;
    return run;
}

ParagraphMark Revisions::formatted(ParagraphMark mark, const Ref<RunProps>& now) {
    mark.marks = formattedMarks(mark.marks, *now, mark.props);
    mark.props = now;
    return mark;
}

ParagraphMark Revisions::formattedByEnter(ParagraphMark mark, const Ref<RunProps>& now) {
    const Ref<PropsChange<RunProps>> older = mark.marks ? mark.marks->formatted : nullptr;
    if (!isOn() || !older || *mark.props == *now)
        return formatted(std::move(mark), now);
    RevisionMarks marks = *mark.marks;
    marks.formatted =
        std::make_shared<const PropsChange<RunProps>>(PropsChange<RunProps>{info(), older->old});
    mark.marks = shared(std::move(marks));
    mark.props = now;
    return mark;
}

ParagraphAttrs Revisions::formattedByEnter(ParagraphAttrs attrs, const Ref<ParagraphProps>& now) {
    const Ref<PropsChange<ParagraphProps>> older = attrs.propsChange;
    if (!isOn() || !older || *attrs.props == *now)
        return formatted(std::move(attrs), now);
    attrs.propsChange =
        std::make_shared<const PropsChange<ParagraphProps>>(PropsChange<ParagraphProps>{info(), older->old});
    attrs.props = now;
    return attrs;
}

ParagraphAttrs Revisions::formatted(ParagraphAttrs attrs, const Ref<ParagraphProps>& now) {
    // Also for a paragraph whose end I inserted: if that is rejected, its text stays with these properties.
    if (isOn() && *attrs.props != *now)
        attrs.propsChange = recordOf(attrs.propsChange, attrs.props, *now, info());
    attrs.props = now;
    return attrs;
}

template <class Node, class Props> Node Revisions::formattedNode(Node node, const Ref<Props>& now) {
    const Ref<PropsChange<Props>> older = node.propsChange;
    const auto record = [this](const Ref<Props>& old) {
        return std::make_shared<const PropsChange<Props>>(PropsChange<Props>{info(), old});
    };
    const Ref<Props> before = std::exchange(node.props, now);
    if (!isOn())
        return node;
    node.propsChange = record(before);
    if (*oldProps(node) == *now) { // nothing changed that a rejection gives back
        node.propsChange = older;
        return node;
    }
    if (older)
        node.propsChange = record(older->old);
    if (*oldProps(node) == *now)
        node.propsChange = nullptr;
    return node;
}
Table Revisions::formatted(Table table, const Ref<TableProps>& now) {
    return formattedNode(std::move(table), now);
}
Row Revisions::formatted(Row row, const Ref<RowProps>& now) { return formattedNode(std::move(row), now); }
Cell Revisions::formatted(Cell cell, const Ref<CellProps>& now) {
    return formattedNode(std::move(cell), now);
}

bool Revisions::isFromInsertedEnd(const Document& document, const Paragraph& paragraph,
                                  const Ref<RevisionInfo>& info) {
    if (info->author != context_.author)
        return false;
    // Looking up the paragraph before takes a walk, so not for each of thousands: hardly any has one.
    if (!insertedEnds_) {
        insertedEnds_.emplace();
        for (const Ref<Story>& story : context_.document.stories->all())
            walk(story->blocks, [this](BlockId /*id*/, const Paragraph* each) {
                if (each && each->mark.marks && each->mark.marks->inserted)
                    insertedEnds_->insert(each->mark.marks->inserted->info.get());
            });
    }
    if (info != info_ && !insertedEnds_->contains(info.get()))
        return false;
    const Ref<Paragraph> previous = previousSibling(document, paragraph.id);
    const Ref<RevisionMarks> marks = previous ? previous->mark.marks : nullptr;
    return marks && marks->inserted && marks->inserted->info == info;
}

ParagraphAttrs Revisions::formatted(const Document& document, const Paragraph& paragraph,
                                    const Ref<ParagraphProps>& now) {
    ParagraphAttrs result = formatted(attrsOf(paragraph), now);
    const Ref<PropsChange<ParagraphProps>>& old = paragraph.propsChange;
    if (isOn() && result.propsChange && old && isFromInsertedEnd(document, paragraph, old->info))
        result.propsChange = old; // with the first old properties, as in the new record
    return result;
}

ParagraphMark Revisions::formatted(const Document& document, const Paragraph& paragraph,
                                   const Ref<RunProps>& now) {
    ParagraphMark result = formatted(paragraph.mark, now);
    const Ref<PropsChange<RunProps>> old = paragraph.mark.marks ? paragraph.mark.marks->formatted : nullptr;
    if (!isOn() || !old || !result.marks || !result.marks->formatted || result.marks->formatted == old ||
        !isFromInsertedEnd(document, paragraph, old->info))
        return result;
    RevisionMarks marks = *result.marks;
    marks.formatted = old;
    result.marks = shared(std::move(marks));
    return result;
}

} // namespace de
