#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/find.h"
#include "core/commands/revisions.h"
#include "core/commands/text_search.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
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

// How the places in replaced text move. New text is behind the first text that it replaces.
struct Moved {
    std::uint32_t from = 0, to = 0;
    // Where each old offset is now, as the end of what is before it and as the start of what is behind it.
    std::vector<std::uint32_t> ends = {}, starts = {};
};

class Replacer {
public:
    Replacer(const EditContext& context, std::u16string text)
        : revisions_(context), text_(std::move(text)), draft_(context.document, context.selection.head) {
        for (const Anchor& anchor : context.document.anchors->anchors())
            for (const Position end : {anchor.start, anchor.end}) {
                places_[end.block].insert(end.offset);
                anchors_[end.block].insert(anchor.id);
            }
        places_[context.selection.head.block].insert(context.selection.head.offset);
    }

    Draft& draft() { return draft_; }
    // The end of the text that replaceIn() has put in last.
    std::uint32_t behind() const { return behind_; }
    bool hasPlaces(BlockId paragraph) const { return places_.contains(paragraph); }
    // Whether the match does not read like the new text already.
    bool changes(const SeenText& seen, const SeenMatch& match) const {
        return match.isReplaceable &&
               std::u16string_view(seen.text).substr(match.from, match.to - match.from) != text_;
    }

    // The paragraph with all of these replaced.
    Ref<Paragraph> replaced(const Paragraph& paragraph, const SeenText& seen,
                            const std::vector<SeenMatch>& matches) {
        Copy copy(paragraph, 0);
        for (const SeenMatch& match : matches)
            replace(copy, paragraph, seen, match);
        copy.keep(static_cast<std::uint32_t>(paragraph.text.size()));
        InlineSlice content = copy.finish();
        Paragraph result = paragraph;
        result.text = std::move(content.text);
        result.runs = std::move(content.runs);
        result.objects = std::move(content.objects);
        return shared(std::move(result));
    }

    // Replaces them step by step, from the last to the first, since places in the paragraph have to move
    // along. Matches with no place between them are one step.
    void replaceIn(const Paragraph& paragraph, const SeenText& seen, const std::vector<SeenMatch>& matches) {
        const std::set<std::uint32_t>& places = places_[paragraph.id];
        for (std::size_t end = matches.size(); end > 0;) {
            std::size_t first = end - 1;
            const std::uint32_t to = matchIn(paragraph, seen, matches[first]).to.offset;
            std::uint32_t from = matchIn(paragraph, seen, matches[first]).from.offset;
            const auto isFree = [&](std::uint32_t start) {
                const auto next = places.lower_bound(start);
                return next == places.end() || *next > to;
            };
            const bool hasPlace = !isFree(from);
            for (; !hasPlace && first > 0; --first) {
                const std::uint32_t before = matchIn(paragraph, seen, matches[first - 1]).from.offset;
                if (!isFree(before))
                    break;
                from = before;
            }
            Copy copy(paragraph, from);
            std::optional<Moved> moved;
            if (hasPlace)
                moved = Moved{from, to};
            for (std::size_t i = first; i < end; ++i)
                replace(copy, paragraph, seen, matches[i], moved ? &*moved : nullptr);
            const Ref<AnchorTable> before = draft_.document().anchors;
            draft_.add(ReplaceText{paragraph.id, from, to, copy.finish()});
            if (moved)
                moveAnchors(paragraph.id, *moved, *before);
            end = first;
        }
    }

private:
    void replace(Copy& copy, const Paragraph& paragraph, const SeenText& seen, const SeenMatch& match,
                 Moved* moved = nullptr) {
        const auto& [from, to, isReplaceable] = matchIn(paragraph, seen, match);
        copy.keep(from.offset);
        const std::uint32_t begin = moved ? moved->from : 0;
        const auto note = [&](std::uint32_t before, std::uint32_t after) {
            if (moved) {
                moved->ends.push_back(begin + before);
                moved->starts.push_back(begin + after);
            }
        };
        const Run look = lookFor(paragraph, seen, match);
        note(copy.length(), copy.length());
        bool isAdded = false;
        for (std::size_t i = match.from; i < match.to; ++i) {
            const std::uint32_t offset = seen.offsets[i];
            // What was passed over stays.
            const std::uint32_t last = i > match.from ? seen.offsets[i - 1] + 1 : offset;
            for (std::uint32_t kept = last; kept < offset; ++kept) {
                copy.keep(kept + 1);
                note(copy.length(), copy.length());
            }
            copy.take(offset + 1, [this](const Run& run) { return revisions_.deleted(run); });
            const std::uint32_t before = copy.length();
            if (!isAdded && (i + 1 == match.to || seen.offsets[i + 1] != offset + 1)) {
                isAdded = true;
                copy.add(text_, look);
                behind_ = begin + copy.length();
            }
            note(offset + 1 == to.offset ? copy.length() : before, copy.length());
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

    // Puts the ends of anchors that were in the replaced text where they belong, and brings back an anchor
    // that the step took out although something is left of it, or new text is in its place. `before` is from
    // just before the step.
    void moveAnchors(BlockId paragraph, const Moved& moved, const AnchorTable& before) {
        for (const AnchorId id : anchors_[paragraph]) {
            const std::optional<AnchorRecord> old = before.find(id);
            const std::optional<AnchorRecord> now = draft_.document().anchors->find(id);
            const auto isInside = [&](Position at) {
                return at.block == paragraph && moved.from <= at.offset && at.offset <= moved.to;
            };
            if (!old || (!isInside(old->anchor.start) && !isInside(old->anchor.end)))
                continue;
            AnchorRecord wanted = now ? *now : *old;
            const bool isEmpty = old->anchor.start == old->anchor.end;
            if (isInside(old->anchor.start)) {
                const std::uint32_t offset = old->anchor.start.offset - moved.from;
                wanted.anchor.start = {paragraph, (isEmpty ? moved.ends : moved.starts)[offset]};
            }
            if (isInside(old->anchor.end))
                wanted.anchor.end = {paragraph, moved.ends[old->anchor.end.offset - moved.from]};
            const bool isNothingLeft = !isEmpty && wanted.anchor.start.block == wanted.anchor.end.block &&
                                       wanted.anchor.start.offset >= wanted.anchor.end.offset;
            if (!isNothingLeft && !(now && now->anchor == wanted.anchor))
                draft_.add(SetAnchor{id, wanted});
        }
    }

    Revisions revisions_;
    std::u16string text_;
    Draft draft_;
    std::uint32_t behind_ = 0;
    std::unordered_map<BlockId, std::set<std::uint32_t>> places_; // the ends of anchors, and the caret
    std::unordered_map<BlockId, std::set<AnchorId>> anchors_;     // with an end there
};

// A paragraph in which matches are replaced step by step.
struct Waiting {
    const Paragraph* paragraph = nullptr; // of the context's document
    SeenText seen;
    std::vector<SeenMatch> matches;
};

} // namespace

Result<Transaction> replaceAll(const EditContext& context, const TextQuery& query, std::u16string_view text) {
    static constexpr std::size_t most = DocumentLimits().replacedText;
    const std::u16string added = typed(text);
    Replacer replacer(context, added);
    std::size_t count = 0;
    const auto isTooMuch = [&] { return !added.empty() && count > most / added.size(); };
    std::map<StoryId, std::map<BlockId, Ref<Paragraph>>> changed;
    std::vector<Waiting> waiting;
    eachMatch(context.document, query,
              [&](const Story& story, const Paragraph& paragraph, const SeenText& seen,
                  std::vector<SeenMatch> matches) {
                  std::erase_if(matches,
                                [&](const SeenMatch& each) { return !replacer.changes(seen, each); });
                  count += matches.size();
                  if (matches.empty() || isTooMuch())
                      return;
                  if (replacer.hasPlaces(paragraph.id))
                      waiting.push_back({&paragraph, seen, std::move(matches)});
                  else
                      changed[story.id].emplace(paragraph.id, replacer.replaced(paragraph, seen, matches));
              });
    if (isTooMuch())
        return Error{ErrorCode::LimitExceeded,
                     "new text of all replacements: at most " + std::to_string(most), "replace all"};
    if (count == 0)
        return Transaction{};
    // One step for each story, since each step looks for its paragraph. No place is in these.
    for (auto& [id, paragraphs] : changed) {
        Story story = *context.document.stories->find(id);
        if (std::optional<BlockList> blocks = withParagraphs(story.blocks, paragraphs))
            story.blocks = *std::move(blocks);
        replacer.draft().add(SetPart{SetStory{shared(std::move(story))}});
    }
    for (const Waiting& each : waiting)
        replacer.replaceIn(*each.paragraph, each.seen, each.matches);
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
                          replacer.replaceIn(paragraph, seen, {match});
                          isDone = true;
                      }
                  }
              });
    if (!isDone)
        return Transaction{};
    replacer.draft().moveCaret({head.block, replacer.behind()});
    return replacer.draft().finish(UndoLabel::Replace);
}

} // namespace de
