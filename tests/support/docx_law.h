#pragma once

#include "core/model/document.h"
#include "io/base/unicode.h"
#include "io/docx/part_writing.h"
#include "io/docx/word_names.h"
#include "support/build.h"
#include "support/docx_file.h"
#include "support/xml.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// For the law that a document that was written and read again is the same.
namespace de::test::docx_law {

// Goes through all nodes of a list of blocks and gives the changed ones back.
struct Changes {
    std::function<void(Paragraph&)> paragraph = [](Paragraph&) {};
    std::function<void(Cell&)> cell = [](Cell&) {};
    std::function<void(Row&)> row = [](Row&) {};
    std::function<void(Table&)> table = [](Table&) {};
    std::function<void(std::vector<Block>&)> list = [](std::vector<Block>&) {}; // before what is in it
    std::function<void(Ref<OpaqueXml>&)> xml = [](Ref<OpaqueXml>&) {};
    std::function<void(FieldBlock&)> contents = [](FieldBlock&) {};
    std::function<BlockId(BlockId)> id = [](BlockId old) { return old; };
};

inline BlockList changed(const BlockList& old, const Changes& changes) {
    std::vector<Block> all(old.begin(), old.end());
    changes.list(all);
    for (Block& item : all)
        item = std::visit(
            [&](const auto& held) -> Block {
                auto node = *held;
                using Node = decltype(node);
                node.id = changes.id(node.id);
                if constexpr (std::is_same_v<Node, Paragraph>) {
                    changes.paragraph(node);
                } else if constexpr (std::is_same_v<Node, Table>) {
                    changes.table(node);
                    for (Ref<Row>& each : node.rows) {
                        Row line = *each;
                        line.id = changes.id(line.id);
                        changes.row(line);
                        for (Ref<OpaqueXml>& shell : line.shells)
                            changes.xml(shell);
                        for (Ref<Cell>& inside : line.cells) {
                            Cell box = *inside;
                            box.id = changes.id(box.id);
                            changes.cell(box);
                            for (Ref<OpaqueXml>& shell : box.shells)
                                changes.xml(shell);
                            box.children = changed(box.children, changes);
                            inside = ref(std::move(box));
                        }
                        each = ref(std::move(line));
                    }
                } else if constexpr (std::is_same_v<Node, OpaqueBlock>) {
                    changes.xml(node.xml);
                } else {
                    if constexpr (std::is_same_v<Node, Wrapper>)
                        changes.xml(node.shell);
                    else
                        changes.contents(node);
                    node.children = changed(node.children, changes);
                }
                return ref(std::move(node));
            },
            item);
    return BlockList(all);
}

inline Document changed(Document document, const Changes& changes) {
    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& each : *document.stories) {
        Story flow = *each;
        flow.blocks = changed(flow.blocks, changes);
        stories.push_back(ref(std::move(flow)));
    }
    document.stories = ref(StoryMap(std::move(stories)));
    return document;
}

// ---- What a file can say ----

// A random document of the property tests with values that a .docx file can hold: whole twips, XML that is
// some, and what SPEC 8.2 says that a save changes already changed.
class Savable {
public:
    // Fields in pieces can be read as others than they were, for example if all of one is in a paragraph.
    explicit Savable(bool keepsMarkers) : keepsMarkers_(keepsMarkers) {}

    Document of(Document document) {
        for (const Ref<Story>& flow : *document.stories)
            (void)test::docx_law::changed(flow->blocks, [this] {
                Changes find;
                find.contents = [this](FieldBlock& item) { // its paragraphs come next
                    const PairId pair{1'000'000 + item.id.value};
                    add(pair, MarkerRole::FieldBegin);
                    ends_.emplace_back(lastIn(item.children), pair);
                };
                find.paragraph = [this](Paragraph& paragraph) {
                    note(paragraph.mark.marks);
                    for (const Run& run : paragraph.runs)
                        note(run.marks);
                    for (const InlineObject& object : paragraph.objects)
                        if (const auto* marker = std::get_if<Ref<OpaqueInline>>(&object);
                            marker && keepsMarkers_)
                            add((*marker)->pair, (*marker)->role);
                    for (; !ends_.empty() && ends_.back().first == paragraph.id; ends_.pop_back())
                        add(ends_.back().second, MarkerRole::FieldEnd);
                };
                return find;
            }());
        for (const Anchor& each : document.anchors->anchors())
            if (each.kind == AnchorKind::InlineWrapper && each.start != each.end)
                controlsIn_[each.start.block].push_back(each);
        findPairs();
        Changes changes;
        changes.list = [this](std::vector<Block>& list) { arrange(list); };
        changes.paragraph = [this](Paragraph& paragraph) { change(paragraph); };
        changes.table = [](Table& grid) {
            for (Emu& width : grid.grid)
                width -= width % 635;
            TableProps props = *grid.props;
            wholeWidth(props.width);
            grid.props = ref(std::move(props));
            if (grid.propsChange) {
                TableProps old = *grid.propsChange->old;
                wholeWidth(old.width);
                grid.propsChange = ref(PropsChange<TableProps>{grid.propsChange->info, ref(old)});
            }
        };
        changes.row = [this](Row& line) {
            RowProps props = *line.props;
            wholeWidth(props.widthBefore);
            wholeWidth(props.widthAfter);
            line.props = ref(std::move(props));
            line.marks = plain(line.marks, false);
            if (line.propsChange) {
                RowProps old = *line.propsChange->old;
                old.gridBefore = line.props->gridBefore;
                old.gridAfter = line.props->gridAfter;
                wholeWidth(old.widthBefore);
                wholeWidth(old.widthAfter);
                line.propsChange = ref(PropsChange<RowProps>{line.propsChange->info, ref(old)});
            }
        };
        changes.cell = [this](Cell& box) {
            CellProps props = *box.props;
            wholeWidth(props.width);
            box.props = ref(std::move(props));
            box.marks = plain(box.marks, false);
            if (box.marks && box.marks->deleted && box.marks->inserted)
                box.marks = ref(RevisionMarks{{}, box.marks->deleted, {}});
            if (box.propsChange) {
                CellProps old = *box.propsChange->old;
                old.gridSpan = box.props->gridSpan;
                old.verticalMerge = box.props->verticalMerge;
                wholeWidth(old.width);
                box.propsChange = ref(PropsChange<CellProps>{box.propsChange->info, ref(old)});
            }
        };
        changes.xml = [this](Ref<OpaqueXml>& xml) { xml = control(xml); };
        document = test::docx_law::changed(std::move(document), changes);
        StyleSheet sheet = *document.styles; // the style of a contents list has a tab at the edge of the text
        for (Ref<Style>& each : sheet.styles) {
            ParagraphProps props = *each->paragraph;
            if (!props.tabs)
                continue;
            for (TabStop& stop : *props.tabs)
                stop.position -= stop.position % 635;
            Style style = *each;
            style.paragraph = ref(std::move(props));
            each = ref(std::move(style));
        }
        document.styles = ref(std::move(sheet));
        std::vector<Ref<Story>> stories; // a new note gets the look of its number in the file
        for (Ref<Story> each : *document.stories) {
            if (each->kind == StoryKind::Footnote) {
                Story note = *each;
                note.numberLook = note.hasNumber ? ref(bold()) : nullptr;
                each = ref(std::move(note));
            }
            stories.push_back(std::move(each));
        }
        document.stories = ref(StoryMap(std::move(stories)));

        std::vector<AnchorRecord> anchors;
        std::set<CommentId> known;
        for (std::size_t i = 0; i < document.anchors->size(); ++i) {
            AnchorRecord record = document.anchors->at(i);
            AnchorPayload payload = *record.payload;
            if (record.anchor.kind == AnchorKind::CommentRange && !known.insert(payload.comment).second)
                continue; // a file can say one place for each
            const std::string number = std::to_string(record.anchor.id.value);
            if (record.anchor.kind == AnchorKind::InlineWrapper) {
                payload.xml = xmlOf("<w:sdt><w:sdtPr><w:tag w:val=\"" + number +
                                    "\"/></w:sdtPr><w:sdtContent/></w:sdt>");
            } else if (record.anchor.kind == AnchorKind::OpaqueRange) {
                payload.xml = xmlOf("<w:permStart w:id=\"" + number + "\" w:edGrp=\"everyone\"/>");
                payload.unknown.elements = {*xmlOf("<w:permEnd w:id=\"" + number + "\"/>")};
            }
            record.payload = ref(std::move(payload));
            anchors.push_back(std::move(record));
        }
        document.anchors = ref(AnchorTable(std::move(anchors)));
        return document;
    }

private:
    static Ref<OpaqueXml> xmlOf(std::string text) {
        return ref(OpaqueXml{std::move(text), {{"w", std::string(wordUri)}}, {}, {}, {}});
    }
    // One new control for each old one, so that neighbours still share theirs.
    Ref<OpaqueXml> control(const Ref<OpaqueXml>& old) {
        if (old->xml.starts_with("<w:alt")) // done already
            return old;
        if (old->xml.empty()) // of a Wrapper
            return xmlOf("<w:sdt><w:sdtPr/><w:sdtContent/></w:sdt>");
        return controls_
            .try_emplace(old.get(),
                         xmlOf("<w:sdt><w:sdtPr><w:tag w:val=\"shared\"/></w:sdtPr><w:sdtContent/></w:sdt>"))
            .first->second;
    }

    void note(const Ref<RevisionMarks>& marks) {
        if (marks && marks->inserted && marks->inserted->move)
            to_.insert(*marks->inserted->move);
        if (marks && marks->deleted && marks->deleted->move)
            from_.insert(*marks->deleted->move);
    }

    // Without moves of which there is only one half.
    Ref<RevisionMarks> plain(const Ref<RevisionMarks>& marks, bool mayMove = true) const {
        if (!marks || (!marks->inserted && !marks->deleted && !marks->formatted))
            return nullptr;
        RevisionMarks result = *marks;
        for (auto* const each : {&result.inserted, &result.deleted})
            if (*each && (*each)->move &&
                (!mayMove || !to_.contains(*(*each)->move) || !from_.contains(*(*each)->move)))
                (*each)->move.reset();
        if (result.formatted)
            result.formatted = whole(result.formatted);
        return ref(std::move(result));
    }

    static bool isList(PairId pair) { return pair.value >= 1'000'000; }
    void add(PairId pair, MarkerRole role) { markers_.emplace_back(pair, role); }

    static BlockId lastIn(const BlockList& list) {
        const Block& last = list.at(list.size() - 1);
        if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&last))
            return lastIn((*wrapper)->children);
        if (const auto* contents = std::get_if<Ref<FieldBlock>>(&last))
            return lastIn((*contents)->children);
        return blockId(last);
    }

    // The fields that are whole and do not cross each other or a contents list: no file says the others.
    void findPairs() {
        for (bool isDone = false; !isDone;) {
            isDone = true;
            std::vector<PairId> open;
            wholePairs_.clear();
            std::set<PairId> bad;
            for (const auto& [pair, role] : markers_) {
                if (role == MarkerRole::FieldBegin)
                    open.push_back(pair);
                else if (const auto begin = std::ranges::find(open, pair); begin == open.end())
                    bad.insert(pair);
                else if (open.back() != pair) // not the other one: that can be a contents list, which stays
                    bad.insert(isList(pair) ? open.back() : pair);
                else if (role == MarkerRole::FieldEnd) {
                    open.pop_back();
                    wholePairs_.insert(pair);
                }
            }
            std::ranges::copy_if(open, std::inserter(bad, bad.end()),
                                 [](PairId each) { return !isList(each); });
            if (!bad.empty()) {
                isDone = false;
                std::erase_if(markers_, [&](const auto& each) { return bad.contains(each.first); });
            }
        }
    }

    static Paragraph empty() {
        Paragraph result;
        result.id = {nextId()++};
        return result;
    }
    static std::uint64_t& nextId() {
        static std::uint64_t next = 10'000'000;
        return next;
    }

    void arrange(std::vector<Block>& list) {
        std::vector<Block> result;
        for (Block& item : list) {
            const auto* const grid = std::get_if<Ref<Table>>(&item);
            if (grid && (*grid)->rows.empty())
                continue;
            if (grid && !result.empty() && std::holds_alternative<Ref<Table>>(result.back()))
                result.emplace_back(ref(empty()));
            if (const auto* const contents = std::get_if<Ref<FieldBlock>>(&item)) {
                // The field starts and ends in a paragraph that is directly in it.
                FieldBlock node = **contents;
                std::vector<Block> inside(node.children.begin(), node.children.end());
                if (!std::holds_alternative<Ref<Paragraph>>(inside.front()))
                    inside.insert(inside.begin(), ref(empty()));
                if (!std::holds_alternative<Ref<Paragraph>>(inside.back())) {
                    Changes unbroken; // only the last paragraph of all may end a section
                    unbroken.paragraph = [](Paragraph& each) { each.mark.sectionBreak = nullptr; };
                    const BlockList rest = changed(BlockList(inside), unbroken);
                    inside.assign(rest.begin(), rest.end());
                    inside.emplace_back(ref(empty()));
                }
                node.children = BlockList(inside);
                item = ref(std::move(node));
            }
            if (std::holds_alternative<Ref<OpaqueBlock>>(item))
                item = ref(OpaqueBlock{blockId(item), xmlOf("<w:altChunk w:x=\"1\"/>")});
            result.push_back(std::move(item));
        }
        list = std::move(result);
    }

    // A length that the format can write and that is in its range.
    static Emu whole(Emu value, Emu unit, Emu least = 0) {
        return value % unit == 0 ? value : (least + value % 1000) * unit;
    }

    // Commands share out widths to one unit.
    static void wholeWidth(std::optional<TableWidth>& width) {
        if (width && width->kind == WidthKind::Length)
            width->value -= width->value % 635;
    }

    static Ref<RunProps> whole(const Ref<RunProps>& props) {
        RunProps result = *props;
        if (result.size)
            result.size = whole(*result.size, 6350, 2);
        return ref(std::move(result));
    }
    static Ref<ParagraphProps> whole(const Ref<ParagraphProps>& props) {
        ParagraphProps result = *props;
        if (result.spaceBefore)
            result.spaceBefore = whole(*result.spaceBefore, 635);
        return ref(std::move(result));
    }
    static Ref<SectionProps> whole(const Ref<SectionProps>& props) {
        SectionProps result = *props;
        if (result.pageWidth)
            result.pageWidth = whole(*result.pageWidth, 635, 2000);
        if (result.propsChange)
            result.propsChange = whole(result.propsChange);
        return ref(std::move(result));
    }
    // A place is given by an alignment or a distance, from what there is in that direction. Only text beside
    // a picture has a side.
    static FloatLayout whole(FloatLayout layout) {
        FloatPosition &across = layout.horizontal, &down = layout.vertical;
        if (across.origin == FloatOrigin::Paragraph || across.origin == FloatOrigin::Line)
            across.origin = FloatOrigin::Column;
        if (down.origin == FloatOrigin::Column || down.origin == FloatOrigin::Character)
            down.origin = FloatOrigin::Paragraph;
        for (FloatPosition* const each : {&across, &down})
            if (each->alignment)
                each->offset = 0;
        if (layout.wrap != WrapMode::Square && layout.wrap != WrapMode::Tight &&
            layout.wrap != WrapMode::Through)
            layout.side = WrapSide::Both;
        return layout;
    }
    // The same for what was there before a tracked change.
    template <class P> static Ref<PropsChange<P>> whole(const Ref<PropsChange<P>>& change) {
        PropsChange<P> result = *change;
        result.old = whole(result.old);
        return ref(std::move(result));
    }

    void change(std::vector<Run>& runs, std::vector<InlineObject>& objects, const std::u16string& text,
                bool isResult = false) {
        for (Run& run : runs) {
            // A tracked deletion can mark a field marker in the saved result of another field. In a file all
            // of a result is marked as its field is.
            run.marks = isResult ? nullptr : plain(run.marks);
            run.props = whole(run.props);
        }
        for (std::size_t i = 1; i < runs.size();) // some are the same now
            if (sameAttributes(runs[i - 1], runs[i]))
                runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(i) - 1);
            else
                ++i;
        std::size_t object = 0;
        std::size_t run = 0;
        for (std::size_t at = 0; at < text.size(); ++at) {
            while (runs[run].end <= at)
                ++run;
            if (text[at] != objectCharacter)
                continue;
            InlineObject& held = objects[object++];
            if (const auto* image = std::get_if<Ref<Image>>(&held)) {
                Image picture = **image;
                picture.original = nullptr;
                const std::string file = pngFile();
                const auto bytes = bytesOf(file);
                picture.blob = Blob({bytes.begin(), bytes.end()});
                picture.pixelWidth = picture.pixelHeight = 0; // the importer does not decode it
                picture.width = std::max<Emu>(picture.width, 1);
                picture.height = std::max<Emu>(picture.height, 1);
                if (picture.layout)
                    picture.layout = whole(*picture.layout);
                held = ref(std::move(picture));
            } else if (const auto* marker = std::get_if<Ref<OpaqueInline>>(&held);
                       marker && !isResult && wholePairs_.contains((*marker)->pair)) {
                const std::string type = (*marker)->role == MarkerRole::FieldBegin      ? "begin"
                                         : (*marker)->role == MarkerRole::FieldSeparate ? "separate"
                                                                                        : "end";
                held = ref(OpaqueInline{xmlOf("<w:fldChar w:fldCharType=\"" + type + "\"/>"), (*marker)->role,
                                        (*marker)->pair});
            } else if (marker) {
                held = ref(OpaqueInline{xmlOf("<w:ptab w:relativeTo=\"margin\"/>"), {}, {}});
            } else if (const auto* old = std::get_if<Ref<Field>>(&held)) {
                Field field = **old;
                field.props = runs[run].props;
                if (field.spec.instruction == u"FIELD")
                    field.spec.instruction = u"REF a";
                change(field.cached.runs, field.cached.objects, field.cached.text, true);
                held = ref(std::move(field));
            }
        }
    }

    void change(Paragraph& paragraph) {
        paragraph.props = whole(paragraph.props);
        if (paragraph.propsChange)
            paragraph.propsChange = whole(paragraph.propsChange);
        paragraph.mark.props = whole(paragraph.mark.props);
        paragraph.mark.marks = plain(paragraph.mark.marks);
        if (paragraph.mark.sectionBreak)
            paragraph.mark.sectionBreak = whole(paragraph.mark.sectionBreak);
        change(paragraph.runs, paragraph.objects, paragraph.text);
        for (const Anchor& each : controlsIn_[paragraph.id])
            for (const std::uint32_t cut : {each.start.offset, each.end.offset})
                splitLink(paragraph.runs, each, cut);
    }

    // A link that goes over the edge of a content control is two in a file.
    static void splitLink(std::vector<Run>& runs, const Anchor& control, std::uint32_t cut) {
        const auto after = std::ranges::find_if(runs, [cut](const Run& run) { return run.end > cut; });
        if (after == runs.end() || !after->link)
            return;
        const Ref<Link> old = after->link;
        auto first = after;
        while (first != runs.begin() && std::prev(first)->link == old)
            --first;
        auto last = after;
        while (last != runs.end() && last->link == old)
            ++last;
        const std::uint32_t start = first == runs.begin() ? 0 : std::prev(first)->end;
        const std::uint32_t end = std::prev(last)->end;
        const bool isInside = start <= control.start.offset && control.end.offset <= end;
        const bool isAround = control.start.offset <= start && end <= control.end.offset;
        if (start >= cut || isInside || isAround)
            return;
        const Ref<Link> own = ref(Link(*old));
        const std::uint32_t before = after == runs.begin() ? 0 : std::prev(after)->end;
        Run head = *after;
        for (auto run = after; run != last; ++run)
            run->link = own;
        if (before < cut) {
            head.end = cut;
            runs.insert(after, head);
        }
    }

    bool keepsMarkers_;
    std::vector<std::pair<BlockId, PairId>> ends_;       // of contents lists, by their last paragraph
    std::vector<std::pair<PairId, MarkerRole>> markers_; // in the order of reading
    std::set<PairId> wholePairs_;
    std::map<BlockId, std::vector<Anchor>> controlsIn_;
    std::set<MoveId> to_, from_;
    std::map<const OpaqueXml*, Ref<OpaqueXml>> controls_;
};

// ---- What does not count ----

// The same document with IDs in the order of reading, and without what only tells where something was in the
// file. Stories that nothing refers to are left out.
class Canonical {
public:
    explicit Canonical(bool keepsIds) : keepsIds_(keepsIds) {}
    Document of(const Document& document) {
        Changes changes;
        changes.id = [this](BlockId old) {
            return blocks_.try_emplace(old, BlockId{blocks_.size() + 1}).first->second;
        };
        changes.xml = [this](Ref<OpaqueXml>& xml) { xml = plain(xml); };
        changes.row = [this](Row& line) {
            clean(line.marks);
            clean(line.propsChange);
        };
        changes.cell = [this](Cell& box) {
            clean(box.marks);
            clean(box.propsChange);
        };
        changes.table = [this](Table& grid) { clean(grid.propsChange); };
        changes.paragraph = [this](Paragraph& paragraph) {
            clean(paragraph.propsChange);
            clean(paragraph.mark.marks);
            clean(paragraph.mark.sectionBreak);
            clean(paragraph.runs, paragraph.objects);
        };
        Document result = document;
        std::vector<Ref<Story>> stories;
        const auto add = [&](StoryId id) {
            const Ref<Story> old = document.stories->find(id);
            Story flow = *old;
            flow.id = storyId(id);
            flow.docxId.clear();
            flow.blocks = changed(flow.blocks, changes);
            stories.push_back(ref(std::move(flow)));
        };
        add(document.stories->body()->id);
        clean(result.finalSection);
        for (std::size_t i = 1; i < found_.size(); ++i) // the order of the references
            add(found_[i]);
        // Without a place in the text, a comment was deleted, and is not in the file.
        std::set<CommentId> placed;
        for (std::size_t i = 0; i < document.anchors->size(); ++i)
            if (const Anchor anchor = document.anchors->at(i).anchor;
                anchor.kind == AnchorKind::CommentRange && blocks_.contains(anchor.start.block))
                placed.insert(document.anchors->payload(i)->comment);
        std::vector<Comment> comments;
        for (const Comment& each : document.comments->all())
            if (each.hadNoPlace || placed.contains(each.parent.value_or(each.id)))
                comments.push_back(each);
        std::map<CommentId, CommentId> commentIds;
        for (const Comment& each : comments)
            commentIds.emplace(each.id, CommentId{commentIds.size() + 1});
        for (Comment& each : comments) {
            each.id = commentIds.at(each.id);
            if (each.parent)
                each.parent = commentIds.at(*each.parent);
            const StoryId flow = each.story;
            each.story = storyId(flow);
            add(flow);
            if (!keepsIds_)
                each.docxId = each.docxParagraphId = each.docxDurableId = {};
            std::erase_if(each.unknown.attributes, isDate);
        }
        result.comments = ref(CommentTable(std::move(comments)));
        result.stories = ref(StoryMap(std::move(stories)));

        std::vector<AnchorRecord> anchors;
        for (std::size_t i = 0; i < document.anchors->size(); ++i) {
            AnchorRecord record = document.anchors->at(i);
            if (!blocks_.contains(record.anchor.start.block))
                continue;
            record.anchor.start.block = blocks_.at(record.anchor.start.block);
            record.anchor.end.block = blocks_.at(record.anchor.end.block);
            AnchorPayload payload = *record.payload;
            if (payload.xml)
                payload.xml = plain(payload.xml);
            for (OpaqueXml& each : payload.unknown.elements)
                each = *plain(ref(each));
            if (record.anchor.kind == AnchorKind::CommentRange)
                payload.comment = commentIds.at(payload.comment);
            record.payload = ref(std::move(payload));
            anchors.push_back(std::move(record));
        }
        const auto key = [](const AnchorRecord& each) {
            return std::tuple(each.anchor.start.block.value, each.anchor.start.offset,
                              each.anchor.end.block.value, each.anchor.end.offset, each.anchor.kind,
                              each.payload->name, each.payload->xml ? each.payload->xml->xml : "");
        };
        std::ranges::sort(anchors, [&](const auto& a, const auto& b) { return key(a) < key(b); });
        for (std::size_t i = 0; i < anchors.size(); ++i)
            anchors[i].anchor.id = {i + 1};
        result.anchors = ref(AnchorTable(std::move(anchors)));
        result.original = nullptr;
        return result;
    }

private:
    static bool isDate(const UnknownAttribute& each) {
        return each.element.empty() && each.name.ends_with(":date");
    }

    StoryId storyId(StoryId old) {
        const auto [known, isNew] = stories_.try_emplace(old, StoryId{stories_.size() + 1});
        if (isNew)
            found_.push_back(old);
        return known->second;
    }

    Ref<OpaqueXml> plain(const Ref<OpaqueXml>& old) {
        Ref<OpaqueXml>& known = xml_[old.get()];
        if (!known) {
            kept_.push_back(old);
            known = ref(OpaqueXml{
                old->xml, {}, keepsIds_ ? old->relationships : std::vector<RelationshipRef>(), {}, {}});
        }
        return known;
    }

    // Who shares one counts in places. The importer gives equal ones one object, so that is no difference.
    void clean(Ref<RevisionInfo>& info) {
        RevisionInfo result = *info;
        std::erase_if(result.unknown.attributes, isDate);
        const auto known = std::ranges::find_if(infos_, [&](const auto& each) { return *each == result; });
        info = known != infos_.end() ? *known : infos_.emplace_back(ref(result));
    }
    template <class P> void clean(Ref<PropsChange<P>>& change) {
        if (!change)
            return;
        PropsChange<P> result = *change;
        clean(result.info);
        change = ref(std::move(result));
    }
    void clean(Ref<RevisionMarks>& marks) {
        if (!marks)
            return;
        RevisionMarks result = *marks;
        for (auto* const each : {&result.inserted, &result.deleted})
            if (*each) {
                clean((*each)->info);
                if ((*each)->move)
                    (*each)->move =
                        moves_.try_emplace(*(*each)->move, MoveId{moves_.size() + 1}).first->second;
            }
        clean(result.formatted);
        marks = ref(std::move(result));
    }
    void clean(Ref<Link>& link) { // who shares one counts here, too
        if (!link)
            return;
        Ref<Link>& known = links_[link.get()];
        if (!known) {
            Link result = *link;
            result.url = toUtf16(addressInFile(toUtf8(result.url)));
            known = ref(std::move(result));
            keptLinks_.push_back(link);
        }
        link = known;
    }
    void clean(Ref<SectionProps>& section) {
        if (!section)
            return;
        SectionProps result = *section;
        for (auto SectionProps::* const each :
             {&SectionProps::headerDefault, &SectionProps::headerFirst, &SectionProps::headerEven,
              &SectionProps::footerDefault, &SectionProps::footerFirst, &SectionProps::footerEven})
            if (auto& id = result.*each)
                id = storyId(*id);
        // A file has all margins or none.
        if (result.marginTop || result.marginRight || result.marginBottom || result.marginLeft ||
            result.marginHeader || result.marginFooter || result.gutter) {
            for (auto SectionProps::* const each : {&SectionProps::marginTop, &SectionProps::marginRight,
                                                    &SectionProps::marginBottom, &SectionProps::marginLeft})
                result.*each = (result.*each).value_or(fromPoints(72));
            result.marginHeader = result.marginHeader.value_or(fromPoints(36));
            result.marginFooter = result.marginFooter.value_or(fromPoints(36));
            result.gutter = result.gutter.value_or(0);
        }
        clean(result.propsChange);
        section = ref(std::move(result));
    }
    void clean(std::vector<Run>& runs, std::vector<InlineObject>& objects) {
        for (Run& run : runs) {
            clean(run.marks);
            clean(run.link);
        }
        for (InlineObject& object : objects) {
            if (const auto* image = std::get_if<Ref<Image>>(&object)) {
                Image picture = **image;
                picture.original = nullptr;
                object = ref(std::move(picture));
            } else if (const auto* note = std::get_if<Ref<NoteRef>>(&object)) {
                object = ref(NoteRef{storyId((*note)->story), (*note)->customMark});
            } else if (const auto* kept = std::get_if<Ref<OpaqueInline>>(&object)) {
                OpaqueInline marker = **kept;
                marker.xml = plain(marker.xml);
                if (marker.role != MarkerRole::None)
                    marker.pair = pairs_.try_emplace(marker.pair, PairId{pairs_.size() + 1}).first->second;
                object = ref(std::move(marker));
            } else if (const auto* old = std::get_if<Ref<Field>>(&object)) {
                Field field = **old;
                clean(field.cached.runs, field.cached.objects);
                object = ref(std::move(field));
            }
        }
    }

    bool keepsIds_;
    std::map<BlockId, BlockId> blocks_;
    std::map<StoryId, StoryId> stories_;
    std::vector<StoryId> found_;
    std::map<MoveId, MoveId> moves_;
    std::map<PairId, PairId> pairs_;
    std::map<const OpaqueXml*, Ref<OpaqueXml>> xml_;
    std::vector<Ref<RevisionInfo>> infos_;
    std::map<const Link*, Ref<Link>> links_;
    std::vector<Ref<Link>> keptLinks_; // so that no address comes twice
    std::vector<Ref<OpaqueXml>> kept_; // so that no address comes twice
};

inline Document savable(Document document, bool keepsMarkers = false) {
    return Savable(keepsMarkers).of(std::move(document));
}
// `keepsIds`: for a document that came from a file, whose comments and kept XML keep the IDs of that.
inline Document canonical(const Document& document, bool keepsIds = false) {
    return Canonical(keepsIds).of(document);
}

} // namespace de::test::docx_law
