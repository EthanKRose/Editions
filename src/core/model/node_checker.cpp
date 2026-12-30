#include "core/model/node_checker.h"

#include "core/text/legal_text.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <variant>

namespace de {

namespace {

// Whether the outermost block on one side is a paragraph, looking into containers. A null pointer counts as
// one, because it is reported as such. Recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6).
template <class Side> bool hasParagraphAt(Side side, const BlockList& blocks) {
    if (blocks.empty())
        return false;
    const Block& outermost = std::invoke(side, blocks);
    if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&outermost))
        return !*wrapper || hasParagraphAt(side, (*wrapper)->children);
    if (const auto* field = std::get_if<Ref<FieldBlock>>(&outermost))
        return !*field || hasParagraphAt(side, (*field)->children);
    return std::holds_alternative<Ref<Paragraph>>(outermost) || sameNode(outermost, Ref<Table>()) ||
           sameNode(outermost, Ref<OpaqueBlock>());
}

bool startsWithParagraph(const BlockList& blocks) { return hasParagraphAt(&BlockList::front, blocks); }
bool endsWithParagraph(const BlockList& blocks) { return hasParagraphAt(&BlockList::back, blocks); }

} // namespace

NodeChecker::NodeChecker(const Document& document) : document_(document) {
    if (document.numbering)
        for (const NumberingInstance& instance : document.numbering->instances)
            numbers_.insert(instance.id);
}

void NodeChecker::report(int invariant, BlockId block, std::string message) {
    violations_.push_back({invariant, block, std::move(message)});
}

template <class T>
const T* NodeChecker::required(const Ref<T>& pointer, BlockId block, std::string_view what) {
    if (!pointer)
        report(0, block, std::string(what) + " is missing");
    return pointer.get();
}

void NodeChecker::checkLegal(std::u16string_view text, BlockId block, std::string_view what) {
    if (legalText(text) != text)
        report(2, block, std::string(what) + " has characters that no document may hold");
}

// --- Blocks

void NodeChecker::check(const Paragraph& paragraph, bool sectionBreakAllowed) {
    const BlockId id = paragraph.id;
    checkContent(paragraph.text, paragraph.runs, paragraph.objects, id);
    checkParagraphProps(paragraph.props, id);
    if (const ParagraphProps* old = checkChange(paragraph.propsChange, id))
        checkNumber(*old, id);
    checkRunProps(paragraph.mark.props, id, "the mark's properties");
    checkMarks(paragraph.mark.marks, id);
    if (paragraph.mark.sectionBreak) {
        checkSection(*paragraph.mark.sectionBreak, id);
        if (!sectionBreakAllowed)
            report(3, id, "a section must not end here");
    }
}

void NodeChecker::check(const Table& table) {
    required(table.props, table.id, "the table's properties");
    checkChange(table.propsChange, table.id);
    checkGrid(table);
}

void NodeChecker::check(const Row& row) {
    required(row.props, row.id, "the row's properties");
    checkMarks(row.marks, row.id);
    checkChange(row.propsChange, row.id);
    checkShells(row.shells, row.id);
}

void NodeChecker::check(const Cell& cell) {
    required(cell.props, cell.id, "the cell's properties");
    checkMarks(cell.marks, cell.id);
    checkChange(cell.propsChange, cell.id);
    checkShells(cell.shells, cell.id);
    if (!endsWithParagraph(cell.children))
        report(1, cell.id, "the cell does not end with a paragraph");
}

void NodeChecker::check(const FieldBlock& block) {
    if (const FieldSpec* spec = required(block.field, block.id, "the field"))
        checkSpec(*spec, block.id);
    if (!startsWithParagraph(block.children) || !endsWithParagraph(block.children))
        report(1, block.id, "the field block does not start and end with a paragraph");
}

void NodeChecker::check(const Wrapper& wrapper) {
    checkXml(wrapper.shell, wrapper.id);
    if (!endsWithParagraph(wrapper.children))
        report(1, wrapper.id, "the wrapper does not end with a paragraph");
}

void NodeChecker::check(const OpaqueBlock& block) { checkXml(block.xml, block.id); }

void NodeChecker::check(const Story& story) {
    if (!endsWithParagraph(story.blocks))
        report(1, {}, "story " + std::to_string(story.id.value) + " does not end with a paragraph");
}

// Rule 5. Sums are 64-bit, so no span can overflow them.
void NodeChecker::checkGrid(const Table& table) {
    struct Place {
        std::uint64_t column, span;
        auto operator<=>(const Place&) const = default;
    };
    std::vector<Place> above; // the previous row's cells, from left to right
    for (const Ref<Row>& row : table.rows) {
        if (!row) {
            report(0, table.id, "a row is missing");
            above.clear();
            continue;
        }
        std::vector<Place> places;
        std::uint64_t column = row->props ? row->props->gridBefore.value_or(0) : 0;
        for (const Ref<Cell>& cell : row->cells) {
            if (!cell) {
                report(0, row->id, "a cell is missing");
                continue;
            }
            const CellProps& props = cell->props ? *cell->props : *emptyOf<CellProps>();
            const Place place{column, props.gridSpan.value_or(1)};
            if (place.span == 0)
                report(5, cell->id, "the cell spans no column");
            if (props.verticalMerge == VerticalMerge::Continue && !std::ranges::binary_search(above, place))
                report(5, cell->id, "the merged cell has no cell of the same span above it");
            places.push_back(place);
            column += place.span;
        }
        column += row->props ? row->props->gridAfter.value_or(0) : 0;
        if (column > table.grid.size())
            report(5, row->id, "the row is wider than the grid");
        above = std::move(places);
    }
}

// --- Inside a paragraph

// Rule 2, for a paragraph or a cached field result. Recurses with the nesting of fields, which importers cap
// (SPEC 8.6).
void NodeChecker::checkContent(const std::u16string& text, const std::vector<Run>& runs,
                               const std::vector<InlineObject>& objects, BlockId block) {
    std::size_t end = 0;
    bool ordered = true;
    bool splitsPair = false;
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const Run& run = runs[i];
        ordered = ordered && run.end > end;
        end = run.end;
        splitsPair = splitsPair || insideSurrogatePair(text, end);
        if (i > 0 && sameAttributes(runs[i - 1], run))
            report(2, block, "neighbouring runs are equal but not merged");
        checkRunProps(run.props, block, "a run's properties");
        checkMarks(run.marks, block);
        if (run.link) {
            checkLegal(run.link->url, block, "a link's target");
            checkLegal(run.link->anchor, block, "a link's bookmark");
            checkLegal(run.link->tooltip, block, "a link's tooltip");
        }
    }
    if (!ordered)
        report(2, block, "a run is empty or out of order");
    if (splitsPair)
        report(2, block, "a run ends inside a surrogate pair");
    if (end != text.size())
        report(2, block, "the runs do not end where the text ends");

    if (static_cast<std::size_t>(std::ranges::count(text, objectCharacter)) != objects.size())
        report(2, block, "the number of objects differs from the number of object characters");
    const std::u16string allowed = legalText(text); // it replaces object characters, which are fine here
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != allowed[i] && text[i] != objectCharacter) {
            report(2, block, "the text has characters that no document may hold");
            break;
        }
    }
    for (const InlineObject& each : objects) {
        std::visit(
            [&](const auto& pointer) {
                if (const auto* held = required(pointer, block, "an inline object"))
                    checkObject(*held, block);
            },
            each);
    }
}

void NodeChecker::checkObject(const Image& image, BlockId block) {
    checkLegal(image.altText, block, "the alternative text");
    if (image.original)
        checkXml(image.original, block);
}

void NodeChecker::checkObject(const Field& field, BlockId block) {
    checkSpec(field.spec, block);
    checkRunProps(field.props, block, "the field's properties");
    checkContent(field.cached.text, field.cached.runs, field.cached.objects, block);
}

void NodeChecker::checkObject(const NoteRef& note, BlockId block) {
    checkStoryId(note.story, StoryKind::Footnote, block, "a note");
}

void NodeChecker::checkNotes(const std::vector<InlineObject>& objects, BlockId block) {
    for (const InlineObject& object : objects) {
        if (const auto* note = std::get_if<Ref<NoteRef>>(&object); note && *note)
            checkObject(**note, block);
        else if (const auto* field = std::get_if<Ref<Field>>(&object); field && *field)
            checkNotes((*field)->cached.objects, block);
    }
}

void NodeChecker::checkObject(const OpaqueInline& inlineItem, BlockId block) {
    checkXml(inlineItem.xml, block);
}

// --- Shared by several nodes

void NodeChecker::checkXml(const Ref<OpaqueXml>& xml, BlockId block) {
    if (const OpaqueXml* held = required(xml, block, "the preserved XML")) {
        checkLegal(held->label, block, "the label of preserved XML");
        checkLegal(held->plainText, block, "the text of preserved XML");
    }
}

void NodeChecker::checkShells(const std::vector<Ref<OpaqueXml>>& shells, BlockId block) {
    for (const Ref<OpaqueXml>& shell : shells)
        checkXml(shell, block);
}

void NodeChecker::checkSpec(const FieldSpec& spec, BlockId block) {
    checkLegal(spec.instruction, block, "the field instruction");
    checkLegal(spec.target, block, "the field target");
}

void NodeChecker::checkRevision(const Ref<RevisionInfo>& info, BlockId block) {
    if (const RevisionInfo* held = required(info, block, "the author of a tracked change"))
        checkLegal(held->author, block, "the author of a tracked change");
}

template <class P> const P* NodeChecker::checkChange(const Ref<PropsChange<P>>& propsChange, BlockId block) {
    if (!propsChange)
        return nullptr;
    checkRevision(propsChange->info, block);
    return required(propsChange->old, block, "the old formatting of a tracked change");
}

void NodeChecker::checkMarks(const Ref<RevisionMarks>& marks, BlockId block) {
    if (!marks)
        return;
    if (marks->inserted)
        checkRevision(marks->inserted->info, block);
    if (marks->deleted)
        checkRevision(marks->deleted->info, block);
    if (const RunProps* old = checkChange(marks->formatted, block))
        checkFonts(*old, block);
}

void NodeChecker::checkFonts(const RunProps& props, BlockId block) {
    for (const auto* font :
         {&props.fontAscii, &props.fontHighAnsi, &props.fontEastAsia, &props.fontComplex, &props.symbolFont})
        if (*font)
            checkLegal(**font, block, "a font's name");
}

void NodeChecker::checkRunProps(const Ref<RunProps>& props, BlockId block, std::string_view what) {
    if (const RunProps* held = required(props, block, what))
        checkFonts(*held, block);
}

void NodeChecker::checkNumber(const ParagraphProps& props, BlockId block) {
    const NumId id = props.numbering.value_or(NumId{});
    if (id != NumId{} && !numbers_.contains(id))
        report(6, block, "numbering " + std::to_string(id.value) + " does not exist");
}

void NodeChecker::checkParagraphProps(const Ref<ParagraphProps>& props, BlockId block) {
    if (const ParagraphProps* held = required(props, block, "the paragraph's properties"))
        checkNumber(*held, block);
}

void NodeChecker::checkSection(const SectionProps& props, BlockId block) {
    for (const auto& header : {props.headerDefault, props.headerFirst, props.headerEven})
        if (header)
            checkStoryId(*header, StoryKind::Header, block, "a header");
    for (const auto& footer : {props.footerDefault, props.footerFirst, props.footerEven})
        if (footer)
            checkStoryId(*footer, StoryKind::Footer, block, "a footer");
    if (const SectionProps* old = checkChange(props.propsChange, block))
        checkSection(*old, block);
}

void NodeChecker::checkStoryId(StoryId id, StoryKind kind, BlockId block, std::string_view what) {
    const Ref<Story> found = document_.stories ? document_.stories->find(id) : nullptr;
    if (!found || found->kind != kind)
        report(6, block, "story " + std::to_string(id.value) + " does not exist as " + std::string(what));
}

bool NodeChecker::hasComment(CommentId id) const {
    return document_.comments && document_.comments->find(id);
}

// --- Document parts

void NodeChecker::checkStoryMap() {
    const StoryMap* map = required(document_.stories, {}, "the story map");
    if (!map)
        return;
    std::size_t bodies = 0;
    const Story* previous = nullptr;
    for (const Ref<Story>& each : map->all()) { // sorted by ID
        const Story* story = required(each, {}, "a story");
        if (!story)
            continue;
        bodies += story->kind == StoryKind::Body ? 1U : 0U;
        if (previous && previous->id == story->id)
            report(0, {}, "two stories have the ID " + std::to_string(story->id.value));
        previous = story;
    }
    if (bodies != 1)
        report(0, {}, "the document has " + std::to_string(bodies) + " bodies");
}

void NodeChecker::checkStyles() {
    const StyleSheet* sheet = required(document_.styles, {}, "the style sheet");
    if (!sheet)
        return;
    checkParagraphProps(sheet->defaultParagraph, {});
    checkRunProps(sheet->defaultRun, {}, "the default run properties");
    const auto formatting = [this](const auto& owner) { // a style or a part of one
        checkParagraphProps(owner.paragraph, {});
        checkRunProps(owner.run, {}, "a style's run properties");
        required(owner.table, {}, "a style's table properties");
        required(owner.row, {}, "a style's row properties");
        required(owner.cell, {}, "a style's cell properties");
    };
    std::unordered_set<std::string_view> seen;
    for (const Ref<Style>& each : sheet->styles) {
        if (const Style* style = required(each, {}, "a style")) {
            if (!seen.insert(style->id).second)
                report(0, {}, "two styles have the ID " + style->id);
            checkLegal(style->name, {}, "a style's name");
            formatting(*style);
            std::ranges::for_each(style->parts, formatting);
        }
    }
}

void NodeChecker::checkLevel(const NumberingLevel& level) {
    checkLegal(level.text, {}, "the label of a list level");
    checkParagraphProps(level.paragraph, {});
    checkRunProps(level.run, {}, "the label properties of a list level");
}

void NodeChecker::checkNumbering() {
    const Numbering* numbering = required(document_.numbering, {}, "the numbering");
    if (!numbering)
        return;
    std::unordered_set<AbstractNumId> abstracts;
    for (const AbstractNumbering& definition : numbering->abstracts) {
        if (!abstracts.insert(definition.id).second)
            report(0, {}, "two list definitions have the ID " + std::to_string(definition.id.value));
        for (const NumberingLevel& level : definition.levels)
            checkLevel(level);
    }
    std::unordered_set<NumId> seen;
    for (const NumberingInstance& instance : numbering->instances) {
        if (!seen.insert(instance.id).second)
            report(0, {}, "two lists have the ID " + std::to_string(instance.id.value));
        if (!abstracts.contains(instance.abstractId))
            report(6, {}, "list definition " + std::to_string(instance.abstractId.value) + " does not exist");
        for (const LevelOverride& changed : instance.overrides)
            if (changed.definition)
                checkLevel(*changed.definition);
    }
}

void NodeChecker::checkComments() {
    const CommentTable* table = required(document_.comments, {}, "the comment table");
    if (!table)
        return;
    std::unordered_set<CommentId> seen;
    for (const Comment& comment : table->all()) {
        if (!seen.insert(comment.id).second)
            report(0, {}, "two comments have the ID " + std::to_string(comment.id.value));
        checkLegal(comment.author, {}, "a comment's author");
        checkLegal(comment.initials, {}, "a comment's initials");
        checkStoryId(comment.story, StoryKind::Comment, {}, "a comment");
        if (comment.parent && !hasComment(*comment.parent))
            report(6, {}, "comment " + std::to_string(comment.parent->value) + " does not exist");
    }
}

void NodeChecker::checkSettings() { required(document_.settings, {}, "the settings"); }

void NodeChecker::checkFinalSection() {
    if (const SectionProps* props = required(document_.finalSection, {}, "the final section"))
        checkSection(*props, {});
}

void NodeChecker::checkAnchorTable() {
    const AnchorTable* table = required(document_.anchors, {}, "the anchor table");
    if (!table)
        return;
    const auto twin = std::ranges::adjacent_find(table->anchors(), {}, &Anchor::id); // sorted by ID
    if (twin != table->anchors().end())
        report(0, twin->start.block, "two anchors have the ID " + std::to_string(twin->id.value));
}

void NodeChecker::checkPayload(const AnchorRecord& record) {
    const BlockId block = record.anchor.start.block;
    const AnchorPayload* payload = required(record.payload, block, "an anchor's payload");
    if (!payload)
        return;
    checkLegal(payload->name, block, "a bookmark's name");
    const AnchorKind kind = record.anchor.kind;
    if (kind == AnchorKind::InlineWrapper || kind == AnchorKind::OpaqueRange || payload->xml)
        checkXml(payload->xml, block);
    if (kind == AnchorKind::CommentRange && !hasComment(payload->comment))
        report(6, block, "comment " + std::to_string(payload->comment.value) + " does not exist");
}

} // namespace de
