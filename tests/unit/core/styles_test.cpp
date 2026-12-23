#include "core/commands/styles.h"

#include "core/commands/format.h"
#include "core/commands/text.h"
#include "core/model/validate.h"
#include "support/build.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Commands that change the style sheet.
namespace de::test::styles {

namespace {

Style make(const StyleId& id, std::u16string name, std::optional<StyleId> basedOn = {},
           StyleKind kind = StyleKind::Paragraph) {
    Style result;
    result.id = id;
    result.name = std::move(name);
    result.kind = kind;
    result.basedOn = std::move(basedOn);
    result.custom = true;
    return result;
}

ParagraphProps styleOnly(const StyleId& id) { return only(&ParagraphProps::style, id); }
RunProps characters(const StyleId& id) { return only(&RunProps::style, id); }

Document withStyles(Document document, const std::vector<Style>& added) {
    StyleSheet sheet = *document.styles;
    for (const Style& each : added)
        sheet.styles.push_back(ref(each));
    document.styles = ref(std::move(sheet));
    return document;
}

// Runs a command, and undoes and redoes it.
struct Session {
    explicit Session(Document document) : editor(std::move(document)) {
        CHECK(validate(editor.document()).empty());
        editor.setTracking(true); // which must not matter
        editor.setAuthor(u"Ann");
    }
    void run(const Result<Transaction>& transaction) {
        INFO((transaction.ok() ? std::string() : transaction.error().message));
        REQUIRE(transaction.ok());
        const Document before = editor.document();
        const Result<void> done = editor.run(transaction.value());
        INFO((done.ok() ? std::string() : done.error().message));
        REQUIRE(done.ok());
        CHECK(validate(editor.document()).empty());
        const Document after = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
    }
    void create(const Style& style) { run(createStyle(editor.context(), style)); }
    void change(const Style& style) { run(changeStyle(editor.context(), style)); }
    void remove(const StyleId& id) { run(deleteStyle(editor.context(), id)); }

    const std::vector<Ref<Style>>& styles() const { return editor.document().styles->styles; }
    const Style& style(const StyleId& id) const {
        const Ref<Style> found = editor.document().styles->find(id);
        REQUIRE(found);
        return *found;
    }

    Editor editor;
};

bool isRefused(const Result<Transaction>& result) {
    return !result.ok() && result.error().code == ErrorCode::InvalidArgument;
}

} // namespace

// --- Creating

TEST_CASE("a new style is custom and gets an ID from its name") {
    Session s(builtIn(p(u"a")));
    Style style = make("whatever", u"My quote 2!", "Normal");
    style.custom = false;
    style.isDefault = true;
    style.next = "Normal";
    style.run = ref(bold());
    ParagraphProps look = styleOnly("Normal"); // a style's own look names no style
    look.alignment = Alignment::Center;
    style.paragraph = ref(look);
    s.create(style);
    const Style& made = *s.styles().back();
    CHECK(made.id == "Myquote2");
    CHECK(made.name == u"My quote 2!");
    CHECK(made.custom);
    CHECK_FALSE(made.isDefault);
    CHECK(made.basedOn == "Normal");
    CHECK(made.next == "Normal");
    CHECK(*made.run == bold());
    CHECK(*made.paragraph == only(&ParagraphProps::alignment, Alignment::Center));

    s.create(make({}, u"myquote-2", {}, StyleKind::Character)); // the ID differs in more than case
    CHECK(s.styles().back()->id != "Myquote2");
    CHECK(s.styles().back()->id != "myquote2");
    s.create(make({}, u"\u5F15\u7528"));
    s.create(make({}, u"\u5F15"));
    CHECK_FALSE(s.styles().back()->id.empty());
    CHECK(s.styles().back()->id != s.styles().at(s.styles().size() - 2)->id);
}

TEST_CASE("a new style is refused with a name or relations that cannot be") {
    Session s(withStyles(builtIn(p(u"a")), {make("Own", u"\u00C4rger")}));
    const auto creating = [&s](const Style& style) { return createStyle(s.editor.context(), style); };
    CHECK(isRefused(creating(make({}, u""))));
    CHECK(isRefused(creating(make({}, u"HEADING 1"))));
    CHECK(isRefused(creating(make({}, u"\u00E4RGER", {}, StyleKind::Character))));
    CHECK(isRefused(creating(make({}, u"x", {}, StyleKind::Table))));
    CHECK(isRefused(creating(make({}, u"x", {}, StyleKind::Numbering))));
    CHECK(isRefused(creating(make({}, u"x", "Nowhere"))));
    CHECK(isRefused(creating(make({}, u"x", "Hyperlink"))));
    CHECK(isRefused(creating(make({}, u"x", "Normal", StyleKind::Character))));
    Style style = make({}, u"x");
    style.next = "Nowhere";
    CHECK(isRefused(creating(style)));
    style.next = "Hyperlink";
    CHECK(isRefused(creating(style)));
    style.next = "Normal";
    CHECK(creating(style).ok());
    style.kind = StyleKind::Character;
    CHECK(isRefused(creating(style)));
}

// --- Changing

TEST_CASE("changing a style gives it the new look, name and relations, and nothing else") {
    Style own = make("Own", u"Own");
    own.unknown.attributes = {{"w:rPr", "x", "y", ""}};
    Session s(withStyles(builtIn(p(u"a")), {own}));
    Style style = make("Own", u"Other", "Heading1");
    style.next = "Own"; // after itself
    style.custom = false;
    style.isDefault = true;
    style.kind = StyleKind::Character;
    style.link = "Hyperlink";
    style.quickStyle = true;
    style.priority = 3;
    style.run = ref(bold());
    s.change(style);
    Style wanted = own;
    wanted.name = u"Other";
    wanted.basedOn = "Heading1";
    wanted.next = "Own";
    wanted.quickStyle = true;
    wanted.priority = 3;
    wanted.run = ref(bold());
    CHECK(s.style("Own") == wanted);
    CHECK(changeStyle(s.editor.context(), wanted).value().steps.empty());
    wanted.name = u"OTHER"; // its own name does not stand in its way
    s.change(wanted);
}

TEST_CASE("a built-in style can be changed but not renamed") {
    Session s(builtIn(p(u"a")));
    Style style = s.style("Heading1");
    style.run = ref(bold());
    s.change(style);
    CHECK(*s.style("Heading1").run == bold());
    style.name = u"My heading";
    CHECK(isRefused(changeStyle(s.editor.context(), style)));
}

TEST_CASE("no style can come to be based on itself, but the next styles may go in a circle") {
    Style c = make("C", u"C", "B");
    c.next = "Normal";
    Style b = make("B", u"B", "A");
    b.next = "C";
    Session s(withStyles(builtIn(p(u"a")), {make("A", u"A"), b, c}));
    Style a = s.style("A");
    for (const char* base : {"A", "B", "C"}) {
        a.basedOn = base;
        CHECK(isRefused(changeStyle(s.editor.context(), a)));
    }
    a.basedOn = "Normal";
    s.change(a);
    c.next = "B"; // which C follows
    s.change(c);
    const BlockId first = blockId(s.editor.document().stories->body()->blocks.front());
    REQUIRE(s.editor.setSelection({{first, 1}, {first, 1}}).ok());
    REQUIRE(s.editor.run(applyStyle(s.editor.context(), "B").value()).ok());
    for (const char* next : {"C", "B", "C"}) {
        REQUIRE(s.editor.run(splitParagraph(s.editor.context())).ok());
        const BlockId here = s.editor.selection().head.block;
        eachNode(s.editor.document().stories->body()->blocks, [&]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->text; })
                if (node->id == here)
                    CHECK(node->props->style == next);
        });
        REQUIRE(s.editor.run(insertText(s.editor.context(), u"x")).ok());
    }
    s.remove("C");
    CHECK(s.style("B").next == "B"); // what C was based on
}

TEST_CASE("the limit for a chain of styles counts those below the changed one") {
    std::vector<Style> styles;
    for (const char* name : {"A", "B"})
        for (int i = 0; i < 32; ++i) {
            const std::string id = name + std::to_string(i);
            styles.push_back(make(id, std::u16string(id.begin(), id.end()),
                                  i == 0 ? std::nullopt : std::optional(name + std::to_string(i - 1))));
        }
    Session s(withStyles(builtIn(p(u"a")), styles));
    Style top = s.style("A0");
    top.basedOn = "B31";
    s.change(top); // 64 in all
    top.basedOn.reset();
    s.change(top);
    s.create(make({}, u"One more", "A31"));
    top.basedOn = "B31";
    const Result<Transaction> result = changeStyle(s.editor.context(), top);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == ErrorCode::LimitExceeded);
}

TEST_CASE("a circle or a missing base from a file does not stop other changes") {
    Session s(
        withStyles(builtIn(p(u"a")), {make("A", u"A", "B"), make("B", u"B", "A"), make("C", u"C", "No")}));
    for (const char* id : {"A", "C"}) {
        Style style = s.style(id);
        style.run = ref(bold());
        s.change(style);
    }
    CHECK_FALSE(createStyle(s.editor.context(), make({}, u"D", "A")).ok()); // its chain would have no end
    CHECK(isRefused(changeStyle(s.editor.context(), make("Nowhere", u"x"))));
}

// --- Deleting

TEST_CASE("deleting a style gives its paragraphs, styles and lists what it was based on") {
    Style own = make("Own", u"Own", "Heading1");
    Style child = make("Child", u"Child", "Own");
    child.next = "Own";
    Style paired = make("Paired", u"Paired", {}, StyleKind::Character);
    paired.link = "Own";
    Paragraph first = styled("Own", p(u"a"));
    first.propsChange =
        ref(PropsChange<ParagraphProps>{ref(RevisionInfo{u"Bo", "2026"}), ref(styleOnly("Own"))});
    Document document = withStyles(
        builtIn(std::move(first), table(row(cell(styled("Own", p(u"b"))))), styled("Child", p(u"c"))),
        {own, child, paired});
    Numbering numbering;
    AbstractNumbering list;
    list.id = {1};
    NumberingLevel level;
    level.paragraphStyle = "Own";
    list.levels = {level};
    numbering.abstracts = {list};
    document.numbering = ref(numbering);
    Paragraph other = styled("Own", p(u"h"));
    other.id = {500};
    const Story header{{9}, StoryKind::Header, blocks(std::move(other)), {}};
    REQUIRE(applyStep(document, SetPart{SetStory{ref(header)}}).ok());

    Session s(document);
    s.remove("Own");
    CHECK_FALSE(s.editor.document().styles->find("Own"));
    const BlockList& body = s.editor.document().stories->body()->blocks;
    CHECK(get<Paragraph>(body, 0).props->style == "Heading1");
    CHECK(get<Paragraph>(body, 0).propsChange->old->style == "Heading1");
    CHECK(get<Paragraph>(get<Table>(body, 1).rows[0]->cells[0]->children, 0).props->style == "Heading1");
    CHECK(body.at(2) == document.stories->body()->blocks.at(2)); // the very same node
    CHECK(get<Paragraph>(s.editor.document().stories->find({9})->blocks, 0).props->style == "Heading1");
    CHECK(s.style("Child").basedOn == "Heading1");
    CHECK(s.style("Child").next == "Heading1");
    CHECK_FALSE(s.style("Paired").link);
    CHECK_FALSE(s.editor.document().numbering->abstracts[0].levels[0].paragraphStyle);
}

TEST_CASE("deleting a character style changes text, paragraph ends, fields and old formatting") {
    RevisionMarks marks;
    marks.formatted = ref(PropsChange<RunProps>{ref(RevisionInfo{u"Bo", "2026"}), ref(characters("Own"))});
    Field value;
    value.spec = {FieldKind::Unknown, u"X", {}, false};
    value.props = ref(characters("Own"));
    value.cached = slice({r(u"1", characters("Own")), r(u"2", characters("Base"))});
    Field outer;
    outer.spec = value.spec;
    outer.cached = slice({obj(value)});
    Piece old = r(u"old");
    old.run.marks = ref(marks);
    Paragraph paragraph = p({r(u"ab", characters("Base")), r(u"cd", characters("Own")), old, obj(outer)});
    paragraph.mark.props = ref(characters("Own"));
    paragraph.mark.marks = ref(marks);
    Session s(withStyles(builtIn(std::move(paragraph)), {make("Base", u"Base", {}, StyleKind::Character),
                                                         make("Own", u"Own", "Base", StyleKind::Character)}));
    s.remove("Own");
    const Paragraph& now = get<Paragraph>(s.editor.document().stories->body()->blocks, 0);
    CHECK(now.runs[0].end == 4); // equal neighbours are one run
    CHECK(now.runs[0].props->style == "Base");
    CHECK(now.runs[1].marks->formatted->old->style == "Base");
    CHECK(now.mark.props->style == "Base");
    CHECK(now.mark.marks->formatted->old->style == "Base");
    const Field& nested = *std::get<Ref<Field>>(std::get<Ref<Field>>(now.objects[0])->cached.objects[0]);
    CHECK(nested.props->style == "Base");
    CHECK(nested.cached.runs.size() == 1);
}

TEST_CASE("text typed after its chosen style was deleted has the base") {
    Session s(withStyles(builtIn(p(u"a")), {make("Base", u"Base", {}, StyleKind::Character),
                                            make("Own", u"Own", "Base", StyleKind::Character)}));
    const BlockId first = blockId(s.editor.document().stories->body()->blocks.front());
    REQUIRE(s.editor.setSelection({{first, 1}, {first, 1}}).ok());
    REQUIRE(s.editor.run(applyStyle(s.editor.context(), "Own").value()).ok());
    REQUIRE(s.editor.run(deleteStyle(s.editor.context(), "Own").value()).ok());
    REQUIRE(s.editor.run(insertText(s.editor.context(), u"x")).ok());
    CHECK(get<Paragraph>(s.editor.document().stories->body()->blocks, 0).runs.back().props->style == "Base");
}

TEST_CASE("text of a deleted style without a base has no style") {
    for (const char* base : {"", "Nowhere", "Own", "Hyperlink"}) {
        Session s(withStyles(builtIn(styled("Own", p(u"a"))),
                             {make("Own", u"Own", *base ? std::optional<StyleId>(base) : std::nullopt)}));
        s.remove("Own");
        CHECK_FALSE(get<Paragraph>(s.editor.document().stories->body()->blocks, 0).props->style);
    }
}

TEST_CASE("built-in, default and other kinds of styles cannot be deleted") {
    Style mine = make("Mine", u"Mine");
    mine.isDefault = true;
    Session s(withStyles(builtIn(p(u"a")), {mine, make("Grid", u"Grid", {}, StyleKind::Table)}));
    for (const char* id : {"Normal", "Heading1", "Mine", "Grid", "Nowhere"})
        CHECK(isRefused(deleteStyle(s.editor.context(), id)));
}

} // namespace de::test::styles
