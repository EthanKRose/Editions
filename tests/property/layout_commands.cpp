#include "core/commands/cell_borders.h"
#include "core/commands/images.h"
#include "core/commands/sections.h"
#include "core/commands/styles.h"
#include "core/commands/table_format.h"
#include "core/commands/tables.h"
#include "property/command_tools.h"
#include "support/build.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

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

// --- Sections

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
void breakSection(Session& session, const Choices& choices) {
    breakAt(
        session, choices, [](const EditContext& context) { return insertSectionBreak(context); },

        "a section can only end in the text of the body, not in a table or contents list");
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

} // namespace

std::vector<EditCommand> layoutCommands() {
    return {{"format a table", 3, formatTable},     {"format rows", 3, formatRows},
            {"format cells", 3, formatCells},       {"draw borders", 3, drawBorders},
            {"table width", 3, resizeTable},        {"column widths", 3, dragColumns},
            {"format sections", 3, formatSections}, {"page break", 3, breakPage},
            {"section break", 3, breakSection},     {"edit a header", 3, editHeader},
            {"link a header", 4, linkHeader},       {"even pages", 2, switchEvenPages},
            {"create a style", 3, addStyle},        {"change a style", 3, alterStyle},
            {"delete a style", 4, removeStyle},     {"insert an image", 3, addImage},
            {"resize an image", 3, scaleImage},     {"describe an image", 3, describeImage}};
}

} // namespace de::test::property
