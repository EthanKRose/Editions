#include "core/commands/cell_borders.h"
#include "core/commands/draft.h"
#include "core/commands/images.h"
#include "core/commands/notes.h"
#include "core/commands/sections.h"
#include "core/commands/styles.h"
#include "core/commands/table_format.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "property/command_tools.h"
#include "support/build.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace de::test::property {

namespace {

// --- Tables

void formatTable(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, TablePropsPatch>> patches{
        {"centre", TablePropsPatch().set(&TableProps::alignment, Alignment::Center)},
        {"no alignment", TablePropsPatch().clear(&TableProps::alignment)},
        {"border", TablePropsPatch().set(&TableProps::borderTop, Border{BorderStyle::Double, 8, 0, {}})}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyTableProps(session.editor.context(), patch));
}

void formatRows(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, RowPropsPatch>> patches{
        {"header", RowPropsPatch().set(&RowProps::repeatAsHeader, true)},
        {"no header", RowPropsPatch().clear(&RowProps::repeatAsHeader)},
        {"in one piece", RowPropsPatch().set(&RowProps::cantSplit, true)}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyRowProps(session.editor.context(), patch));
}

void formatCells(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, CellPropsPatch>> patches{
        {"grey",
         CellPropsPatch().set(&CellProps::shading, Shading{ShadingPattern::Clear, 0, {}, {false, 0x808080}})},
        {"no shading", CellPropsPatch().clear(&CellProps::shading)},
        {"bottom", CellPropsPatch().set(&CellProps::verticalAlignment, VerticalAlignment::Bottom)}};
    selectInTable(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(2, patches.size()));
    session.note(name);
    session.run(applyCellProps(session.editor.context(), patch));
}

void drawBorders(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    AreaBorders borders;
    const Border line{choices.pick(2, 3) == 0 ? BorderStyle::None : BorderStyle::Double, 8, 0, {}};
    const std::size_t which = choices.pick(1, 3);
    if (which != 1)
        borders.top = borders.bottom = borders.start = borders.end = line;
    if (which != 0)
        borders.insideH = borders.insideV = line;
    session.run(applyBorders(session.editor.context(), borders));
}

// Not tracked, unlike the rest of a table's formatting: rejecting never touches widths.
void resizeTable(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const TableWidth width{WidthKind::Percent, static_cast<Emu>(1000 * (1 + choices.pick(2, 5)))};
    session.run(applyTableProps(session.editor.context(), TablePropsPatch().set(&TableProps::width, width)));
}

void dragColumns(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const EditContext context = session.editor.context();
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return;
    std::vector<Emu> widths(area->table->grid.size());
    for (Emu& width : widths)
        width = fromPoints(static_cast<double>(1 + choices.pick(2, 200)));
    session.run(setColumnWidths(context, widths));
}

// The letters of the document, in no order.
std::map<char16_t, std::size_t> lettersIn(const Document& document) {
    std::map<char16_t, std::size_t> result;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            for (const char16_t unit : paragraph->text)
                ++result[unit];
    return result;
}

// The number of each paragraph, in reading order.
std::map<BlockId, std::size_t> numbersIn(const Document& document) {
    std::map<BlockId, std::size_t> result;
    for (const StoryText& text : storyTexts(document))
        for (const Paragraph* paragraph : text.paragraphs)
            result.emplace(paragraph->id, result.size());
    return result;
}

// No anchor goes. Two cells can change places. An anchor whose ends have done so has all paragraphs that it
// touched, and any other one stays where it was, but an end in a cell that went is in the merged one now, in
// which the caret is.
void checkAnchorsOfMerge(Session& session, const Document& old) {
    const Document& now = session.editor.document();
    const std::map<BlockId, std::size_t> before = numbersIn(old);
    const std::map<BlockId, std::size_t> after = numbersIn(now);
    // The cells around a paragraph, from the inside.
    const auto cellsAround = [&now](BlockId paragraph) {
        std::vector<BlockId> result;
        if (const std::optional<BlockPath> path = findNode(now, paragraph))
            for (const BlockPath::Level& level : path->levels)
                if (const auto* cell = std::get_if<Ref<Cell>>(&level.node))
                    result.push_back((*cell)->id);
        return result;
    };
    const BlockId merged = cellsAround(session.editor.selection().head.block).front();
    for (const Anchor& anchor : old.anchors->anchors()) {
        const std::optional<AnchorRecord> record = now.anchors->find(anchor.id);
        if (!record) {
            session.fail("merging cells removed an anchor: " + std::to_string(anchor.id.value));
            continue;
        }
        const Anchor& kept = record->anchor;
        const auto isRight = [&](Position was, Position is) {
            return after.contains(was.block) ? is == was
                                             : std::ranges::count(cellsAround(is.block), merged) == 1;
        };
        const auto first = after.find(anchor.start.block), last = after.find(anchor.end.block);
        const bool isReversed = first != after.end() && last != after.end() && first->second > last->second;
        if (!isReversed && isRight(anchor.start, kept.start) && isRight(anchor.end, kept.end))
            continue;
        if (kept.start.offset != 0 || kept.end.offset != findParagraph(now, kept.end.block)->text.size())
            session.fail("merging cells moved an anchor off its text: " + std::to_string(anchor.id.value));
        for (const auto& [id, number] : before)
            if (number >= before.at(anchor.start.block) && number <= before.at(anchor.end.block) &&
                after.contains(id) &&
                (after.at(id) < after.at(kept.start.block) || after.at(id) > after.at(kept.end.block)))
                session.fail("an anchor lost a paragraph when cells were merged: " +
                             std::to_string(anchor.id.value));
    }
}

void joinCells(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const Document old = session.editor.document();
    const auto before = lettersIn(old);
    session.run(
        mergeCells(session.editor.context()),
        {{"select several cells of a table to merge them",
          "a row has no cell there, so that these cells cannot be one",
          "the first of these cells is inserted or deleted, and others are not: accept or reject that "
          "first",
          "a field goes on from one of these cells to another place, and would be cut"},
         false});
    if (lettersIn(session.editor.document()) != before)
        session.fail("merging cells changed the text");
    if (session.editor.document() != old)
        checkAnchorsOfMerge(session, old);
}

void divideCell(Session& session, const Choices& choices) {
    selectInTable(session, choices);
    const std::size_t rows = 1 + choices.pick(1, 3);
    const std::size_t columns =
        sizeOf(session.editor.document()) > largestDocument ? 1 : 1 + choices.pick(2, 3);
    session.note(std::to_string(rows) + " by " + std::to_string(columns));
    const auto before = lettersIn(session.editor.document());
    session.run(
        splitCell(session.editor.context(), rows, columns),
        {{"put the caret into one cell of a table to split it", "the cell is too narrow for so many columns"},
         false});
    if (lettersIn(session.editor.document()) != before)
        session.fail("splitting a cell changed the text");
}

// --- Sections

void setColumnsOfSections(Session& session, const Choices& choices) {
    static const std::vector<SectionColumns> looks{
        {2, {}, false, {}},
        {1, {}, false, {}},
        {3, fromPoints(6), true, {}},
        {1, {}, false, {{fromPoints(100), fromPoints(10)}, {fromPoints(60), 0}}}};
    if (choices.pick(1, 2) == 1)
        selectNearby(session, choices);
    const std::size_t section = choices.pick(2, 6);
    session.run(setColumns(session.editor.context(), looks.at(choices.pick(0, looks.size())),
                           choices.pick(0, 3) == 2 ? SectionScope::Document : SectionScope::Selected,
                           section < 3 ? std::optional(section) : std::nullopt),
                {{"the columns do not fit between the margins, or are narrower than half an inch"}, false});
}

void formatSections(Session& session, const Choices& choices) {
    static const std::vector<std::pair<std::string, SectionPropsPatch>> patches{
        {"width", SectionPropsPatch().set(&SectionProps::pageWidth, fromPoints(400))},
        {"no width", SectionPropsPatch().clear(&SectionProps::pageWidth)},
        {"first page", SectionPropsPatch().set(&SectionProps::differentFirstPage, true)},
        {"other story", SectionPropsPatch() // which this does not change
                            .set(&SectionProps::columnCount, 2U)
                            .set(&SectionProps::headerDefault, StoryId{1})}};
    if (choices.pick(1, 2) == 1)
        selectNearby(session, choices);
    const auto& [name, patch] = patches.at(choices.pick(0, patches.size()));
    const bool isAll = choices.pick(0, 3) == 2;
    session.note(name + (isAll ? " of all" : ""));
    const std::size_t section = choices.pick(2, 6); // or the selected ones, or none
    session.run(applySectionProps(session.editor.context(), patch,
                                  isAll ? SectionScope::Document : SectionScope::Selected,
                                  section < 3 ? std::optional(section) : std::nullopt));
}

// Often in the body, where alone it works.
template <class Command>
void breakAt(Session& session, const Choices& choices, const Command& command, std::string_view error) {
    if (choices.pick(0, 3) > 0)
        moveCaret(session, choices);
    const Selection& selection = session.editor.selection();
    session.run(command(session.editor.context()), // a page break can replace one like it
                {{error, "a section cannot end inside an inline content control"},
                 selection.anchor != selection.head});
}
void breakPage(Session& session, const Choices& choices) {
    breakAt(session, choices, insertPageBreak, "a page can only end in the text of the body, not in a table");
}
void breakColumn(Session& session, const Choices& choices) {
    breakAt(session, choices, insertColumnBreak,
            "a column can only end in the text of the body, not in a table");
}
void breakSection(Session& session, const Choices& choices) {
    static constexpr std::array starts{SectionStart::NextPage, SectionStart::Continuous,
                                       SectionStart::EvenPage, SectionStart::OddPage};
    const SectionStart start = starts.at(choices.pick(2, starts.size()));
    breakAt(
        session, choices, [start](const EditContext& context) { return insertSectionBreak(context, start); },
        "a section can only end in the text of the body, not in a table or contents list");
}

// --- Notes

// Mostly in the body, where alone it works.
void addFootnote(Session& session, const Choices& choices) {
    if (sizeOf(session.editor.document()) > largestDocument) {
        session.note("too large");
        return;
    }
    if (choices.pick(0, 3) > 0)
        moveCaret(session, choices);
    session.run(insertFootnote(session.editor.context()),
                {{"a footnote can only be in the text of the body, not in a header, footer, note or comment"},
                 false});
}

// Mostly from its reference or from inside it.
void removeFootnote(Session& session, const Choices& choices) {
    std::vector<Position> all;
    for (const StoryText& text : storyTexts(session.editor.document())) {
        if (text.story->kind != StoryKind::Footnote)
            continue;
        const Position inside{text.paragraphs.back()->id, 0};
        const std::optional<Position> reference = referenceTo(session.editor.document(), text.story->id);
        all.push_back(reference && choices.pick(1, 2) == 0 ? *reference : inside);
    }
    if (!all.empty() && choices.pick(0, 10) < 9) {
        const Position chosen = all.at(choices.pick(0, all.size()));
        session.select({chosen, chosen});
    }
    session.run(deleteFootnote(session.editor.context()), {{"there is no footnote here"}, false});
}

// --- Headers and footers

struct Place {
    std::size_t section = 0;
    StoryKind kind = StoryKind::Header;
    PagePart part = PagePart::Default;
};
// Mostly the header of all pages.
Place choosePlace(Session& session, const Choices& choices) {
    Place result;
    result.section = choices.pick(0, sectionsOf(session.editor.document()).size());
    if (choices.pick(1, 3) == 2)
        result.kind = StoryKind::Footer;
    if (choices.pick(1, 3) == 2)
        result.part = choices.pick(1, 2) == 0 ? PagePart::First : PagePart::Even;
    session.note("section " + std::to_string(result.section) +
                 (result.kind == StoryKind::Header ? " header " : " footer ") +
                 std::to_string(static_cast<int>(result.part)));
    return result;
}

void editHeader(Session& session, const Choices& choices) {
    if (sizeOf(session.editor.document()) > largestDocument) {
        session.note("too large");
        return;
    }
    const auto [section, kind, part] = choosePlace(session, choices);
    const Result<HeaderFooterEdit> result = editHeaderFooter(session.editor.context(), section, kind, part);
    if (!result) {
        session.fail(result.error().message);
        return;
    }
    const std::optional<StoryId> before = headerFooterOf(session.editor.document(), section, kind, part);
    const std::size_t count = sectionsOf(session.editor.document()).size();
    std::vector<bool> linked;
    for (std::size_t i = section + 1; i < count; ++i)
        linked.push_back(isLinkedToPrevious(session.editor.document(), i, kind, part));
    if (result.value().transaction.steps.empty()) // the section has its own story
        session.select(result.value().transaction.selectionAfter.value_or(Selection{}));
    else
        session.run(result.value().transaction);
    const Document& after = session.editor.document();
    if (headerFooterOf(after, section, kind, part) != result.value().story ||
        isLinkedToPrevious(after, section, kind, part))
        session.fail("the section does not have a story of its own");
    if (section > 0 && !linked.empty() && before && !after.stories->find(*before))
        session.fail("the story of the section before is gone");
    for (std::size_t i = section + 1; i < count; ++i)
        if (isLinkedToPrevious(after, i, kind, part) != linked.at(i - section - 1))
            session.fail("another section is linked, or is not any more");
}

// Mostly one that the section has itself.
void linkHeader(Session& session, const Choices& choices) {
    std::vector<Place> own;
    const Document& before = session.editor.document();
    for (std::size_t i = 0; i < sectionsOf(before).size(); ++i)
        for (const StoryKind kind : {StoryKind::Header, StoryKind::Footer})
            for (const PagePart part : {PagePart::Default, PagePart::First, PagePart::Even})
                if (headerFooterOf(before, i, kind, part) && !isLinkedToPrevious(before, i, kind, part))
                    own.push_back({i, kind, part});
    const bool isOwn = !own.empty() && choices.pick(2, 5) > 0;
    const auto [section, kind, part] =
        isOwn ? own.at(choices.pick(0, own.size())) : choosePlace(session, choices);
    session.run(linkHeaderFooter(session.editor.context(), section, kind, part));
    const Document& after = session.editor.document();
    const std::optional<StoryId> wanted =
        section == 0 ? std::nullopt : headerFooterOf(after, section - 1, kind, part);
    if (!session.problem() && headerFooterOf(after, section, kind, part) != wanted)
        session.fail("the section does not show what the one before it does");
}

void switchEvenPages(Session& session, const Choices& /*choices*/) {
    session.run(setEvenAndOddHeaders(session.editor.context(),
                                     !session.editor.document().settings->evenAndOddHeaders));
}

// --- Styles

// A look, and relations to styles of the document, or to one that is not there.
void giveChanges(Style& style, const Document& document, const Choices& choices) {
    const std::vector<Ref<Style>>& styles = document.styles->styles;
    const auto choose = [&]() -> std::optional<StyleId> {
        const std::size_t chosen = choices.pick(1, styles.size() + 2);
        if (chosen == styles.size())
            return "NoSuchStyle";
        return chosen > styles.size() ? std::nullopt : std::optional(styles[chosen]->id);
    };
    style.run = ref(only(&RunProps::size, fromPoints(static_cast<double>(8 + choices.pick(2, 5)))));
    if (choices.pick(2, 2) == 1)
        style.basedOn = choose();
    if (choices.pick(2, 4) == 3)
        style.next = choose();
}
Allowed unlessWrong() {
    return {{"there is another style with this name", "there is no such style to be based on",
             "a style cannot be based on itself", "there is no such style for the next paragraph",
             "the next styles lead back to this one", "a built-in style keeps its name"},
            false};
}

void addStyle(Session& session, const Choices& choices) {
    Style style;
    style.kind = choices.pick(0, 3) == 2 ? StyleKind::Character : StyleKind::Paragraph;
    style.name = u"New " + std::u16string(1, static_cast<char16_t>(u'a' + choices.pick(0, 6)));
    giveChanges(style, session.editor.document(), choices);
    session.run(createStyle(session.editor.context(), style), unlessWrong());
}

void alterStyle(Session& session, const Choices& choices) {
    const std::vector<Ref<Style>>& styles = session.editor.document().styles->styles;
    Style style = *styles.at(choices.pick(0, styles.size()));
    session.note(style.id);
    giveChanges(style, session.editor.document(), choices);
    if (choices.pick(0, 3) == 2)
        style.name += u'x';
    session.run(changeStyle(session.editor.context(), style), unlessWrong());
}

// Mostly one that can be deleted.
void removeStyle(Session& session, const Choices& choices) {
    const std::vector<Ref<Style>>& styles = session.editor.document().styles->styles;
    std::vector<StyleId> custom;
    for (const Ref<Style>& each : styles)
        if (each->custom)
            custom.push_back(each->id);
    const StyleId id = custom.empty() || choices.pick(1, 5) == 4
                           ? styles.at(choices.pick(0, styles.size()))->id
                           : custom.at(choices.pick(0, custom.size()));
    session.note(id);
    session.run(deleteStyle(session.editor.context(), id), {{"a built-in style cannot be deleted"}, false});
    if (session.problem() || !(std::ranges::find(custom, id) != custom.end()))
        return;
    for (const StoryText& text : storyTexts(session.editor.document()))
        for (const Paragraph* paragraph : text.paragraphs)
            if (paragraph->props->style == id || std::ranges::any_of(paragraph->runs, [&id](const Run& run) {
                    return run.props->style == id;
                }))
                session.fail("a deleted style is still used");
}

// --- Pictures

void addImage(Session& session, const Choices& choices) {
    Image image;
    image.blob = Blob({std::byte{1}, static_cast<std::byte>(choices.pick(0, 3))});
    image.pixelWidth = choices.pick(1, 8) == 7 ? 200'000'000 : 10;
    image.pixelHeight = 10;
    image.width = image.height = fromPoints(10);
    const Selection& selection = session.editor.selection();
    session.run(insertImage(session.editor.context(), image),
                {{"pixels of an image: at most 100000000"}, selection.anchor != selection.head});
}

// Nearly always, if there is one.
void selectImage(Session& session, const Choices& choices) {
    std::vector<Selection> all;
    for (const StoryText& text : storyTexts(session.editor.document()))
        for (const Paragraph* paragraph : text.paragraphs)
            for (std::uint32_t i = 0; i < paragraph->text.size(); ++i) {
                const Selection each{{paragraph->id, i}, {paragraph->id, i + 1}};
                if (paragraph->text[i] == objectCharacter && selectedImage(session.editor.document(), each))
                    all.push_back(each);
            }
    if (!all.empty() && choices.pick(0, 10) < 9)
        session.select(all.at(choices.pick(0, all.size())));
}
void scaleImage(Session& session, const Choices& choices) {
    selectImage(session, choices);
    const Emu width = fromPoints(static_cast<double>(1 + choices.pick(1, 100)));
    session.run(resizeImage(session.editor.context(), width, fromPoints(30)));
}
void describeImage(Session& session, const Choices& choices) {
    selectImage(session, choices);
    session.run(setImageText(session.editor.context(), choices.pick(1, 2) == 0 ? u"cat" : u""));
}

// Into the line, onto the page, or before and behind others there.
void layOutImage(Session& session, const Choices& choices) {
    static constexpr std::array wraps{WrapMode::Square,       WrapMode::Tight,   WrapMode::Through,
                                      WrapMode::TopAndBottom, WrapMode::InFront, WrapMode::Behind};
    static constexpr std::array moves{StackMove::ToFront, StackMove::Forward, StackMove::Backward,
                                      StackMove::ToBack};
    selectImage(session, choices);
    const EditContext context = session.editor.context();
    const Allowed allowed{{"no picture is selected", "a picture in a note or a comment stays in the line",
                           "a picture in the line has no other in front of it or behind it"},
                          false};
    const std::size_t kind = choices.pick(1, 7);
    if (kind == 0) {
        session.run(setImageLayout(context, {}), allowed);
    } else if (kind < 3) {
        session.run(orderImage(context, moves.at(choices.pick(2, moves.size()))), allowed);
    } else {
        const auto place =
            kind == 3 ? std::optional(ImagePlace{fromPoints(5), -fromPoints(3)}) : std::nullopt;
        session.run(wrapImage(context, wraps.at(choices.pick(2, wraps.size())), place), allowed);
    }
}

} // namespace

std::vector<EditCommand> layoutCommands() {
    return {{"format a table", 3, formatTable},      {"format rows", 3, formatRows},
            {"format cells", 3, formatCells},        {"draw borders", 3, drawBorders},
            {"table width", 3, resizeTable},         {"column widths", 3, dragColumns},
            {"format sections", 3, formatSections},  {"page break", 3, breakPage},
            {"section break", 3, breakSection},      {"edit a header", 3, editHeader},
            {"link a header", 4, linkHeader},        {"even pages", 2, switchEvenPages},
            {"create a style", 3, addStyle},         {"change a style", 3, alterStyle},
            {"delete a style", 4, removeStyle},      {"insert an image", 3, addImage},
            {"resize an image", 3, scaleImage},      {"describe an image", 3, describeImage},
            {"lay out an image", 4, layOutImage},    {"merge cells", 4, joinCells},
            {"split a cell", 4, divideCell},         {"set columns", 3, setColumnsOfSections},
            {"column break", 3, breakColumn},        {"insert a footnote", 3, addFootnote},
            {"delete a footnote", 4, removeFootnote}};
}

} // namespace de::test::property
