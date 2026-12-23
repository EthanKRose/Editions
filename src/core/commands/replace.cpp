#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/find.h"
#include "core/commands/revisions.h"
#include "core/commands/text_search.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

// Copies the content of a paragraph from the start on, piece by piece, into new content.
class Copy {
public:
    Copy(const Paragraph& paragraph, std::uint32_t from)
        : paragraph_(paragraph), at_(from),
          object_(static_cast<std::size_t>(
              std::ranges::count(std::u16string_view(paragraph.text).substr(0, from), objectCharacter))),
          run_(static_cast<std::size_t>(std::ranges::upper_bound(paragraph.runs, from, {}, &Run::end) -
                                        paragraph.runs.begin())) {}

    std::uint32_t at() const { return at_; }
    std::uint32_t length() const { return static_cast<std::uint32_t>(content_.text.size()); }

    // What is up to this offset, each run as `change` gives it; nothing leaves it out.
    template <class Change> void take(std::uint32_t to, const Change& change) {
        while (at_ < to) {
            const Run& old = paragraph_.runs[run_];
            const std::uint32_t end = std::min(old.end, to);
            const std::u16string_view text = std::u16string_view(paragraph_.text).substr(at_, end - at_);
            const auto count = static_cast<std::size_t>(std::ranges::count(text, objectCharacter));
            if (std::optional<Run> run = change(old)) {
                const auto first = paragraph_.objects.begin() + static_cast<std::ptrdiff_t>(object_);
                content_.objects.insert(content_.objects.end(), first,
                                        first + static_cast<std::ptrdiff_t>(count));
                add(text, *std::move(run));
            }
            object_ += count;
            at_ = end;
            run_ += end == old.end ? 1U : 0U;
        }
    }
    void keep(std::uint32_t to) {
        take(to, [](const Run& run) { return std::optional(run); });
    }
    void add(std::u16string_view text, Run run) {
        if (text.empty())
            return;
        run.end = static_cast<std::uint32_t>(text.size());
        content_.text += text;
        appendRuns(content_.runs, {std::move(run)});
    }
    InlineSlice finish() { return std::move(content_); }

private:
    const Paragraph& paragraph_;
    std::uint32_t at_;
    std::size_t object_, run_; // the next ones
    InlineSlice content_;
};

using TextRange = std::pair<std::uint32_t, std::uint32_t>;

// How the places in a paragraph, or in replaced text alone, move. New text is behind the first text that it
// replaces.
struct Moved {
    std::uint32_t from = 0, to = 0;
    // Where each old offset is now, as the end of what is before it and as the start of what is behind it.
    std::vector<std::uint32_t> ends = {}, starts = {};
    std::vector<TextRange> matches = {}; // where they were
};

class Replacer {
public:
    Replacer(const EditContext& context, std::u16string text)
        : revisions_(context), text_(std::move(text)), draft_(context.document, context.selection.head) {
        for (const Anchor& anchor : context.document.anchors->anchors())
            for (const Position end : {anchor.start, anchor.end})
                places_.insert(end.block);
        places_.insert(context.selection.head.block);
    }

    Draft& draft() { return draft_; }
    // The end of the text that replaceIn() has put in last.
    std::uint32_t behind() const { return behind_; }
    // Whether the match does not read like the new text already.
    bool changes(const SeenText& seen, const SeenMatch& match) const {
        return match.isReplaceable &&
               std::u16string_view(seen.text).substr(match.from, match.to - match.from) != text_;
    }

    // The paragraph with all of these replaced. Put it in the draft, and then call moveAnchors().
    Ref<Paragraph> replaced(const Paragraph& paragraph, const SeenText& seen,
                            const std::vector<SeenMatch>& matches) {
        const auto length = static_cast<std::uint32_t>(paragraph.text.size());
        Moved* const moved =
            places_.contains(paragraph.id) ? &(moved_[paragraph.id] = Moved{0, length}) : nullptr;
        Copy copy(paragraph, 0);
        for (const SeenMatch& match : matches)
            replace(copy, paragraph, seen, match, moved);
        keep(copy, length, moved);
        InlineSlice content = copy.finish();
        Paragraph result = paragraph;
        result.text = std::move(content.text);
        result.runs = std::move(content.runs);
        result.objects = std::move(content.objects);
        return shared(std::move(result));
    }

    // Replaces one match in the draft.
    void replaceIn(const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match) {
        const TextMatch place = matchIn(paragraph, seen, match);
        const std::uint32_t from = place.from.offset;
        const std::uint32_t to = place.to.offset;
        Copy copy(paragraph, from);
        replace(copy, paragraph, seen, match, &(moved_[paragraph.id] = Moved{from, to}));
        draft_.add(ReplaceText{paragraph.id, from, to, copy.finish()});
    }

    // Puts the ends of anchors and the caret where they belong, and brings back anchors that a step took out
    // although something is left of them, or new text is in their place. In one step, since each looks at the
    // whole document. `before` is the document without the replacements.
    void moveAnchors(const Document& before) {
        const AnchorTable& now = *draft_.document().anchors;
        std::vector<AnchorRecord> records;
        for (std::size_t i = 0; i < before.anchors->size(); ++i) {
            const AnchorRecord old = before.anchors->at(i);
            std::optional<AnchorRecord> record = now.find(old.anchor.id);
            const Moved* const start = movedAt(old.anchor.start);
            const Moved* const end = movedAt(old.anchor.end);
            if (start || end) {
                Anchor wanted = record ? record->anchor : old.anchor;
                const bool isEmpty = old.anchor.start == old.anchor.end;
                if (start)
                    wanted.start.offset =
                        (isEmpty ? start->ends : start->starts)[old.anchor.start.offset - start->from];
                if (end)
                    wanted.end.offset = end->ends[old.anchor.end.offset - end->from];
                const bool isNothingLeft = !isEmpty && wanted.start.block == wanted.end.block &&
                                           wanted.start.offset >= wanted.end.offset;
                if (!isNothingLeft) {
                    record = AnchorRecord{wanted, old.payload};
                } else if (wanted.kind == AnchorKind::OpaqueRange && start) { // stays before the new text
                    wanted.start.offset = beforeNew(*start, old.anchor.start.offset);
                    wanted.end = wanted.start;
                    record = AnchorRecord{wanted, old.payload};
                } else {
                    record.reset();
                }
            }
            if (record)
                records.push_back(*std::move(record));
        }
        if (AnchorTable table(std::move(records)); table != now)
            draft_.add(SetPart{shared(std::move(table))});
    }
    Position placeOf(Position caret) const {
        const Moved* const moved = movedAt(caret);
        return moved ? Position{caret.block, beforeNew(*moved, caret.offset)} : caret;
    }

private:
    const Moved* movedAt(Position at) const {
        const auto found = moved_.find(at.block);
        return found != moved_.end() && found->second.from <= at.offset && at.offset <= found->second.to
                   ? &found->second
                   : nullptr;
    }
    // Where the place is now, or the start of the match that it is in.
    static std::uint32_t beforeNew(const Moved& moved, std::uint32_t offset) {
        const auto next = std::ranges::upper_bound(moved.matches, offset, {}, &TextRange::first);
        const bool isInside = next != moved.matches.begin() && offset < std::prev(next)->second;
        return moved.ends[(isInside ? std::prev(next)->first : offset) - moved.from];
    }

    // Keeps the text up to this offset.
    static void keep(Copy& copy, std::uint32_t to, Moved* moved) {
        if (moved)
            for (std::uint32_t old = moved->from + static_cast<std::uint32_t>(moved->ends.size()); old <= to;
                 ++old) {
                moved->ends.push_back(moved->from + copy.length() + (old - copy.at()));
                moved->starts.push_back(moved->ends.back());
            }
        copy.keep(to);
    }

    void replace(Copy& copy, const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match,
                 Moved* moved) {
        const auto& [from, to, isReplaceable] = matchIn(paragraph, seen, match);
        keep(copy, from.offset, moved);
        const std::uint32_t begin = moved ? moved->from : 0;
        if (moved)
            moved->matches.emplace_back(from.offset, to.offset);
        const Run look = lookFor(paragraph, seen, match);
        bool isAdded = false;
        for (std::size_t i = match.from; i < match.to; ++i) {
            const std::uint32_t offset = seen.offsets[i];
            keep(copy, offset, moved); // what was passed over stays
            copy.take(offset + 1, [this](const Run& run) { return revisions_.deleted(run); });
            const std::uint32_t before = copy.length();
            if (!isAdded && (i + 1 == match.to || seen.offsets[i + 1] != offset + 1)) {
                isAdded = true;
                copy.add(text_, look);
                behind_ = begin + copy.length();
            }
            if (moved) {
                moved->ends.push_back(begin + (offset + 1 == to.offset ? copy.length() : before));
                moved->starts.push_back(begin + copy.length());
            }
        }
    }

    // Of the first character. In a link only if that has all of them.
    Run lookFor(const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match) {
        Run result;
        result.props = runAt(paragraph, seen.offsets[match.from]).props;
        result.marks = revisions_.insertedMark();
        result.link = runAt(paragraph, seen.offsets[match.from]).link;
        auto run = std::ranges::upper_bound(paragraph.runs, seen.offsets[match.from], {}, &Run::end);
        for (std::size_t i = match.from; result.link && i < match.to; ++i) {
            while (run->end <= seen.offsets[i])
                ++run;
            if (run->link != result.link)
                result.link = nullptr;
        }
        return result;
    }

    Revisions revisions_;
    std::u16string text_;
    Draft draft_;
    std::uint32_t behind_ = 0;
    std::unordered_set<BlockId> places_;       // the paragraphs with an end of an anchor or the caret
    std::unordered_map<BlockId, Moved> moved_; // those of them in which something is replaced
};

} // namespace

Result<Transaction> replaceAll(const EditContext& context, const TextQuery& query, std::u16string_view text) {
    static constexpr std::size_t most = DocumentLimits().replacedText;
    const std::u16string added = typed(text);
    Replacer replacer(context, added);
    std::size_t count = 0;
    const auto isTooMuch = [&] { return !added.empty() && count > most / added.size(); };
    std::map<StoryId, std::map<BlockId, Ref<Paragraph>>> changed;
    eachMatch(context.document, query,
              [&](const Story& story, const Paragraph& paragraph, const SeenText& seen,
                  std::vector<SeenMatch> matches) {
                  std::erase_if(matches,
                                [&](const SeenMatch& each) { return !replacer.changes(seen, each); });
                  count += matches.size();
                  if (!matches.empty() && !isTooMuch())
                      changed[story.id].emplace(paragraph.id, replacer.replaced(paragraph, seen, matches));
              });
    if (isTooMuch())
        return Error{ErrorCode::LimitExceeded,
                     "new text of all replacements: at most " + std::to_string(most), "replace all"};
    if (count == 0)
        return Transaction{};
    // One step for each story, since each step looks for its paragraph.
    for (auto& [id, paragraphs] : changed) {
        Story story = *context.document.stories->find(id);
        if (std::optional<BlockList> blocks = withParagraphs(story.blocks, paragraphs))
            story.blocks = *std::move(blocks);
        replacer.draft().add(SetPart{SetStory{shared(std::move(story))}});
    }
    replacer.moveAnchors(context.document);
    replacer.draft().moveCaret(replacer.placeOf(context.selection.head));
    return replacer.draft().finish(UndoLabel::ReplaceAll);
}

Result<Transaction> replaceMatch(const EditContext& context, const TextQuery& query,
                                 std::u16string_view text) {
    const auto& [anchor, head] = context.selection;
    const auto [from, to] =
        std::pair(std::min(anchor.offset, head.offset), std::max(anchor.offset, head.offset));
    if (anchor.block != head.block || from == to)
        return Transaction{};
    Replacer replacer(context, typed(text));
    bool isDone = false;
    eachMatch(context.document, query,
              [&](const Story& /*story*/, const Paragraph& paragraph, const SeenText& seen,
                  const std::vector<SeenMatch>& matches) {
                  if (paragraph.id != head.block)
                      return;
                  for (const SeenMatch& match : matches) {
                      const TextMatch place = matchIn(paragraph, seen, match);
                      if (place.from.offset == from && place.to.offset == to &&
                          replacer.changes(seen, match)) {
                          replacer.replaceIn(paragraph, seen, match);
                          isDone = true;
                      }
                  }
              });
    if (!isDone)
        return Transaction{};
    replacer.moveAnchors(context.document);
    replacer.draft().moveCaret({head.block, replacer.behind()});
    return replacer.draft().finish(UndoLabel::Replace);
}

} // namespace de
