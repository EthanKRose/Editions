#include "core/commands/draft.h"
#include "core/commands/resolve_revisions.h"
#include "core/commands/sections.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/text/graphemes.h"
#include "property/generator.h"
#include "property/marked_blocks.h"
#include "property/start_document.h"
#include "support/build.h"
#include "support/notation.h"
#include "support/revision_model.h"
#include "support/tracked_edits.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// The laws of accepting and rejecting (SPEC 6.5) on the random edits of generator.h.

// A namespace of its own, so that no name in a header hides one from here.
namespace de::test::property::laws {

namespace {

constexpr std::uint32_t firstSeed = 20261222;
constexpr std::uint32_t parts = 8;

using Commands = std::vector<EditCommand>;
using StartFor = std::function<Document(std::uint32_t seed)>;
using CommandsFor = std::function<Commands(const Document& start)>;

Document withRevisions(std::uint32_t seed) { return startDocument(seed, true); }
Document withoutRevisions(std::uint32_t seed) { return startDocument(seed, false); }

Document withSharedHeaders(std::uint32_t seed) {
    Editor editor(startDocumentWithSections(seed));
    const Transaction accepting = resolveRevisions(editor.context(), {}, Resolution::Accept);
    if (!accepting.steps.empty() && !editor.run(accepting))
        throw std::logic_error("withSharedHeaders: the changes cannot be accepted");
    return editor.document();
}

// Runs the sequences of one part; each has its own commands. Returns how often each command did anything.
std::map<std::string, std::size_t> runSequences(std::uint32_t part, const StartFor& startFor, bool isTracking,
                                                std::size_t length, const CommandsFor& commandsFor) {
    std::map<std::string, std::size_t> effects;
    const SeedRange seeds = chosenSeeds({firstSeed, firstSeed + DE_PROPERTY_SEQUENCES - 1});
    for (std::uint64_t next = std::uint64_t{seeds.first} + part; next <= seeds.second; next += parts) {
        const auto seed = static_cast<std::uint32_t>(next);
        INFO("seed " << seed); // also printed when an assertion or a sanitizer stops the program
        const Document start = startFor(seed);
        RandomEdits edits(seed, commandsFor(start));
        Editor editor(start, edits.clock(), edits.wallClock());
        editor.setTracking(isTracking);
        editor.setAuthor(u"Ann");
        if (const std::optional<Failure> failure = edits.run(editor, length)) {
            std::cerr << failure->report; // Catch2 would break the lines
            FAIL("seed " << seed << " failed, see above");
        }
        for (const auto& [command, counts] : edits.coverage())
            if (const auto found = counts.find("effects"); found != counts.end())
                effects[command] += found->second;
    }
    return effects;
}

Commands editsWithout(const std::vector<std::string_view>& names) {
    Commands result = editCommands();
    std::erase_if(result, [&names](const EditCommand& command) {
        return std::ranges::find(names, command.name) != names.end();
    });
    return result;
}

// --- Comparing

// All that revision_model::comparable() leaves out of a table, in reading order.
std::vector<std::optional<TableWidth>> widthsIn(const Document& document) {
    std::vector<std::optional<TableWidth>> result;
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&result]([[maybe_unused]] const auto& node) {
            using Node = std::remove_cvref_t<decltype(*node)>;
            if constexpr (std::is_same_v<Node, Table>) {
                result.push_back(node->props->width);
                for (const Emu width : node->grid)
                    result.push_back(TableWidth{WidthKind::Length, width});
            } else if constexpr (std::is_same_v<Node, Row>) {
                result.push_back(node->props->widthBefore);
                result.push_back(node->props->widthAfter);
            } else if constexpr (std::is_same_v<Node, Cell>) {
                result.push_back(node->props->width);
            }
        });
    return result;
}

// Whether the anchor covers nothing but ends of paragraphs.
bool coversNoText(const Document& document, const Anchor& anchor) {
    const auto& [start, end] = std::pair(anchor.start, anchor.end);
    const Ref<Paragraph> first = findParagraph(document, start.block);
    if (start.block == end.block || end.offset != 0 || !first || start.offset != first->text.size())
        return false;
    for (const StoryText& text : storyTexts(document)) {
        auto at = std::ranges::find(text.paragraphs, start.block, &Paragraph::id);
        if (at == text.paragraphs.end())
            continue;
        for (++at; at != text.paragraphs.end() && (*at)->id != end.block; ++at)
            if (!(*at)->text.empty())
                return false;
        return at != text.paragraphs.end();
    }
    return false;
}

// What of the anchors is compared.
enum class Anchors : std::uint8_t {
    All,
    // Not what rejecting leaves by rule: comments, which are not tracked, and collapsed anchors in the place
    // of rejected text. An opaque range that came with it collapses, and others that were so already stay,
    // since they have no range to lose (SPEC 6.1). Or one is around the end of an old paragraph, where the
    // end of a rejected one was that cannot be joined.
    ButLeftovers,
    WhichOnes, // not where they are (SPEC 6.5)
};

// Which anchors there are, each at the start of the body.
Ref<AnchorTable> withoutRanges(const Document& document) {
    const BlockId first = storyTexts(document).front().paragraphs.front()->id;
    std::vector<AnchorRecord> records;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        records.push_back(document.anchors->at(i));
        records.back().anchor.start = records.back().anchor.end = {first, 0};
    }
    return ref(AnchorTable(std::move(records)));
}

// Without what is not tracked: stories with their anchors, styles, lists and comments that `like` does not
// have.
Document withoutAdditions(const Document& document, const Document& like, Anchors compared) {
    Document result = document;
    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& story : document.stories->all())
        if (like.stories->find(story->id))
            stories.push_back(story);
    result.stories = ref(StoryMap(std::move(stories)));
    std::vector<AnchorRecord> anchors;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        const AnchorRecord record = document.anchors->at(i);
        const auto& [id, kind, start, end] = record.anchor;
        const bool isLeftover =
            compared == Anchors::ButLeftovers && !like.anchors->find(id) &&
            (kind == AnchorKind::CommentRange || start == end || coversNoText(document, record.anchor));
        if (!isLeftover && findNode(result, start.block))
            anchors.push_back(record);
    }
    result.anchors = ref(AnchorTable(std::move(anchors)));
    if (compared == Anchors::WhichOnes)
        result.anchors = withoutRanges(result);
    result.styles = like.styles;
    result.numbering = like.numbering;
    result.comments = like.comments;
    return result;
}

// Whether both have the same of what withoutAdditions() leaves out, but for anchors.
bool haveSameAdditions(const Document& a, const Document& b) {
    return *a.styles == *b.styles && *a.numbering == *b.numbering && *a.comments == *b.comments &&
           std::ranges::equal(a.stories->all(), b.stories->all(), {}, &Story::id, &Story::id);
}

// Widths that were scaled to make room and back are rounded, but not by more than this for each column.
constexpr Emu nearly = 100;

bool isNear(const std::optional<TableWidth>& one, const std::optional<TableWidth>& other) {
    if (!one || !other || one->kind != WidthKind::Length || other->kind != WidthKind::Length)
        return one == other;
    return one->value - other->value <= nearly && other->value - one->value <= nearly;
}

// What is different, or nothing if nothing is but what may be: what withoutAdditions() leaves out, which
// haveSameAdditions() compares for the accept law, the anchors that `compared` names, and a little rounding
// of widths. The comparison decides, never the printed form. `like`: the document that has no additions.
std::string difference(const Document& is, const Document& wanted, const Document& like, Anchors compared) {
    Document a = withoutAdditions(is, like, compared);
    Document b = withoutAdditions(wanted, like, compared);
    if (equalIgnoringBlockIds(a, b))
        return {};
    const bool areNear = std::ranges::equal(widthsIn(a), widthsIn(b), isNear);
    if (areNear) {
        const Ref<AnchorTable> anchorsA = a.anchors;
        const Ref<AnchorTable> anchorsB = b.anchors;
        a = revision_model::comparable(a, like);
        b = revision_model::comparable(b, like);
        a.anchors = anchorsA;
        b.anchors = anchorsB;
        if (equalIgnoringBlockIds(a, b))
            return {};
    }
    std::string result = areNear ? "" : " also in the widths,";
    std::istringstream left(printDocument(a, {}));
    std::istringstream right(printDocument(b, {}));
    std::string lines;
    for (std::string one, other; left || right; one.clear(), other.clear())
        if (std::getline(left, one), std::getline(right, other); one != other)
            lines.append("\nis        ").append(one).append("\nshould be ").append(other);
    return result + (lines.empty() ? " in something that the printed form does not show" : lines);
}

// --- The laws

// Rejects everything, compares with the document that the edits began with, and takes that back.
void rejectAll(Session& session, const Document& start) {
    const Document marked = session.editor.document();
    const Transaction transaction = resolveRevisions(session.editor.context(), {}, Resolution::Reject);
    session.run(transaction);
    if (const std::string wrong = difference(session.editor.document(), start, start, Anchors::ButLeftovers);
        !wrong.empty())
        session.fail("rejecting all does not give the document from before:" + wrong);
    if (transaction.steps.empty())
        return;
    session.undo();
    if (session.editor.document() != marked)
        session.fail("undoing the rejection does not give the marked document back");
    session.redo();
    session.undo();
}

struct Edited {
    Document document;
    Selection at; // where the first change was
};

// Whether a paste is one line, by the rule of pasteSlice(): a selection inside one paragraph is in an inline
// content control also if it is all that is in it; of a longer one, the caret decides when it is gone.
bool pastesInLine(const Editor& editor) {
    const auto& [anchor, head] = editor.selection();
    if (anchor.block == head.block) {
        const std::optional<Range> range = rangeBetween(editor.document(), anchor, head);
        return range && isInControl(editor.document(), head.block, range->from.offset, range->to.offset);
    }
    Editor copy(editor.document());
    if (!copy.setSelection(editor.selection()) ||
        !copy.run(deleteSelection(copy.context(), DeleteUnit::GraphemeAfter)))
        return false;
    const Position caret = copy.selection().head;
    return isInControl(copy.document(), caret.block, caret.offset, caret.offset);
}

// The document with each bookmark's name used once more, outside the story with the selection. Text that a
// tracked paste replaces keeps its bookmarks until that is accepted, so what is pasted gets new names, or is
// dropped if it is not hidden (SPEC 5.5), while an untracked paste can use the old names again. With this
// neither can.
Document withNamesTaken(const Document& document, const Selection& selection) {
    std::vector<AnchorRecord> records;
    std::uint64_t last = 0;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        records.push_back(document.anchors->at(i));
        last = std::max(last, records.back().anchor.id.value);
    }
    BlockId elsewhere;
    for (const StoryText& text : storyTexts(document))
        if (!text.paragraphs.empty() &&
            std::ranges::find(text.paragraphs, selection.head.block, &Paragraph::id) == text.paragraphs.end())
            elsewhere = text.paragraphs.front()->id;
    for (std::size_t i = 0; i < document.anchors->size(); ++i)
        if (const Ref<AnchorPayload>& payload = document.anchors->payload(i); !payload->name.empty())
            records.push_back({{{++last}, AnchorKind::Bookmark, {elsewhere, 0}, {elsewhere, 0}}, payload});
    Document result = document;
    result.anchors = ref(AnchorTable(std::move(records)));
    return result;
}

// Whether a paste of it over a table fills the cells there one by one.
bool isTableOnly(const Slice& slice) {
    const Ref<Story> body = slice.isEmpty() ? nullptr : slice.content.stories->body();
    return body && body->blocks.size() == 1 && std::holds_alternative<Ref<Table>>(body->blocks.at(0));
}

// Whether a command replaces text by a paste: a selection, or with only a caret what is in the cells that are
// filled from there on (SPEC 5.5).
bool pastesOver(const std::string& name, const Session& session) {
    const Selection& selection = session.editor.selection();
    const Slice& slice = name == "paste" ? session.copied : session.copiedElsewhere;
    return name.starts_with("paste") &&
           (selection.anchor != selection.head ||
            (isTableOnly(slice) && touchedArea(session.editor.document(), selection)));
}

// As tracked_edits::unwrapped(). But what stands beside a table makes a paste one of blocks, also if it is
// left out then (SPEC 5.5). So where only a table is left, a block stays behind it.
Slice unwrappedAsCopied(Slice slice, bool inLine) {
    const bool hasMore = !isTableOnly(slice);
    slice = tracked_edits::unwrapped(std::move(slice), inLine);
    if (!hasMore || !isTableOnly(slice))
        return slice;
    Story body = *slice.content.stories->body();
    OpaqueBlock beside;
    beside.id = {1'000'000'000};
    body.blocks = BlockList(std::vector<Block>{body.blocks.at(0), ref(std::move(beside))});
    slice.content = withStory(std::move(slice.content), std::move(body));
    return slice;
}

// Takes away the block that unwrappedAsCopied() has put behind a table, if the paste has kept it.
Transaction withoutBeside(const Document& now, const Document& before, BlockId caret) {
    Transaction result;
    const std::optional<BlockPath> place = findNode(now, caret);
    if (!place)
        return result;
    walk(place->story->blocks, [&](BlockId id, const Paragraph* /*paragraph*/) {
        const std::optional<BlockPath> path = findNode(now, id);
        if (path && std::holds_alternative<Ref<OpaqueBlock>>(path->levels.front().node) &&
            !findNode(before, id))
            result.steps.emplace_back(
                ReplaceChildren{parentOf(*path), path->levels.front().index, 1, std::vector<Block>{}});
    });
    return result;
}

// Runs a command on a new editor with this document, and accepts it if it is tracked. Null if something is
// wrong.
std::optional<Edited> editedBy(const EditCommand& command, Session& session, const Choices& choices,
                               bool isTracking) {
    Session::Time now;
    const Selection& selection = session.editor.selection();
    const Document& before = session.editor.document();
    Editor editor(
        pastesOver(command.name, session) ? withNamesTaken(before, selection) : before,
        [&now] { return now; }, [&now] { return wallTime(now); });
    editor.setTracking(isTracking);
    editor.setAuthor(u"Ann");
    if (!editor.setSelection(session.editor.selection()))
        return {};
    Transaction look;
    look.typingProps = session.editor.context().typingProps;
    if (!editor.run(look))
        return {};
    Session own(editor, session.other, now);
    // Tracked, a paste leaves out what cannot be marked (SPEC 6.4).
    own.copied = session.copied;
    own.copiedElsewhere = session.copiedElsewhere;
    if (!isTracking) {
        const bool inLine = pastesInLine(session.editor);
        own.copied = unwrappedAsCopied(std::move(own.copied), inLine);
        own.copiedElsewhere = unwrappedAsCopied(std::move(own.copiedElsewhere), inLine);
    }
    command.act(own, Choices(choices));
    if (own.problem())
        session.fail((isTracking ? "tracked: " : "untracked: ") + *own.problem());
    else if (isTracking)
        own.run(resolveRevisions(editor.context(), {}, Resolution::Accept));
    else if (command.name.starts_with("paste"))
        own.run(withoutBeside(editor.document(), before, editor.selection().head.block));
    const Document result = editor.document();
    own.unwind();
    if (own.problem()) {
        session.fail("accepting all: " + *own.problem());
        return {};
    }
    while (editor.undo()) {
    }
    return Edited{result, editor.selection()};
}

// Whether tracking can say what the edit did (SPEC 6.4).
bool isTrackable(const std::string& name, const Document& before, const Edited& after) {
    if (tracked_edits::loseUntrackable(before, after.document))
        return false;
    if (name != "delete columns")
        return true;
    const std::optional<TableArea> area = touchedArea(before, after.at);
    return !area || tracked_edits::haveCells(*area);
}

// The document with the anchors that `before` does not have numbered in their order: a tracked edit may use
// up other IDs.
Document withNewIds(const Document& document, const Document& before) {
    std::uint64_t last = 1'000'000'000;
    std::vector<AnchorRecord> records;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        records.push_back(document.anchors->at(i));
        if (!before.anchors->find(records.back().anchor.id))
            records.back().anchor.id = {++last};
    }
    Document result = document;
    result.anchors = ref(AnchorTable(std::move(records)));
    return result;
}

// Whether the anchor has a field marker in it.
bool coversMarker(const Document& document, const Anchor& anchor) {
    bool isInside = false;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs) {
            const std::uint32_t from = paragraph->id == anchor.start.block ? anchor.start.offset : 0;
            const auto length = static_cast<std::uint32_t>(paragraph->text.size());
            const std::uint32_t to = paragraph->id == anchor.end.block ? anchor.end.offset : length;
            isInside = isInside || paragraph->id == anchor.start.block;
            for (std::uint32_t at = from; isInside && at < to; ++at)
                if (markerAt(*paragraph, at) != MarkerRole::None)
                    return true;
            isInside = isInside && paragraph->id != anchor.end.block;
        }
    return false;
}

// Without the old anchors that only one result of a replacement has, by rule. Tracked, the new text comes
// behind the deleted text, or before the paragraph that the selection ends at the start of. So another anchor
// may be left around nothing else than the new text, and is kept, while the untracked one is lost with the
// text (SPEC 6.1). A content control around just the replaced text is the other way round, and so is an
// anchor of which only a paragraph end is left: its start does not go to the paragraph before the deleted one
// if the new text is between them. The same goes for one with a field marker in it: the markers of a field go
// together, so more may go than was selected.
Document withoutOldOnes(const Document& document, const Document& other, const Document& before,
                        bool isTracked) {
    std::vector<AnchorRecord> records;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        const AnchorRecord record = document.anchors->at(i);
        const auto& [id, kind, start, end] = record.anchor;
        const std::optional<AnchorRecord> old = before.anchors->find(id);
        const bool isExempt = old && !other.anchors->find(id) && start != end &&
                              (isTracked || kind == AnchorKind::InlineWrapper ||
                               coversNoText(document, record.anchor) || coversMarker(before, old->anchor));
        if (!isExempt)
            records.push_back(record);
    }
    Document result = document;
    result.anchors = ref(AnchorTable(std::move(records)));
    return result;
}

// Before each command does its work without tracking, it does it on two copies.
EditCommand compared(const EditCommand& edit) {
    EditCommand result = edit;
    result.act = [held = ref(edit)](Session& session, const Choices& choices) {
        const EditCommand& command = *held;
        static constexpr std::array<std::string_view, 12> replacements{
            "type",           "type keys",       "input method",
            "enter",          "paste",           "paste from another document",
            "insert a table", "insert a field",  "page break",
            "section break",  "insert an image", "column break"};
        const Document before = session.editor.document();
        const std::optional<Edited> plain = editedBy(command, session, choices, false);
        const std::optional<Edited> tracked = editedBy(command, session, choices, true);
        command.act(session, choices);
        if (session.problem() || !plain || !tracked || !isTrackable(command.name, before, *plain))
            return;
        const bool isReplacement = std::ranges::find(replacements, command.name) != replacements.end() &&
                                   (plain->at.anchor != plain->at.head || command.name == "input method");
        Document is = tracked->document;
        Document wanted = plain->document;
        if (isReplacement) {
            is = withoutOldOnes(tracked->document, plain->document, before, true);
            wanted = withoutOldOnes(plain->document, tracked->document, before, false);
        }
        const std::string wrong =
            difference(withNewIds(is, before), withNewIds(wanted, before), plain->document,
                       isReplacement ? Anchors::WhichOnes : Anchors::All);
        if (!wrong.empty())
            session.fail("the accepted edit is not the untracked one:" + wrong);
        else if (!haveSameAdditions(tracked->document, plain->document))
            session.fail("the accepted edit has other styles, lists, comments or stories");
    };
    return result;
}

// For what is not tracked (SPEC 6.4), so that rejecting cannot take it back: with tracking on the command
// does the very same as without, and leaves no more to reject. It works on copies only.
EditCommand untracked(const EditCommand& edit) {
    EditCommand result = edit;
    result.act = [act = edit.act](Session& session, const Choices& choices) {
        const auto resultOf = [&](bool isTracking) {
            Session::Time now;
            const auto clock = [&now] { return now; };
            Editor editor(session.editor.document(), clock, [&now] { return wallTime(now); });
            editor.setTracking(isTracking);
            editor.setAuthor(u"Ann");
            Session own(editor, session.other, now);
            own.select(session.editor.selection());
            act(own, Choices(choices));
            if (own.problem())
                session.fail(*own.problem());
            return editor.document();
        };
        const Document plain = resultOf(false);
        if (plain != session.editor.document())
            session.noteEffect();
        if (resultOf(true) != plain)
            session.fail("tracking changes what an untracked command does");
    };
    return result;
}

// --- Headers

using ShownHeaders = std::array<std::optional<StoryId>, 6>;

// A section with a page width that no other one has, by which it can be found again after an edit.
struct TaggedSection {
    Emu tag = 0;
    ShownHeaders shown;
};
std::vector<TaggedSection> taggedSections(const Document& document) {
    static constexpr std::array pages{PagePart::Default, PagePart::First, PagePart::Even};
    std::vector<TaggedSection> result;
    for (const SectionEnd& section : sectionsOf(document)) {
        TaggedSection& now = result.emplace_back();
        now.tag = section.props->pageWidth.value_or(0);
        for (std::size_t i = 0; i < now.shown.size(); ++i)
            now.shown.at(i) = headerFooterOf(document, result.size() - 1,
                                             i < 3 ? StoryKind::Header : StoryKind::Footer, pages.at(i % 3));
    }
    return result;
}
std::string listed(const std::vector<TaggedSection>& sections) {
    std::string result;
    for (const auto& [tag, shown] : sections) {
        result += " " + std::to_string(tag % 1'000'000'000) + ":";
        for (const std::optional<StoryId>& each : shown)
            result += each ? " " + std::to_string(each->value) : " -";
        result += ';';
    }
    return result;
}
Document withTags(Document document) {
    Emu tag = 1'000'000'000;
    for (const SectionEnd& section : sectionsOf(document)) {
        SectionProps props = *section.props;
        props.pageWidth = ++tag;
        if (section.paragraph == BlockId{})
            document.finalSection = ref(std::move(props));
        else
            document = withBody(document,
                                withParagraph(body(document), section.paragraph, [&](Paragraph& paragraph) {
                                    paragraph.mark.sectionBreak = ref(props);
                                }));
    }
    return document;
}

// The paragraphs of the body with the numbers of their sections.
std::map<BlockId, std::pair<const Paragraph*, std::size_t>> sectionNumbers(const Document& document) {
    std::map<BlockId, std::pair<const Paragraph*, std::size_t>> result;
    std::size_t number = 0;
    walk(document.stories->body()->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        result.emplace(id, std::pair(paragraph, number));
        number += paragraph->mark.sectionBreak ? 1U : 0U;
    });
    return result;
}

// Whether text that an edit did not touch shows other headers than before, and what about it. If the break at
// the end of its section went, it shows what the section did that it now belongs to (SPEC 6.4).
std::string movedHeaders(const Document& before, const Document& after) {
    const std::vector<TaggedSection> old = taggedSections(before);
    const std::vector<TaggedSection> now = taggedSections(after);
    const auto oldParagraphs = sectionNumbers(before);
    for (const auto& [id, place] : sectionNumbers(after)) {
        const auto found = oldParagraphs.find(id);
        if (found == oldParagraphs.end() || found->second.first->text.empty() ||
            found->second.first->text != place.first->text)
            continue;
        const TaggedSection* wanted = &old.at(found->second.second);
        if (std::ranges::find(now, wanted->tag, &TaggedSection::tag) == now.end())
            for (std::size_t i = place.second; i < now.size(); ++i) { // a new one can be in between
                const auto stays = std::ranges::find(old, now[i].tag, &TaggedSection::tag);
                if (stays != old.end()) {
                    wanted = &*stays;
                    break;
                }
            }
        if (now.at(place.second).shown != wanted->shown)
            return "paragraph " + std::to_string(id.value) + " in section " + std::to_string(place.second) +
                   "\nbefore" + listed(old) + "\nafter " + listed(now);
    }
    return {};
}

// Before the command does its work, it does it without tracking on a copy.
EditCommand leavingHeaders(const EditCommand& edit) {
    EditCommand result = edit;
    result.act = [act = edit.act](Session& session, const Choices& choices) {
        Session::Time now;
        const Document before = withTags(session.editor.document());
        Editor editor(before, [&now] { return now; }, [&now] { return wallTime(now); });
        editor.setAuthor(u"Ann");
        Session own(editor, session.other, now);
        own.copied = session.copied;
        own.copiedElsewhere = session.copiedElsewhere;
        own.select(session.editor.selection());
        act(own, Choices(choices));
        const std::string moved = movedHeaders(before, editor.document());
        act(session, choices);
        if (!moved.empty())
            session.fail("the headers changed for " + moved);
    };
    return result;
}

// --- Anchors

// The innermost cell of each paragraph that is in one.
std::map<BlockId, BlockId> cellsIn(const Document& document) {
    std::map<BlockId, BlockId> result;
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<std::remove_cvref_t<decltype(*node)>, Cell>)
                walk(node->children, [&](BlockId id, const Paragraph* paragraph) {
                    if (paragraph)
                        result[id] = node->id; // the inner cells come later
                });
        });
    return result;
}

// Which old anchor has fewer ends than before in a cell, content control or contents list that is still
// there. Which end it is does not count: ends that a step reverses are swapped (SPEC 6.1). An anchor goes
// with the text that moves to the next row when the first row of a merged cell goes (5.5).
std::string strayed(const Document& before, const Document& after) {
    const auto around = [](const Document& document, const Anchor& anchor) {
        std::multiset<BlockId> result; // each once for each end in it
        for (const Position end : {anchor.start, anchor.end}) {
            const std::optional<BlockPath> path = findNode(document, end.block);
            for (std::size_t i = 0; path && i < path->levels.size(); ++i)
                std::visit(
                    [&result](const auto& node) {
                        if constexpr (holdsBlocks<std::remove_cvref_t<decltype(*node)>>)
                            result.insert(node->id);
                    },
                    path->levels[i].node);
        }
        return result;
    };
    const auto cells = cellsIn(before), cellsNow = cellsIn(after);
    const auto isMoved = [&](BlockId paragraph) {
        const auto now = cellsNow.find(paragraph);
        return now != cellsNow.end() &&
               now->second != (cells.contains(paragraph) ? cells.at(paragraph) : BlockId{});
    };
    for (const Anchor& old : before.anchors->anchors()) {
        const std::optional<AnchorRecord> now = after.anchors->find(old.id);
        if (!now || now->anchor == old || isMoved(old.start.block) || isMoved(old.end.block))
            continue;
        const std::multiset<BlockId> was = around(before, old), is = around(after, now->anchor);
        for (const BlockId id : was)
            if (is.count(id) < was.count(id) && findNode(after, id))
                return "anchor " + std::to_string(old.id.value) + " left block " + std::to_string(id.value);
    }
    return {};
}

EditCommand keepingAnchors(const EditCommand& edit) {
    EditCommand result = edit;
    result.act = [act = edit.act](Session& session, const Choices& choices) {
        const Document before = session.editor.document();
        act(session, choices);
        if (const std::string wrong = strayed(before, session.editor.document()); !wrong.empty())
            session.fail(wrong);
    };
    return result;
}

// --- Resolving in parts

// Calls visit(author, kind, node) for every tracked change; the section at the end has no node.
template <class Visit> void eachRevision(const Document& document, const Visit& visit) {
    BlockId id;
    const auto record = [&](const auto& change) {
        if (change)
            visit(change->info->author, RevisionKind::Formatting, id);
    };
    const auto marks = [&](const Ref<RevisionMarks>& held) {
        if (held && held->inserted)
            visit(held->inserted->info->author, RevisionKind::Insertion, id);
        if (held && held->deleted)
            visit(held->deleted->info->author, RevisionKind::Deletion, id);
        if (held)
            record(held->formatted);
    };
    record(document.finalSection->propsChange);
    for (const Ref<Story>& story : document.stories->all())
        eachNode(story->blocks, [&](const auto& node) {
            using Node = std::remove_cvref_t<decltype(*node)>;
            id = node->id;
            if constexpr (requires { node->propsChange; })
                record(node->propsChange);
            if constexpr (std::is_same_v<Node, Paragraph>) {
                marks(node->mark.marks);
                if (node->mark.sectionBreak)
                    record(node->mark.sectionBreak->propsChange);
                for (const Run& run : node->runs)
                    marks(run.marks);
                for (const InlineObject& object : node->objects)
                    if (const auto* field = std::get_if<Ref<Field>>(&object))
                        for (const Run& run : (*field)->cached.runs)
                            marks(run.marks);
            } else if constexpr (std::is_same_v<Node, Row> || std::is_same_v<Node, Cell>) {
                marks(node->marks);
            }
        });
}

// The text of the document that a filter leaves alone, by a plain reading of SPEC 6.5: all but what has a
// mark that it means, or is in a row or cell that has one, or belongs to a move or a field with markers,
// which may go with their other parts.
class LeftAlone {
public:
    LeftAlone(const Document& document, const RevisionFilter& filter, Resolution resolution)
        : filter_(filter), isAccept_(resolution == Resolution::Accept) {
        std::map<BlockId, std::size_t> order;
        for (const StoryText& text : storyTexts(document))
            for (const Paragraph* paragraph : text.paragraphs)
                order.emplace(paragraph->id, order.size());
        if (filter.range) {
            const auto placeOf = [&](Position at, bool isEnd) {
                const std::u16string& text = findParagraph(document, at.block)->text;
                const std::size_t start = clusterStart(text, at.offset);
                return Place(order.at(at.block),
                             isEnd && start != at.offset ? nextGrapheme(text, at.offset) : start);
            };
            const auto& [a, b] = *filter.range;
            const bool isForwards = placeOf(a, false) < placeOf(b, false);
            from_ = placeOf(isForwards ? a : b, false);
            to_ = placeOf(isForwards ? b : a, true);
            wholeTo_ = placeOf(isForwards ? b : a, false);
        }
        order_ = std::move(order);
        for (const Ref<Story>& story : document.stories->all())
            add(story->blocks, false);
    }
    const std::u16string& text() const { return text_; }
    // The nodes that are in the range with all that they have, so nothing in them stays marked: covered rows
    // and cells with everything in them, and other paragraphs whose end cannot join them with more text.
    const std::set<BlockId>& whole() const { return whole_; }

private:
    using Place = std::pair<std::size_t, std::size_t>; // of a paragraph in the document, and in its text

    bool isInRange(const Paragraph& paragraph, std::size_t offset) const {
        const Place place(order_.at(paragraph.id), offset);
        return !filter_.range || (from_ <= place && place < to_);
    }
    // Whether it means all text in the blocks: at least one paragraph, from its start on.
    bool isAllInRange(const BlockList& blocks) const { return isAllBefore(blocks, to_); }
    bool isAllBefore(const BlockList& blocks, const Place& to) const {
        bool result = true;
        eachNode(blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Paragraph>&>) {
                const std::size_t place = order_.at(node->id);
                result = result && (!filter_.range ||
                                    (from_ <= Place(place, 0) && Place(place, node->text.size()) <= to));
            }
        });
        return result;
    }
    bool isMeant(const Ref<RevisionMarks>& marks) const {
        const auto kind = isAccept_ ? RevisionKind::Deletion : RevisionKind::Insertion;
        const auto& mark = !marks ? std::nullopt : isAccept_ ? marks->deleted : marks->inserted;
        return mark && filter_.kind.value_or(kind) == kind &&
               (!filter_.author || *filter_.author == mark->info->author);
    }
    static bool isMoved(const Ref<RevisionMarks>& marks) {
        return marks &&
               ((marks->deleted && marks->deleted->move) || (marks->inserted && marks->inserted->move));
    }

    void add(const BlockList& blocks, bool isGoing) {
        for (std::size_t i = 0; i < blocks.size(); ++i)
            std::visit([&](const auto& node) { add(*node, isGoing); }, blocks.at(i));
    }
    void addWhole(const Cell& cell) {
        addWholeCell(cell);
        eachNode(cell.children, [this](const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Cell>&>)
                addWholeCell(*node);
            else
                whole_.insert(node->id);
        });
    }
    // An accepted wide cell keeps the mark of a deleted column in it that the filter does not mean.
    void addWholeCell(const Cell& cell) {
        if (!isAccept_ || cell.props->gridSpan.value_or(1) == 1 || !cell.marks || !cell.marks->deleted)
            whole_.insert(cell.id);
    }
    void add(const Paragraph& paragraph, bool isGoing) {
        const Ref<RevisionMarks>& end = paragraph.mark.marks;
        const Place start(order_.at(paragraph.id), 0);
        if (from_ <= start && start.first < wholeTo_.first && !(end && (end->inserted || end->deleted)))
            whole_.insert(paragraph.id);
        std::size_t offset = 0;
        for (const Unit& unit : unitsOf(paragraph.text, paragraph.runs, paragraph.objects)) {
            const Ref<RevisionMarks>& marks = unit.attributes.marks;
            if (!isGoing && !isMoved(marks) && !random_documents::pairOf(unit) &&
                !(isMeant(marks) && isInRange(paragraph, offset)))
                text_ += unit.character;
            ++offset;
        }
    }
    void add(const Table& table, bool isGoing) {
        for (const Ref<Row>& row : table.rows) {
            const bool isRowInRange = std::ranges::all_of(
                row->cells, [this](const Ref<Cell>& cell) { return isAllInRange(cell->children); });
            const bool isRowGoing = isMoved(row->marks) || (isMeant(row->marks) && isRowInRange);
            if (!row->cells.empty() && std::ranges::all_of(row->cells, [this](const Ref<Cell>& cell) {
                    return isAllBefore(cell->children, wholeTo_);
                }))
                whole_.insert(row->id);
            for (const Ref<Cell>& cell : row->cells) {
                if (isAllBefore(cell->children, wholeTo_))
                    addWhole(*cell);
                add(cell->children, isGoing || isRowGoing || isMoved(cell->marks) ||
                                        (isMeant(cell->marks) && isAllInRange(cell->children)));
            }
        }
    }
    void add(const OpaqueBlock& /*block*/, bool /*isGoing*/) {}
    template <class Node> void add(const Node& container, bool isGoing) { add(container.children, isGoing); }

    const RevisionFilter& filter_;
    bool isAccept_;
    std::map<BlockId, std::size_t> order_;
    Place from_, to_;
    Place wholeTo_; // a range that ends inside a cluster does not have that cluster
    std::u16string text_;
    std::set<BlockId> whole_;
};

std::u16string textOf(const Document& document) {
    std::u16string result;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            result += paragraph->text;
    return result;
}

// Whether the letters are all there, in this order.
bool contains(std::u16string_view all, std::u16string_view letters) {
    for (const char16_t letter : all)
        if (!letters.empty() && letters.front() == letter)
            letters.remove_prefix(1);
    return letters.empty();
}

MarkerRoles rolesIn(const Document& document) {
    MarkerRoles result;
    for (const Ref<Story>& story : document.stories->all())
        addRoles(*story, result);
    return result;
}

// Whether only some of the markers of a field are left, or they came into another order. The plain model does
// not take the others along (SPEC 4.6).
bool hasBrokenField(const Document& before, const Document& after) {
    MarkerRoles whole = rolesIn(before);
    return std::ranges::any_of(rolesIn(after),
                               [&whole](const auto& group) { return whole[group.first] != group.second; });
}

// An author's name for a report. The names here are ASCII.
std::string printable(std::u16string_view name) {
    std::string result;
    for (const char16_t unit : name)
        result += unit < 0x80 ? static_cast<char>(unit) : '?';
    return result;
}

bool isHeaderOrFooter(StoryKind kind) { return kind == StoryKind::Header || kind == StoryKind::Footer; }
bool isNamed(const Document& document, StoryId story) {
    return std::ranges::any_of(sectionsOf(document), [story](const SectionEnd& section) {
        return revision_model::Model::names(*section.props, story);
    });
}

bool isReferredTo(const Document& document, StoryId note) {
    bool result = false;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            eachNote(paragraph->objects,
                     [&result, note](const NoteRef& each) { result = result || each.story == note; });
    return result;
}

// Resolves what the filter means and checks what became of the rest.
void resolve(Session& session, const RevisionFilter& filter, Resolution resolution) {
    if (session.problem())
        return;
    const bool isAccept = resolution == Resolution::Accept;
    session.note(std::string(isAccept ? "accept" : "reject") + (filter.range ? " the selected" : " all") +
                 (filter.author ? " by " + printable(*filter.author) : "") +
                 (filter.kind ? " of kind " + std::to_string(static_cast<int>(*filter.kind)) : ""));
    const Document before = session.editor.document();
    session.run(resolveRevisions(session.editor.context(), filter, resolution));
    if (session.problem())
        return;
    const Document& after = session.editor.document();
    const LeftAlone leftAlone(before, filter, resolution);
    // A header or footer goes as a whole if no section is left that names it, and only then, and so does a
    // note without a reference.
    Document whole = after;
    for (const Ref<Story>& old : before.stories->all())
        if (!after.stories->find(old->id) &&
            (old->kind == StoryKind::Footnote ? !isReferredTo(after, old->id)
                                              : isHeaderOrFooter(old->kind) && !isNamed(after, old->id)))
            whole = withStory(whole, *old);
    if (!contains(textOf(whole), leftAlone.text()))
        session.fail("text went that was not meant");
    eachRevision(after, [&](const std::u16string& author, RevisionKind kind, BlockId node) {
        if (filter.author.value_or(author) == author && filter.kind.value_or(kind) == kind &&
            (!filter.range || leftAlone.whole().contains(node)))
            session.fail("a change that was meant is still there");
    });
    if (filter.range || filter.author || filter.kind)
        return;
    const Document wanted = isAccept ? revision_model::accepted(before) : revision_model::rejected(before);
    if (!hasBrokenField(before, wanted) && !equalIgnoringBlockIds(revision_model::comparable(after, before),
                                                                  revision_model::comparable(wanted, before)))
        session.fail("not what the plain model gives:" +
                     difference(after, wanted, before, Anchors::WhichOnes));
}

RevisionFilter chooseFilter(Session& session, const Choices& choices, bool withRange) {
    static const std::array<std::optional<std::u16string>, 4> authors{std::nullopt, u"Ann", u"Bo", u"Bob"};
    RevisionFilter result;
    result.author = authors.at(choices.pick(0, authors.size()));
    if (const std::size_t kind = choices.pick(1, 4); kind > 0)
        result.kind = static_cast<RevisionKind>(kind - 1);
    if (withRange && choices.pick(1, 2) == 1)
        result.range = TextRange{session.editor.selection().anchor, session.editor.selection().head};
    return result;
}

void resolveSome(Session& session, const Choices& choices) {
    resolve(session, chooseFilter(session, choices, true),
            choices.pick(2, 2) == 0 ? Resolution::Accept : Resolution::Reject);
}

// One author and kind after the other, each accepted or rejected, until nothing is left.
void resolveInParts(Session& session, const Choices& choices) {
    static const std::array<std::u16string, 3> authors{u"Bob", u"Ann", u"Bo"};
    for (std::size_t i = 0; i < 9; ++i)
        resolve(session, {{}, authors.at(i % 3), static_cast<RevisionKind>((i + i / 3) % 3)},
                choices.pick(i % 3, 2) == 0 ? Resolution::Accept : Resolution::Reject);
    if (!session.problem())
        eachRevision(session.editor.document(), [&session](const std::u16string& /*author*/, RevisionKind,
                                                           BlockId) { session.fail("a change is left"); });
}

} // namespace

// Each is one thing that the generator changes and the printed form once did not show.
TEST_CASE("the laws see every difference between two documents") {
    const auto changed = [](const auto& change) {
        const Document like = parse(u"{a} T({b}) {c}").document;
        Paragraph paragraph = get<Paragraph>(body(like), 0);
        Table table = get<Table>(body(like), 1);
        change(paragraph, table);
        const Document other = withBody(
            like, body(like).replace(0, ref(std::move(paragraph))).replace(1, ref(std::move(table))));
        REQUIRE_FALSE(equalIgnoringBlockIds(other, like));
        return difference(other, like, like, Anchors::All);
    };
    const auto withLook = [&changed](const RunProps& look) {
        return changed([&look](Paragraph& paragraph, Table&) { paragraph.runs.at(0).props = ref(look); });
    };
    const auto withProps = [&changed](const ParagraphProps& props) {
        return changed([&props](Paragraph& paragraph, Table&) { paragraph.props = ref(props); });
    };
    CHECK(withLook(only(&RunProps::size, fromPoints(18))).find("18") != std::string::npos);
    CHECK(withLook(only(&RunProps::highlight, Highlight::Yellow)).find("h7") != std::string::npos);
    CHECK(withLook(only(&RunProps::style, "Strong")).find("Strong") != std::string::npos);
    CHECK(withProps(only(&ParagraphProps::indentFirstLine, -fromPoints(18))).find("-18") !=
          std::string::npos);
    CHECK(withProps(only(&ParagraphProps::spaceBefore, fromPoints(12))).find("12") != std::string::npos);
    // An anchor over a whole paragraph is no leftover, but one over ends of paragraphs is.
    for (const bool isEmpty : {false, true}) {
        const Document three = parse(isEmpty ? u"{a} {} {c}" : u"{a} {b} {c}").document;
        const Anchor place{
            {1}, AnchorKind::Bookmark, {blockId(body(three).at(0)), 1}, {blockId(body(three).at(2)), 0}};
        Document anchored = three;
        anchored.anchors = ref(AnchorTable({{place, ref(AnchorPayload{u"a", {}, {}})}}));
        CHECK(difference(anchored, three, three, Anchors::ButLeftovers).empty() == isEmpty);
    }
    // Anchors that only one of them has, or with another name.
    const Document plain = parse(u"{abc}").document;
    const auto named = [&plain](std::u16string name) {
        Document result = plain;
        const Anchor place{
            {1}, AnchorKind::Bookmark, {blockId(body(plain).at(0)), 0}, {blockId(body(plain).at(0)), 2}};
        result.anchors = ref(AnchorTable({{place, ref(AnchorPayload{std::move(name), {}, {}})}}));
        return result;
    };
    for (const Anchors which : {Anchors::All, Anchors::ButLeftovers, Anchors::WhichOnes}) {
        CHECK_FALSE(difference(named(u"a"), plain, plain, which).empty());
        CHECK_FALSE(difference(plain, named(u"a"), plain, which).empty());
        CHECK_FALSE(difference(named(u"a"), named(u"b"), plain, which).empty());
        CHECK(difference(named(u"a"), named(u"a"), plain, which).empty());
    }
    // What the notation has no sign for.
    CHECK_FALSE(withLook(only(&RunProps::strike, true)).empty());
    CHECK_FALSE(changed([](Paragraph&, Table& table) {
                    table.props = ref(only(&TableProps::alignment, Alignment::Center));
                }).empty());
    // Widths may be off by a little rounding, but not be missing.
    const auto withCell = [&changed](Emu width) {
        return changed([width](Paragraph&, Table& table) {
            Row row = *table.rows.at(0);
            Cell cell = *row.cells.at(0);
            cell.props = ref(only(&CellProps::width, TableWidth{WidthKind::Length, width}));
            row.cells.at(0) = ref(std::move(cell));
            table.rows.at(0) = ref(std::move(row));
        });
    };
    CHECK_FALSE(withCell(fromPoints(72)).empty());
    CHECK(changed([](Paragraph&, Table& table) { table.grid.at(0) += 1; }).empty());
}

// Pasted cells replace all that is in the cells there, also with nothing but a caret in the first.
TEST_CASE("the accept law allows a new name when cells are pasted at a caret over the bookmark they bring") {
    Document document =
        doc(table(row(cell(p(u"ab")), cell(p(u"cd")))), p(), story(StoryKind::Header, p(u"header")));
    const Table& cells = get<Table>(body(document), 0);
    const BlockId first = blockId(cells.rows.at(0)->cells.at(0)->children.at(0));
    const BlockId second = blockId(cells.rows.at(0)->cells.at(1)->children.at(0));
    const Anchor hidden{{1}, AnchorKind::Bookmark, {second, 0}, {second, 1}};
    document.anchors = ref(AnchorTable({{hidden, ref(AnchorPayload{u"_Ref1", {}, {}})}}));

    Session::Time now;
    Editor editor(document, [&now] { return now; }, [&now] { return wallTime(now); });
    Session session(editor, document, now);
    session.copied = copySlice(document, {{first, 0}, {second, 2}});
    session.select({{first, 1}, {first, 1}});
    const auto paste = std::ranges::find(editCommands(), "paste", &EditCommand::name);
    REQUIRE(paste != editCommands().end());
    compared(*paste).act(session, Choices({0, 0, 0}));
    INFO(session.problem().value_or(""));
    CHECK_FALSE(session.problem());
}

TEMPLATE_TEST_CASE_SIG("rejecting all tracked edits gives the document from before", "",
                       ((std::uint32_t part, bool hasSharedHeaders), part, hasSharedHeaders), (0, false),
                       (1, false), (2, false), (3, false), (4, false), (5, false), (6, false), (7, false),
                       (0, true), (1, true), (2, true), (3, true), (4, true), (5, true), (6, true),
                       (7, true)) {
    const StartFor& startFor = hasSharedHeaders ? withSharedHeaders : withoutRevisions;
    const auto effects = runSequences(part, startFor, true, 40, [](const Document& start) {
        static constexpr std::array<std::string_view, 14> notTracked{
            "table width",      "column widths",  "edit a header",  "link a header",   "even pages",
            "create a style",   "change a style", "delete a style", "resize an image", "describe an image",
            "lay out an image", "merge cells",    "split a cell",   "set columns"};
        Commands result =
            editsWithout({"track changes", "update contents", "delete a comment"}); // not tracked
        for (EditCommand& command : result)
            if (std::ranges::find(notTracked, command.name) != notTracked.end())
                command = untracked(command);
        result.push_back({"reject all", 12, [start](Session& session, const Choices& /*choices*/) {
                              rejectAll(session, start);
                          }});
        return result;
    });
    CHECK(effects.contains("reject all"));
}

TEMPLATE_TEST_CASE_SIG("accepting a tracked edit gives what it does without tracking", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    runSequences(part, withoutRevisions, false, 20, [](const Document& /*start*/) {
        Commands result;
        // The law does not hold for "input method beside a selection", which is a known problem: the text can
        // come into another paragraph or look differently, because only one of the two edits has already
        // joined what was around the selection. Tracking cannot be turned on in the app before M6.
        for (const EditCommand& command :
             editsWithout({"track changes", "undo", "redo", "save snapshot", "mark saved", "wait",
                           "input method beside a selection"}))
            result.push_back(compared(command));
        return result;
    });
}

TEMPLATE_TEST_CASE_SIG("resolving in parts ends without revisions and takes only what is meant", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const auto effects = runSequences(part, withRevisions, true, 30, [](const Document& /*start*/) {
        Commands result = editCommands();
        result.push_back({"insert marked blocks", 12, [](Session& session, const Choices& choices) {
                              MarkedBlocks(session, choices).insert();
                          }});
        result.push_back({"resolve some", 25, resolveSome});
        result.push_back({"resolve in parts", 6, resolveInParts});
        result.push_back({"resolve all", 10, [](Session& session, const Choices& choices) {
                              resolve(session, {},
                                      choices.pick(0, 2) == 0 ? Resolution::Accept : Resolution::Reject);
                          }});
        return result;
    });
    for (const char* command : {"insert marked blocks", "resolve some", "resolve in parts", "resolve all"})
        CHECK(effects.contains(command));
}

TEMPLATE_TEST_CASE_SIG("an anchor stays in its cell or container while that is there", "",
                       ((std::uint32_t part), part), 0, 1, 2, 3, 4, 5, 6, 7) {
    const auto effects = runSequences(part, withRevisions, false, 40, [](const Document& /*start*/) {
        // The first two put back what was, and merging takes text into another cell, which is why
        // "merge cells" itself checks the anchors.
        Commands result = editsWithout({"undo", "redo", "merge cells"});
        result.push_back({"insert marked blocks", 25, [](Session& session, const Choices& choices) {
                              MarkedBlocks(session, choices).insert();
                          }});
        result.push_back({"resolve all", 10, [](Session& session, const Choices& choices) {
                              resolve(session, {},
                                      choices.pick(0, 2) == 0 ? Resolution::Accept : Resolution::Reject);
                          }});
        for (EditCommand& command : result) {
            if (command.name == "select cells")
                command.weight = 40;
            else if (command.name == "delete" || command.name.starts_with("paste"))
                command.weight = 15;
            command = keepingAnchors(command);
        }
        return result;
    });
    for (const char* command : {"insert marked blocks", "select cells", "delete", "paste", "resolve all"})
        CHECK(effects.contains(command));
}

// Also in a document from a file that has tracked section breaks, with tracking off.
TEMPLATE_TEST_CASE_SIG("random edits leave the headers of the text that they do not touch", "",
                       ((std::uint32_t part, bool hasTrackedBreaks), part, hasTrackedBreaks), (0, false),
                       (1, false), (2, false), (3, false), (4, false), (5, false), (6, false), (7, false),
                       (0, true), (1, true), (2, true), (3, true), (4, true), (5, true), (6, true),
                       (7, true)) {
    const auto commandsFor = [](const Document& /*start*/) {
        static constexpr std::array<std::string_view, 3> settingHeaders{"edit a header", "link a header",
                                                                        "format sections"};
        Commands result = editCommands();
        result.push_back({"accept all", 6, [](Session& session, const Choices& /*choices*/) {
                              resolve(session, {}, Resolution::Accept);
                          }});
        for (EditCommand& command : result)
            if (std::ranges::find(settingHeaders, command.name) == settingHeaders.end())
                command = leavingHeaders(command);
            else
                command.weight = 8; // else there are few that could change
        return result;
    };
    const auto effects = hasTrackedBreaks
                             ? runSequences(part, startDocumentWithSections, false, 20, commandsFor)
                             : runSequences(part, withRevisions, true, 40, commandsFor);
    for (const char* command : {"section break", "paste", "accept all"})
        CHECK(effects.contains(command));
}

} // namespace de::test::property::laws
