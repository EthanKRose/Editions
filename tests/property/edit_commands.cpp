#include "property/command_tools.h"

#include "core/commands/comments.h"
#include "core/commands/draft.h"
#include "core/commands/fields.h"
#include "core/commands/format.h"
#include "core/commands/format_copy.h"
#include "core/commands/list.h"
#include "core/commands/slice.h"
#include "core/commands/tables.h"
#include "core/commands/text.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"
#include "support/build.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace de::test::property {

namespace {

// --- Places

std::uint32_t lengthOf(const Paragraph& paragraph) {
    return static_cast<std::uint32_t>(paragraph.text.size());
}

// The start, the end, or anywhere but inside a surrogate pair.
Position placeIn(const Paragraph& paragraph, const Choices& choices, std::size_t argument) {
    const std::size_t edge = choices.pick(argument, 4);
    if (edge == 0)
        return {paragraph.id, 0};
    if (edge == 1)
        return {paragraph.id, lengthOf(paragraph)};
    const std::size_t offset = choices.pick(argument, paragraph.text.size() + 1);
    return {paragraph.id,
            static_cast<std::uint32_t>(offset - (insideSurrogatePair(paragraph.text, offset) ? 1 : 0))};
}

// A paragraph as its story and its number there.
struct Chosen {
    StoryText text;
    std::size_t index = 0;

    const Paragraph& paragraph() const { return *text.paragraphs.at(index); }
};

// First the story, half of the time the body, so that each kind of story has its share.
Chosen chooseParagraph(const Document& document, const Choices& choices, std::size_t argument) {
    std::vector<StoryText> texts = storyTexts(document);
    const std::size_t story = choices.pick(argument, 2) == 0 ? 0 : choices.pick(argument, texts.size());
    Chosen result{std::move(texts.at(story)), 0};
    result.index = choices.pick(argument, result.text.paragraphs.size());
    return result;
}

Chosen find(const Document& document, BlockId block) {
    for (StoryText& text : storyTexts(document))
        for (std::size_t i = 0; i < text.paragraphs.size(); ++i)
            if (text.paragraphs[i]->id == block)
                return {std::move(text), i};
    return {};
}

// At most this many paragraphs before or after, in the same story.
Chosen nearby(Chosen from, std::size_t most, const Choices& choices, std::size_t argument) {
    const std::size_t first = from.index - std::min(from.index, most);
    const std::size_t last = std::min(from.index + most, from.text.paragraphs.size() - 1);
    from.index = first + choices.pick(argument, last - first + 1);
    return from;
}

// --- Caret and selection

} // namespace

void moveCaret(Session& session, const Choices& choices) {
    const Position to =
        placeIn(chooseParagraph(session.editor.document(), choices, 0).paragraph(), choices, 1);
    session.select({to, to});
}

namespace {

void moveByCluster(Session& session, const Choices& choices) {
    const Position head = session.editor.selection().head;
    const Chosen at = find(session.editor.document(), head.block);
    const std::u16string& text = at.paragraph().text;
    const std::size_t offset =
        choices.pick(0, 2) == 0 ? prevGrapheme(text, head.offset) : nextGrapheme(text, head.offset);
    const Position to{head.block, static_cast<std::uint32_t>(offset)};
    session.select({to, to});
}

void selectInParagraph(Session& session, const Choices& choices) {
    const Chosen chosen = chooseParagraph(session.editor.document(), choices, 0);
    session.select({placeIn(chosen.paragraph(), choices, 1), placeIn(chosen.paragraph(), choices, 2)});
}

} // namespace

void selectNearby(Session& session, const Choices& choices) {
    const Chosen anchor = chooseParagraph(session.editor.document(), choices, 0);
    const Chosen head = nearby(anchor, 4, choices, 2);
    session.select({placeIn(anchor.paragraph(), choices, 1), placeIn(head.paragraph(), choices, 2)});
}

namespace {

void selectFar(Session& session, const Choices& choices) {
    const Chosen anchor = chooseParagraph(session.editor.document(), choices, 0);
    const Chosen head = nearby(anchor, anchor.text.paragraphs.size(), choices, 2);
    session.select({placeIn(anchor.paragraph(), choices, 1), placeIn(head.paragraph(), choices, 2)});
}

// Strictly inside a content control in a line, where some rules differ.
void moveIntoControl(Session& session, const Choices& choices) {
    const Document& document = session.editor.document();
    std::vector<Anchor> controls;
    for (const Anchor& anchor : document.anchors->anchors())
        if (anchor.kind == AnchorKind::InlineWrapper && anchor.end.offset > anchor.start.offset + 2)
            controls.push_back(anchor);
    if (controls.empty())
        return;
    const Anchor& chosen = controls.at(choices.pick(0, controls.size()));
    const Chosen at = find(document, chosen.start.block);
    const auto placeInside = [&](std::size_t argument) {
        const std::size_t length = chosen.end.offset - chosen.start.offset;
        const std::size_t offset = chosen.start.offset + 1 + choices.pick(argument, length - 1);
        return Position{
            chosen.start.block,
            static_cast<std::uint32_t>(offset - (insideSurrogatePair(at.paragraph().text, offset) ? 1 : 0))};
    };
    const Position head = placeInside(1);
    session.select({choices.pick(0, 2) == 0 ? head : placeInside(2), head});
}

void selectEverything(Session& session, const Choices& choices) {
    const Chosen chosen = chooseParagraph(session.editor.document(), choices, 0);
    const Paragraph& last = *chosen.text.paragraphs.back();
    const Position start{chosen.text.paragraphs.front()->id, 0};
    const Position end{last.id, lengthOf(last)};
    session.select(choices.pick(1, 2) == 0 ? Selection{start, end} : Selection{end, start});
}

// --- Text

// Whole words, clusters of several units, right-to-left text, line ends, and what no document may hold.
std::u16string chooseText(const Choices& choices, std::size_t argument) {
    static const std::vector<std::u16string> texts{u"x",
                                                   u" ",
                                                   u"word ",
                                                   u"e\u0301",
                                                   u"\u0301",
                                                   u"\U0001F469\u200D\U0001F467",
                                                   u"\u05E9\u05DC",
                                                   u"\r\ny\n",
                                                   u"\t",
                                                   std::u16string(1, u'\0'),
                                                   std::u16string(1, char16_t{0xD83D}),
                                                   std::u16string(1, char16_t{0xDC69}),
                                                   u"\uFFFC",
                                                   u""};
    return texts.at(choices.pick(argument, texts.size()));
}

// Only what replaces something can be the same as that, and nothing is not.
Allowed replacing(const Session& session, std::vector<std::string_view> errors = {}) {
    const Selection& selection = session.editor.selection();
    return {std::move(errors), selection.anchor != selection.head};
}
Allowed replacing(const Session& session, const std::u16string& text) {
    return text.empty() ? Allowed{} : replacing(session);
}

std::string unitsOf(std::u16string_view text) {
    std::string result = "units";
    for (const char16_t unit : text)
        result += " " + std::to_string(static_cast<unsigned>(unit));
    return result;
}

void type(Session& session, const Choices& choices) {
    const std::u16string text = chooseText(choices, 0);
    session.note(unitsOf(text));
    session.run(insertText(session.editor.context(), text), replacing(session, text));
}

// Several keys, mostly quick enough to be one undo step.
void typeKeys(Session& session, const Choices& choices) {
    for (std::size_t keys = 2 + choices.pick(0, 5); keys > 0; --keys) {
        const std::u16string text = choices.pick(1, 5) == 4 ? u" " : u"k";
        session.note(unitsOf(text));
        session.run(insertText(session.editor.context(), text), replacing(session));
        session.wait(std::chrono::milliseconds(choices.pick(2, 6) == 5 ? 1000 : 100));
    }
}

// What an input method does, as PageCanvas::rangeOf() asks for it: over the selection a range that takes
// along what is on both sides, and beside it, or if nothing is selected, one that ends before it or begins
// behind it. The range may begin or end inside a cluster or surrogate pair.
void composeOver(Session& session, const Choices& choices, bool isBeside) {
    const Document& document = session.editor.document();
    const auto& [anchor, head] = session.editor.selection();
    const std::optional<Range> selected = rangeBetween(document, anchor, head);
    if (!selected)
        return;
    const auto placeUpTo = [&choices](Position from, std::uint32_t last, std::size_t argument) {
        const std::size_t length = choices.pick(argument, last - from.offset + 1);
        return Position{from.block, from.offset + static_cast<std::uint32_t>(length)};
    };
    const auto& [from, to] = *selected;
    const std::uint32_t length = lengthOf(find(document, to.block).paragraph());
    TextRange range{placeUpTo({from.block, 0}, from.offset, 1), placeUpTo(to, length, 2)};
    if (isBeside && choices.pick(0, 2) == 0)
        range.to = placeUpTo(range.from, from.offset, 2);
    else if (isBeside)
        range.from = placeUpTo(to, range.to.offset, 1);
    const std::u16string text = chooseText(choices, 0);
    session.note(unitsOf(text) + " for block " + std::to_string(range.from.block.value) + " offset " +
                 std::to_string(range.from.offset) + " to block " + std::to_string(range.to.block.value) +
                 " offset " + std::to_string(range.to.offset));
    const bool isReplacing = range.from != range.to || !selected->isEmpty();
    session.run(insertComposed(session.editor.context(), text, range), {{}, isReplacing && !text.empty()});
}

void replaceByInputMethod(Session& session, const Choices& choices) {
    const auto& [anchor, head] = session.editor.selection();
    composeOver(session, choices, anchor == head && choices.pick(1, 3) > 0);
}

// The selection goes, and the text comes elsewhere.
void composeBesideSelection(Session& session, const Choices& choices) {
    if (session.editor.selection().anchor == session.editor.selection().head)
        selectNearby(session, choices);
    composeOver(session, choices, true);
}

template <DeleteUnit unit> void erase(Session& session, const Choices& /*choices*/) {
    session.run(deleteSelection(session.editor.context(), unit));
}

// The paragraphs of all cells that the test holds for with their rows.
template <class Test> std::vector<BlockId> paragraphsInCells(const Document& document, const Test& test) {
    std::vector<BlockId> result;
    for (const StoryText& text : storyTexts(document))
        eachNode(text.story->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<Row>&>) {
                for (const Ref<Cell>& cell : node->cells) {
                    if (!test(*node, *cell))
                        continue;
                    eachNode(cell->children, [&result]([[maybe_unused]] const auto& child) {
                        if constexpr (std::is_same_v<decltype(child), const Ref<Paragraph>&>)
                            result.push_back(child->id);
                    });
                }
            }
        });
    return result;
}

// From one of these paragraphs to another near it. Without any, from anywhere.
void selectFrom(Session& session, const Choices& choices, const std::vector<BlockId>& paragraphs) {
    if (paragraphs.empty()) {
        selectNearby(session, choices);
        return;
    }
    const Chosen anchor = find(session.editor.document(), paragraphs.at(choices.pick(0, paragraphs.size())));
    const Chosen head = nearby(anchor, 3, choices, 2);
    session.select({placeIn(anchor.paragraph(), choices, 1), placeIn(head.paragraph(), choices, 2)});
}

// For the commands after it, of which chance hardly ever finds one in such a selection.
void selectCells(Session& session, const Choices& choices) {
    selectFrom(session, choices,
               paragraphsInCells(session.editor.document(),
                                 [](const Row& /*row*/, const Cell& /*cell*/) { return true; }));
}

// From a paragraph in a row with vertically merged cells to one near it, mostly outside its cell, which
// chance alone hardly ever selects.
void deleteOverMergedRow(Session& session, const Choices& choices) {
    selectFrom(session, choices,
               paragraphsInCells(session.editor.document(), [](const Row& row, const Cell& /*cell*/) {
                   return std::ranges::any_of(row.cells, [](const Ref<Cell>& cell) {
                       return cell->props->verticalMerge.has_value();
                   });
               }));
    session.run(deleteSelection(session.editor.context(), DeleteUnit::GraphemeAfter));
}

void enter(Session& session, const Choices& /*choices*/) {
    session.run(splitParagraph(session.editor.context()), replacing(session));
}

// --- Formatting

} // namespace

void selectIfNothingIs(Session& session, const Choices& choices) {
    if (session.editor.selection().anchor == session.editor.selection().head)
        selectNearby(session, choices);
}

namespace {

void formatText(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, RunPropsPatch>> patches{
        {"bold", RunPropsPatch().set(&RunProps::bold, true)},
        {"no bold", RunPropsPatch().clear(&RunProps::bold)},
        {"not bold, 18 pt", RunPropsPatch().set(&RunProps::bold, false).set(&RunProps::size, fromPoints(18))},
        {"no size", RunPropsPatch().clear(&RunProps::size)},
        {"yellow", RunPropsPatch().set(&RunProps::highlight, Highlight::Yellow)}};
    const auto& [name, patch] = patches.at(choices.pick(0, patches.size()));
    if (choices.pick(0, 3) != 0) // else it is for the next typed text
        selectIfNothingIs(session, choices);
    session.note(name);
    session.run(applyRunProps(session.editor.context(), patch));
}

void formatParagraphs(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, ParagraphPropsPatch>> patches{
        {"centre", ParagraphPropsPatch().set(&ParagraphProps::alignment, Alignment::Center)},
        {"no alignment", ParagraphPropsPatch().clear(&ParagraphProps::alignment)},
        {"indent", ParagraphPropsPatch()
                       .set(&ParagraphProps::indentStart, fromPoints(36))
                       .set(&ParagraphProps::indentFirstLine, -fromPoints(18))},
        {"no spacing", ParagraphPropsPatch().clear(&ParagraphProps::spaceBefore)}};
    const auto& [name, patch] = patches.at(choices.pick(0, patches.size()));
    session.note(name);
    session.run(applyParagraphProps(session.editor.context(), patch));
}

void changeTabs(Session& session, const Choices& choices) {
    std::vector<TabStop> changes;
    for (const std::size_t argument : {0U, 1U}) {
        const std::size_t chosen = choices.pick(argument, 12); // at four places, and a third of them cleared
        changes.push_back({fromPoints(static_cast<double>(50 * (1 + chosen % 4))),
                           chosen < 4 ? TabKind::Clear : TabKind::End, TabLeader::None});
    }
    session.run(changeTabStops(session.editor.context(), changes));
}

void style(Session& session, const Choices& choices) {
    const std::vector<Ref<Style>>& styles = session.editor.document().styles->styles;
    const std::size_t chosen = choices.pick(0, styles.size() + 1);
    const StyleId id = chosen == styles.size() ? "NoSuchStyle" : styles[chosen]->id;
    session.note(id);
    if (chosen == styles.size())
        session.run(applyStyle(session.editor.context(), id),
                    {{"there is no such paragraph or character style"}, false});
    else
        session.run(applyStyle(session.editor.context(), id));
}

// --- Lists

void list(Session& session, const Choices& choices) {
    const std::vector<NumberingInstance>& lists = session.editor.document().numbering->instances;
    const std::size_t chosen = choices.pick(0, lists.size() + 2); // the last two: none, and one not there
    if (chosen == lists.size() + 1) {
        session.run(setList(session.editor.context(), {std::numeric_limits<std::uint64_t>::max()}),
                    {{"there is no such list"}, false});
        return;
    }
    const NumId id = chosen == lists.size() ? NumId{} : lists[chosen].id;
    session.note("list " + std::to_string(id.value));
    session.run(setList(session.editor.context(), id));
}

void startNewList(Session& session, const Choices& choices) {
    const bool isNumbered = choices.pick(0, 2) == 1;
    session.note(isNumbered ? "numbers" : "bullets");
    session.run(startList(session.editor.context(), isNumbered ? ListKind::Numbered : ListKind::Bulleted));
}

void startMultilevelList(Session& session, const Choices& /*choices*/) {
    session.run(startList(session.editor.context(), ListKind::Multilevel));
}

void changeLevel(Session& session, const Choices& choices) {
    constexpr std::array changes{1, -1, 2, 100, -100};
    const int by = changes.at(choices.pick(0, changes.size()));
    session.note("by " + std::to_string(by));
    session.run(changeListLevel(session.editor.context(), by));
}

void moveIndent(Session& session, const Choices& choices) {
    constexpr std::array changes{1, -1, 3, -100};
    const int by = changes.at(choices.pick(0, changes.size()));
    session.note("by " + std::to_string(by));
    session.run(changeIndent(session.editor.context(), by));
}

// The format of some other place in the document, or none.
void giveFormat(Session& session, const Choices& choices) {
    const std::size_t source = choices.pick(0, 4);
    const Selection chosen = session.editor.selection();
    if (source == 0) {
        session.note("none");
        session.run(clearFormat(session.editor.context()));
        return;
    }
    selectNearby(session, choices);
    const CopiedFormat format = copyFormat(session.editor.context());
    session.select(chosen);
    if (source != 1) // else it may be for the next typed text
        selectIfNothingIs(session, choices);
    session.run(pasteFormat(session.editor.context(), format));
}

// --- Copy and paste

void copy(Session& session, const Choices& choices) {
    selectIfNothingIs(session, choices);
    const Selection& selection = session.editor.selection();
    session.copied = copySlice(session.editor.document(), selection);
    if (!session.copied.isEmpty())
        session.noteEffect();
}

void copyElsewhere(Session& session, const Choices& choices) {
    const Chosen from = chooseParagraph(session.other, choices, 0);
    const Chosen to = nearby(from, choices.pick(0, 8) == 7 ? 100 : 3, choices, 2);
    const Selection selection{placeIn(from.paragraph(), choices, 1), placeIn(to.paragraph(), choices, 2)};
    session.copiedElsewhere = copySlice(session.other, selection);
    session.note(Session::describe(session.other, selection));
    if (!session.copiedElsewhere.isEmpty())
        session.noteEffect();
}

} // namespace

std::size_t sizeOf(const Document& document) {
    std::size_t result = 0;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            result += 1 + paragraph->text.size() / 16;
    return result;
}

namespace {

// How many bookmarks have a name that another one has too, but for the case of A to Z.
std::size_t countTwins(const Document& document) {
    std::set<std::u16string> names;
    std::size_t result = 0;
    for (std::size_t i = 0; i < document.anchors->size(); ++i) {
        std::u16string name = document.anchors->payload(i)->name;
        for (char16_t& unit : name)
            unit = unit >= u'A' && unit <= u'Z' ? static_cast<char16_t>(unit - u'A' + u'a') : unit;
        if (document.anchors->anchors()[i].kind == AnchorKind::Bookmark && !names.insert(name).second)
            ++result;
    }
    return result;
}

// The fields and links that refer to each bookmark, also in saved results.
using References = std::map<std::u16string, std::set<const void*>>;
void addReferences(const std::vector<Run>& runs, const std::vector<InlineObject>& objects,
                   References& references) {
    for (const Run& run : runs)
        if (run.link)
            references[run.link->anchor].insert(run.link.get());
    for (const InlineObject& object : objects)
        if (const auto* field = std::get_if<Ref<Field>>(&object)) {
            references[(*field)->spec.target].insert(field->get());
            addReferences((*field)->cached.runs, (*field)->cached.objects, references);
        }
}
References referencesIn(const Document& document) {
    References result;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            addReferences(paragraph->runs, paragraph->objects, result);
    return result;
}

// The names of hidden bookmarks that `before`, an earlier version, does not have.
std::vector<std::u16string> newHiddenNames(const Document& document, const Document& before) {
    std::vector<std::u16string> result;
    const AnchorTable& anchors = *document.anchors;
    for (std::size_t i = 0; i < anchors.size(); ++i)
        if (anchors.payload(i)->name.starts_with(u'_') && !before.anchors->find(anchors.anchors()[i].id))
            result.push_back(anchors.payload(i)->name);
    return result;
}

void paste(Session& session, const Slice& slice) {
    // Pasting copies of everything into itself would double the document each time.
    if (sizeOf(session.editor.document()) + sizeOf(slice.content) > largestDocument) {
        session.note("too large");
        return;
    }
    const std::size_t twins = countTwins(session.editor.document());
    Allowed allowed = replacing(
        session,
        std::vector<std::string_view>{"nesting of tables, content controls and contents lists: at most 32",
                                      "the copied cells and the cells here are merged in different ways"});
    // Copied cells replace those from the caret on, which may be the very same.
    allowed.sameResult = allowed.sameResult ||
                         (!slice.isEmpty() && slice.content.stories->body()->blocks.size() == 1 &&
                          std::holds_alternative<Ref<Table>>(slice.content.stories->body()->blocks.at(0)) &&
                          touchedArea(session.editor.document(), session.editor.selection()));
    session.run(pasteSlice(session.editor.context(), slice), allowed);
    if (countTwins(session.editor.document()) > twins)
        session.fail("a pasted bookmark has the name of another one, so references to that may change");
}

void pasteHere(Session& session, const Choices& /*choices*/) { paste(session, session.copied); }
void pasteFromElsewhere(Session& session, const Choices& /*choices*/) {
    const Document before = session.editor.document();
    paste(session, session.copiedElsewhere);
    if (session.problem())
        return;
    // What was here and what comes do not refer to each other's hidden bookmarks (SPEC 5.5).
    References old = referencesIn(before);
    for (const std::u16string& name : newHiddenNames(session.editor.document(), before))
        if (old.contains(name))
            session.fail("a pasted hidden bookmark has a name that was referred to already");
    References now = referencesIn(session.editor.document());
    for (std::size_t i = 0; i < before.anchors->size(); ++i)
        if (const std::u16string& name = before.anchors->payload(i)->name;
            name.starts_with(u'_') && now[name].size() > old[name].size())
            session.fail("a pasted field or link leads to a hidden bookmark that was here");
}

// --- Tables

// At the selection, or often somewhere else.
void makeTable(Session& session, const Choices& choices) {
    if (choices.pick(0, 2) == 1)
        moveCaret(session, choices);
    const std::size_t rows = choices.pick(2, 5); // none is refused
    const std::size_t columns = 1 + choices.pick(2, 4);
    session.note(std::to_string(rows) + " x " + std::to_string(columns));
    if (sizeOf(session.editor.document()) + rows * columns > largestDocument) {
        session.note("too large");
        return;
    }
    session.run(insertTable(session.editor.context(), rows, columns),
                {{"a table needs at least one row and one column",
                  "a table cannot be inside an inline content control",
                  "nesting of tables, content controls and contents lists: at most 32"},
                 false});
}

} // namespace

void selectInTable(Session& session, const Choices& choices) {
    const Document& document = session.editor.document();
    std::vector<BlockId> paragraphs;
    if (choices.pick(1, 2) == 0)
        paragraphs = paragraphsInCells(document, [](const Row& /*row*/, const Cell& cell) {
            return cell.props->verticalMerge.has_value() || cell.props->gridSpan.value_or(1) > 1;
        });
    if (paragraphs.empty())
        paragraphs =
            paragraphsInCells(document, [](const Row& /*row*/, const Cell& /*cell*/) { return true; });
    if (choices.pick(1, 2) == 0 || paragraphs.empty()) {
        selectFrom(session, choices, paragraphs);
        return;
    }
    const Position at{paragraphs.at(choices.pick(0, paragraphs.size())), 0};
    session.select({at, at});
}

namespace {

// Twice as many rows or columns each time would soon be too large as well.
template <class Command>
void insertInTable(Session& session, const Choices& choices, const Command& command) {
    selectInTable(session, choices);
    if (sizeOf(session.editor.document()) > largestDocument)
        session.note("too large");
    else
        session.run(command(session.editor.context(), choices.pick(1, 2) == 0));
}
void addRows(Session& session, const Choices& choices) {
    insertInTable(session, choices, [](const EditContext& context, bool isFirst) {
        return insertRows(context, isFirst ? RowSide::Above : RowSide::Below);
    });
}
void addColumns(Session& session, const Choices& choices) {
    insertInTable(session, choices, [](const EditContext& context, bool isFirst) {
        return insertColumns(context, isFirst ? ColumnSide::Left : ColumnSide::Right);
    });
}
void removeRows(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    session.run(deleteRows(session.editor.context()));
}
void removeColumns(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    session.run(deleteColumns(session.editor.context()));
}

// --- Fields

void putField(Session& session, const Choices& choices) {
    std::vector<std::u16string> bookmarks{u"nowhere"};
    const AnchorTable& anchors = *session.editor.document().anchors;
    for (std::size_t i = 0; i < anchors.size(); ++i)
        if (anchors.anchors()[i].kind == AnchorKind::Bookmark)
            bookmarks.push_back(anchors.payload(i)->name);
    const std::u16string& target = bookmarks.at(choices.pick(1, bookmarks.size()));
    const std::vector<FieldSpec> specs{{FieldKind::Seq, u" SEQ Figure ", u"Figure", false},
                                       {FieldKind::Ref, u" REF " + target, target, false},
                                       {FieldKind::Ref, u" REF " + target + u" \\r", target, false},
                                       {FieldKind::Seq, u" SEQ Figure \\r 5", u"Figure", false},
                                       {FieldKind::Page, u" PAGE ", {}, false},
                                       {FieldKind::Unknown, u" DATE ", {}, false}};
    const std::size_t chosen = choices.pick(0, specs.size());
    session.note("field " + std::to_string(chosen));
    session.run(insertField(session.editor.context(), specs[chosen], choices.pick(2, 3) == 0 ? u"" : u"12"),
                replacing(session));
}

void updateList(Session& session, const Choices& choices) {
    std::vector<BlockId> lists;
    for (const StoryText& text : storyTexts(session.editor.document()))
        eachNode(text.story->blocks, [&lists]([[maybe_unused]] const auto& node) {
            if constexpr (std::is_same_v<decltype(node), const Ref<FieldBlock>&>)
                lists.push_back(node->id);
        });
    if (lists.empty())
        return;
    const BlockId list = lists.at(choices.pick(0, lists.size()));
    session.note("list " + std::to_string(list.value));
    const Document before = session.editor.document();
    session.run(updateContents(session.editor.context(), list));
    // No old reference may lead to a new bookmark (SPEC 4.6).
    const References references = referencesIn(before);
    for (const std::u16string& name : newHiddenNames(session.editor.document(), before))
        if (references.contains(name))
            session.fail("a new bookmark has a name that is referred to already");
}

// --- Comments

void comment(Session& session, const Choices& choices) {
    if (sizeOf(session.editor.document()) > largestDocument) {
        session.note("too large");
        return;
    }
    if (choices.pick(0, 2) == 1)
        selectNearby(session, choices);
    session.run(
        addComment(session.editor.context(), choices.pick(0, 2) == 0 ? u"why?" : u"two\nlines", u"A"),
        {{"only the text and its notes can have comments", "there is nothing here to comment on"}, false});
}

// Any comment, but mostly the root of a thread that is shown.
CommentId chooseComment(Session& session, const Choices& choices) {
    const Document& document = session.editor.document();
    std::vector<CommentId> all;
    if (choices.pick(0, 4) < 3)
        for (std::size_t i = 0; i < document.anchors->size(); ++i)
            if (document.anchors->anchors()[i].kind == AnchorKind::CommentRange)
                all.push_back(document.anchors->payload(i)->comment);
    if (all.empty())
        for (const Comment& each : document.comments->all())
            all.push_back(each.id);
    const CommentId result = all.empty() ? CommentId{} : all.at(choices.pick(0, all.size()));
    session.note("comment " + std::to_string(result.value));
    return result;
}
Allowed ifShown() { return {{"there is no such comment"}, false}; }

void reply(Session& session, const Choices& choices) {
    if (sizeOf(session.editor.document()) > largestDocument)
        session.note("too large");
    else
        session.run(replyToComment(session.editor.context(), chooseComment(session, choices), u"so", u"B"),
                    ifShown());
}
void resolveThread(Session& session, const Choices& choices) {
    const CommentId chosen = chooseComment(session, choices);
    const Comment* root = session.editor.document().comments->find(chosen);
    if (root && root->parent)
        root = session.editor.document().comments->find(*root->parent);
    const bool isResolved = root && root->resolved;
    session.run(resolveComment(session.editor.context(), chosen, isResolved == (choices.pick(1, 6) == 5)),
                ifShown());
}
void removeComment(Session& session, const Choices& choices) {
    session.run(deleteComment(session.editor.context(), chooseComment(session, choices)), ifShown());
}

// --- Tracked changes

void switchTracking(Session& session, const Choices& /*choices*/) {
    const bool isOn = !session.editor.tracking();
    session.editor.setTracking(isOn);
    session.note(isOn ? "on" : "off");
    session.noteEffect();
}
void changeAuthor(Session& session, const Choices& /*choices*/) {
    const bool isBo = session.editor.author() != u"Bo";
    session.editor.setAuthor(isBo ? u"Bo" : u"Ann");
    session.note(isBo ? "Bo" : "Ann");
    session.noteEffect();
}

// --- History

void undoSome(Session& session, const Choices& choices) {
    for (std::size_t count = 1 + choices.pick(0, 4); count > 0; --count)
        session.undo();
}
void redoSome(Session& session, const Choices& choices) {
    if (!session.editor.redoLabel()) // rare otherwise: every edit drops what could be redone
        undoSome(session, choices);
    for (std::size_t count = 1 + choices.pick(0, 3); count > 0; --count)
        session.redo();
}

void pause(Session& session, const Choices& choices) {
    constexpr std::array pauses{1000, 999, 10, 3'600'000};
    session.wait(std::chrono::milliseconds(pauses.at(choices.pick(0, pauses.size()))));
}

} // namespace

Call call(std::string_view name, const std::array<std::uint32_t, 3>& arguments) {
    const std::vector<EditCommand>& commands = editCommands();
    const auto found = std::ranges::find(commands, name, &EditCommand::name);
    if (found == commands.end())
        throw std::invalid_argument("no command has the name " + std::string(name));
    return {static_cast<std::size_t>(found - commands.begin()), arguments};
}

const std::vector<EditCommand>& editCommands() {
    static const std::vector<EditCommand> commands = [] {
        std::vector<EditCommand> result{
            {"move the caret", 12, moveCaret},
            {"move by a cluster", 4, moveByCluster},
            {"select in a paragraph", 8, selectInParagraph},
            {"select nearby", 10, selectNearby},
            {"select far", 2, selectFar},
            {"select cells", 6, selectCells},
            {"select everything", 2, selectEverything},
            {"move into an inline control", 5, moveIntoControl},
            {"type", 8, type},
            {"type keys", 5, typeKeys},
            {"input method", 2, replaceByInputMethod},
            {"input method beside a selection", 2, composeBesideSelection},
            {"backspace", 5, erase<DeleteUnit::GraphemeBefore>},
            {"delete", 3, erase<DeleteUnit::GraphemeAfter>},
            {"delete the word before", 2, erase<DeleteUnit::WordBefore>},
            {"delete the word after", 2, erase<DeleteUnit::WordAfter>},
            {"delete over a merged row", 7, deleteOverMergedRow},
            {"enter", 7, enter},
            {"format text", 5, formatText},
            {"format paragraphs", 4, formatParagraphs},
            {"style", 4, style},
            {"set list", 3, list},
            {"start list", 3, startNewList},
            {"list level", 7, changeLevel},
            {"start a multilevel list", 3, startMultilevelList},
            {"indent", 4, moveIndent},
            {"give a format", 4, giveFormat},
            {"tab stops", 3, changeTabs},
            {"copy", 5, copy},
            {"paste", 6, pasteHere},
            {"copy from another document", 5, copyElsewhere},
            {"paste from another document", 6, pasteFromElsewhere},
            {"insert a table", 3, makeTable},
            {"insert rows", 3, addRows},
            {"delete rows", 3, removeRows},
            {"insert columns", 3, addColumns},
            {"delete columns", 3, removeColumns},
            {"insert a field", 5, putField},
            {"update contents", 4, updateList},
            {"add a comment", 4, comment},
            {"reply to a comment", 4, reply},
            {"resolve a comment", 4, resolveThread},
            {"delete a comment", 4, removeComment},
            {"track changes", 3, switchTracking},
            {"change the author", 3, changeAuthor},
            {"undo", 5, undoSome},
            {"redo", 5, redoSome},
            {"save snapshot", 3,
             [](Session& session, const Choices& /*choices*/) { session.takeSnapshot(); }},
            {"mark saved", 4, [](Session& session, const Choices& /*choices*/) { session.markSaved(); }},
            {"wait", 2, pause},
        };
        std::ranges::move(layoutCommands(), std::back_inserter(result));
        std::ranges::move(findCommands(), std::back_inserter(result));
        return result;
    }();
    return commands;
}

} // namespace de::test::property
