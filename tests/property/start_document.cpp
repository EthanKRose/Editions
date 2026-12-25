#include "property/start_document.h"

#include "core/commands/sections.h"
#include "core/edit/block_path.h"
#include "core/edit/step.h"
#include "core/text/legal_text.h"
#include "support/random_anchors.h"
#include "support/random_documents.h"
#include "support/revision_model.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace de::test::property {

namespace {

using random_documents::Kind;
using random_documents::Node;
using random_documents::Nodes;

// Adds to random blocks what random_documents.h leaves out: text of several units, other inline objects, and
// tracked changes of all kinds.
class Decorator {
public:
    explicit Decorator(std::uint32_t seed) : random_(seed) {}

    std::size_t pick(std::size_t count) { return static_cast<std::size_t>(random_() % count); }

    void decorate(Nodes& nodes) {
        random_documents::each(nodes, [this](Node& node) {
            if (node.kind != Kind::Paragraph)
                return;
            for (std::size_t count = pick(4); count > 0; --count)
                insert(node.units, piece());
            if (pick(6) == 0)
                node.attributes.propsChange =
                    ref(PropsChange<ParagraphProps>{info(), ref(only(&ParagraphProps::style, "Heading"))});
            if (pick(6) == 0)
                node.attributes.mark.marks = marks();
            if (pick(8) == 0) {
                ParagraphProps props = *node.attributes.props;
                props.style = "Own";
                node.attributes.props = ref(std::move(props));
            }
        });
    }

    // Puts a reference to the note into one paragraph.
    void addNote(Nodes& nodes, StoryId note) {
        std::vector<Node*> paragraphs;
        random_documents::each(nodes, [&paragraphs](Node& node) {
            if (node.kind == Kind::Paragraph)
                paragraphs.push_back(&node);
        });
        Node& chosen =
            *paragraphs[pick(paragraphs.size())]; // before the look: compilers order arguments freely
        insert(chosen.units, objectUnits(ref(NoteRef{note, false})));
    }

    // Puts a field with markers into one paragraph, of which the last or the middle one is in the saved
    // result of another field, as only a damaged file has it.
    void addSplitField(Nodes& nodes, PairId pair) {
        std::vector<Node*> paragraphs;
        random_documents::each(nodes, [&paragraphs](Node& node) {
            if (node.kind == Kind::Paragraph)
                paragraphs.push_back(&node);
        });
        Units& units = paragraphs[pick(paragraphs.size())]->units;
        const auto marker = [pair](MarkerRole role) {
            return OpaqueInline{emptyOf<OpaqueXml>(), role, pair};
        };
        const bool isEnd = pick(2) == 0;
        const std::array outside{marker(MarkerRole::FieldBegin),
                                 marker(isEnd ? MarkerRole::FieldSeparate : MarkerRole::FieldEnd)};
        Field field;
        field.spec = {FieldKind::Ref, u"FIELD", u"a", false};
        field.cached = slice({r(u"3"), obj(marker(isEnd ? MarkerRole::FieldEnd : MarkerRole::FieldSeparate)),
                              r(u"4", bold())});
        Units added = objectUnits(ref(outside[0]));
        const auto add = [&](InlineObject object) {
            for (const Units& piece : {textUnits(u"q", look()), objectUnits(std::move(object))})
                added.insert(added.end(), piece.begin(), piece.end());
        };
        if (isEnd)
            add(ref(outside[1]));
        add(ref(std::move(field)));
        if (!isEnd)
            add(ref(outside[1]));
        insert(units, added);
    }

    BlockList withTrackedTables(const BlockList& blocks) {
        return withLists(blocks, {}, [this](BlockList list, BlockId /*parent*/) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                const Block child = list.at(i);
                if (const auto* table = std::get_if<Ref<Table>>(&child); table && pick(2) == 0)
                    list = list.replace(i, ref(tracked(**table)));
            }
            return list;
        });
    }

    // Breaks sections at more paragraphs of the body, tracks half of the breaks, and gives each section some
    // headers and footers of these, in order of parts.
    void decorateSections(Document& document, const std::array<StoryId, 12>& stories) {
        const auto decorated = [&](SectionProps props) {
            const std::array fields{&SectionProps::headerDefault, &SectionProps::headerFirst,
                                    &SectionProps::headerEven,    &SectionProps::footerDefault,
                                    &SectionProps::footerFirst,   &SectionProps::footerEven};
            for (std::size_t i = 0; i < fields.size(); ++i)
                if (const std::size_t kind = pick(4); kind < 2)
                    props.*fields.at(i) = stories.at(i * 2 + kind);
            return ref(std::move(props));
        };
        for (const auto& [id, old] : paragraphsOf(document)) {
            const std::optional<BlockPath> path = findNode(document, id);
            const bool mayBreak = path && path->story->kind == StoryKind::Body &&
                                  std::ranges::none_of(path->levels, [](const BlockPath::Level& level) {
                                      return std::holds_alternative<Ref<Cell>>(level.node) ||
                                             std::holds_alternative<Ref<FieldBlock>>(level.node);
                                  });
            const Ref<SectionProps>& own = old->mark.sectionBreak;
            if (!own && (!mayBreak || pick(2) == 0))
                continue;
            document = withBody(document, withParagraph(body(document), id, [&](Paragraph& paragraph) {
                                    paragraph.mark.sectionBreak = decorated(own ? *own : SectionProps{});
                                    paragraph.mark.marks = pick(2) == 0 ? marks() : nullptr;
                                }));
        }
        document.finalSection = decorated(*document.finalSection);
    }

    Ref<AnchorPayload> control() const { return ref(AnchorPayload{{}, xml_, {}}); }

private:
    const Ref<RevisionInfo>& info() { return infos_.at(pick(infos_.size())); }

    Ref<RevisionMarks> marks() {
        RevisionMarks result;
        const std::size_t kind = pick(6);
        if (kind <= 1 || kind == 4)
            result.inserted = ChangeMark{info(), {}};
        if (kind == 2 || kind == 4)
            result.deleted = ChangeMark{info(), {}};
        if (kind == 3)
            result.deleted = ChangeMark{info(), MoveId{1}};
        if (kind == 5)
            result.inserted = ChangeMark{info(), MoveId{1}};
        return ref(std::move(result));
    }

    Run look() {
        Run result;
        constexpr std::size_t looks = 5;
        const std::size_t kind = pick(looks);
        if (kind == 0)
            result.props = ref(bold());
        else if (kind == 1)
            result.props = ref(only(&RunProps::style, "Strong"));
        else if (kind == 2)
            result.props = ref(only(&RunProps::size, fromPoints(18)));
        if (pick(5) == 0)
            result.link = link_;
        if (pick(3) == 0) {
            RevisionMarks changed = *marks();
            if (pick(3) == 0)
                changed.formatted = ref(PropsChange<RunProps>{info(), ref(bold())});
            result.marks = ref(std::move(changed));
        }
        return result;
    }

    static Units textUnits(const std::u16string& text, const Run& run) {
        Units result;
        for (const char16_t each : text) {
            Unit unit;
            unit.character = each;
            unit.attributes = run;
            result.push_back(std::move(unit));
        }
        return result;
    }
    Units objectUnits(InlineObject object) {
        Units result = textUnits(std::u16string(1, objectCharacter), look());
        result.front().object = std::move(object);
        return result;
    }

    Units piece() {
        static const std::array<std::u16string, 7> texts{u"word ",
                                                         u"two  words",
                                                         u"\U0001F469\u200D\U0001F469\u200D\U0001F467",
                                                         u"e\u0301",
                                                         u"\t",
                                                         u"\n",
                                                         u"\u05E9\u05DC\u05D5\u05DD"};
        switch (pick(12)) {
        case 0: {
            Image image;
            image.blob = Blob({std::byte{1}, std::byte{2}});
            image.pixelWidth = image.pixelHeight = 10;
            image.width = image.height = fromPoints(20);
            image.altText = u"picture";
            if (pick(2) == 0)
                image.layout = FloatLayout{};
            if (pick(2) == 0)
                image.original = xml_;
            return objectUnits(ref(std::move(image)));
        }
        case 1:
        case 2: {
            Field field;
            static const std::array<FieldSpec, 4> specs{{{FieldKind::Page, u"PAGE", {}, false},
                                                         {FieldKind::Ref, u"REF a", u"a", false},
                                                         {FieldKind::Ref, u"REF a \\w", u"a", false},
                                                         {FieldKind::Seq, u"SEQ a", u"a", false}}};
            field.spec = specs.at(pick(specs.size()));
            field.cached = slice({r(u"1"), obj(Break{BreakKind::Column}), r(u"2", bold())});
            return objectUnits(ref(std::move(field)));
        }
        case 3:
            return objectUnits(ref(OpaqueInline{xml_, MarkerRole::None, {}}));
        default: {
            const std::u16string& text = texts.at(pick(texts.size()));
            return textUnits(text, look());
        }
        }
    }

    // Anywhere but inside a surrogate pair.
    void insert(Units& units, const Units& added) {
        std::size_t at = pick(units.size() + 1);
        if (at > 0 && at < units.size() && units[at].character >= 0xDC00 && units[at].character <= 0xDFFF)
            --at;
        units.insert(units.begin() + signedOf(at), added.begin(), added.end());
    }

    Table tracked(Table table) {
        if (pick(3) == 0)
            table.propsChange = ref(PropsChange<TableProps>{info(), ref(TableProps{})});
        for (Ref<Row>& row : table.rows) {
            Row line = *row;
            if (pick(3) == 0)
                line.marks = marks();
            if (pick(4) == 0)
                line.propsChange = ref(PropsChange<RowProps>{info(), ref(RowProps{})});
            if (pick(3) == 0)
                line.shells = {xml_}; // neighbours with it are in one content control
            for (Ref<Cell>& cell : line.cells) {
                Cell box = *cell;
                if (pick(5) == 0)
                    box.marks = marks();
                if (pick(5) == 0)
                    box.propsChange = ref(PropsChange<CellProps>{info(), ref(CellProps{})});
                if (pick(4) == 0)
                    box.shells = {xml_};
                cell = ref(std::move(box));
            }
            row = ref(std::move(line));
        }
        return table;
    }

    std::mt19937 random_;
    Ref<OpaqueXml> xml_ = ref(OpaqueXml{"<w:sdt/>", {{"w", "urn:w"}}, {}, u"Control", {}});
    Ref<Link> link_ = ref(Link{u"https://example.org", {}, u"tip"});
    std::array<Ref<RevisionInfo>, 3> infos_{ref(RevisionInfo{u"Ann", "2026"}),
                                            ref(RevisionInfo{u"Bob", "2026"}),
                                            ref(RevisionInfo{u"Bob", "2027"})};
};

// Gives each contents list an instruction of its own.
BlockList withInstructions(const BlockList& blocks) {
    static const std::array<std::u16string, 3> instructions{u"TOC \\o \"1-3\" \\h", u"TOC \\u", u"TOC \\n"};
    return withLists(blocks, {}, [](BlockList list, BlockId /*parent*/) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Block child = list.at(i);
            const auto* held = std::get_if<Ref<FieldBlock>>(&child);
            if (!held)
                continue;
            FieldBlock contents = **held;
            FieldSpec spec = *contents.field;
            spec.instruction = instructions.at(contents.id.value % instructions.size());
            contents.field = ref(std::move(spec));
            list = list.replace(i, ref(std::move(contents)));
        }
        return list;
    });
}

void dropRevisions(Nodes& nodes) {
    random_documents::each(nodes, [](Node& node) {
        node.attributes.propsChange = nullptr;
        node.attributes.mark.marks = nullptr;
        for (Unit& unit : node.units)
            unit.attributes.marks = nullptr;
    });
}

template <class Node> Ref<Node> withoutRevision(Node node) {
    node.propsChange = nullptr;
    if constexpr (requires { node.marks; })
        node.marks = nullptr;
    return ref(std::move(node));
}

// Without tracked changes of tables, rows and cells.
BlockList withPlainTables(const BlockList& blocks) {
    return withLists(blocks, {}, [](BlockList list, BlockId /*parent*/) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Block child = list.at(i);
            const auto* held = std::get_if<Ref<Table>>(&child);
            if (!held)
                continue;
            Table table = **held;
            for (Ref<Row>& each : table.rows) {
                Row row = *each;
                for (Ref<Cell>& cell : row.cells)
                    cell = withoutRevision(*cell);
                each = withoutRevision(std::move(row));
            }
            list = list.replace(i, withoutRevision(std::move(table)));
        }
        return list;
    });
}

std::size_t sizeOf(const Nodes& nodes) {
    std::size_t result = 0;
    random_documents::each(nodes, [&result](const Node& /*node*/) { ++result; });
    return result;
}

// Makes the headings real ones, for contents lists. Adds a style with the same ID but, mostly, another name
// in every document, so that a paste has to rename it.
Ref<StyleSheet> withOwnStyle(const StyleSheet& old, std::size_t number) {
    StyleSheet result = old;
    for (Ref<Style>& style : result.styles)
        if (style->id == "Heading") {
            Style heading = *style;
            heading.name = u"heading 1";
            heading.paragraph = ref(only(&ParagraphProps::outlineLevel, 0U));
            style = ref(std::move(heading));
        }
    Style own;
    own.id = "Own";
    own.name = u"Own " + std::u16string(1, static_cast<char16_t>(u'0' + number));
    own.basedOn = "Heading";
    own.next = "ListItem";
    own.custom = true;
    own.paragraph = ref(only(&ParagraphProps::numbering, NumId{2}));
    own.run = ref(only(&RunProps::italic, true));
    result.styles.push_back(ref(std::move(own)));
    return ref(std::move(result));
}

} // namespace

Document startDocument(std::uint32_t seed, bool hasRevisions) {
    random_documents::Random random(seed);
    random.links[1] = ref(Link{{}, u"_Toc000000001", {}, {}}); // a name that many documents use
    Decorator decorator(seed);
    Document result = notation::emptyDocument();
    result.styles = withOwnStyle(*result.styles, decorator.pick(5));

    constexpr StoryId header{2};
    constexpr std::array notes{StoryId{3}, StoryId{4}};
    constexpr std::array comments{StoryId{5}, StoryId{6}};
    std::vector<Ref<Story>> stories;
    const auto add = [&](StoryId id, StoryKind kind) {
        random.kind = kind; // only a body has section breaks
        Nodes nodes = random.body();
        while (sizeOf(nodes) > (kind == StoryKind::Body ? 60U : 20U)) // a report must stay readable
            nodes = random.body();
        decorator.decorate(nodes);
        if (kind == StoryKind::Body)
            for (const StoryId note : notes)
                decorator.addNote(nodes, note);
        if (decorator.pick(3) == 0)
            decorator.addSplitField(nodes, {1000 + id.value});
        if (!hasRevisions)
            dropRevisions(nodes);
        BlockList blocks = withInstructions(decorator.withTrackedTables(random_documents::toBlocks(nodes)));
        stories.push_back(ref(Story{id, kind, hasRevisions ? blocks : withPlainTables(blocks), {}}));
    };
    add({1}, StoryKind::Body);
    add(header, StoryKind::Header);
    for (const StoryId note : notes)
        add(note, StoryKind::Footnote);
    for (const StoryId comment : comments)
        add(comment, StoryKind::Comment);
    result.stories = ref(StoryMap(std::move(stories)));
    result.finalSection = ref(only(&SectionProps::headerDefault, header));

    Comment root;
    root.id = {1};
    root.author = u"Ann";
    root.story = comments[0];
    Comment reply = root;
    reply.id = {2};
    reply.parent = root.id;
    reply.story = comments[1];
    result.comments = ref(CommentTable({root, reply}));

    // Content controls that a caret fits into, which the random anchors hardly ever are.
    const Paragraphs all = paragraphsOf(result);
    std::uint64_t control = 1000;
    for (const auto& [block, paragraph] : all) {
        const auto length = static_cast<std::uint32_t>(paragraph->text.size());
        if (length < 3 || decorator.pick(4) != 0)
            continue;
        const std::uint32_t start = insideSurrogatePair(paragraph->text, 1) ? 0
                                    : decorator.pick(2) == 0                ? 0
                                                                            : 1;
        const Anchor anchor{{++control}, AnchorKind::InlineWrapper, {block, start}, {block, length}};
        if (!applyStep(result, SetAnchor{anchor.id, AnchorRecord{anchor, decorator.control()}}))
            throw std::logic_error("startDocument: a content control does not fit");
    }
    RandomAnchors anchors(seed);
    for (std::size_t count = 5 + decorator.pick(15); count > 0; --count)
        if (!applyStep(result, anchors.next(result)))
            throw std::logic_error("startDocument: an anchor does not fit");
    return result;
}

Document startDocumentWithSections(std::uint32_t seed) {
    Document result = startDocument(seed);
    std::array<StoryId, 12> stories; // two for each of six parts, the first three of which are headers
    for (std::size_t i = 0; i < stories.size(); ++i) {
        stories.at(i) = {900'000 + i};
        Paragraph paragraph = p(std::u16string(1, static_cast<char16_t>(u'A' + i)));
        paragraph.id = {900'000 + i};
        result = withStory(
            std::move(result),
            {stories.at(i), i < 6 ? StoryKind::Header : StoryKind::Footer, blocks(std::move(paragraph)), {}});
    }
    Decorator(seed).decorateSections(result, stories);
    // Nobody may see a story that no section names.
    for (const StoryId story : stories)
        if (std::ranges::none_of(sectionsOf(result), [story](const SectionEnd& section) {
                return revision_model::Model::names(*section.props, story);
            }))
            if (!applyStep(result, SetPart{RemoveStory{story}}))
                throw std::logic_error("startDocumentWithSections: a story does not go");
    return result;
}

} // namespace de::test::property
