#include "core/commands/sections.h"

#include "core/commands/resolve_revisions.h"
#include "core/commands/slice.h"
#include "core/commands/text.h"
#include "support/commands.h"
#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Sections, headers, footers and page breaks. support/notation.h explains how the documents are written.
namespace de::test::sections {

namespace {

Transaction pageBreak(const EditContext& context) { return insertPageBreak(context).value(); }
Transaction sectionBreak(const EditContext& context) { return insertSectionBreak(context).value(); }

Emu widthOf(const Ref<SectionProps>& section) { return section->pageWidth.value_or(0); }

// The document with these in the place of its sections, in order.
Document withSections(Document document, const std::vector<SectionProps>& sections) {
    std::vector<SectionEnd> ends = sectionsOf(document);
    REQUIRE(ends.size() == sections.size());
    for (std::size_t i = 0; i + 1 < ends.size(); ++i)
        document = withBody(document, withParagraph(body(document), ends[i].paragraph, [&](Paragraph& each) {
                                each.mark.sectionBreak = ref(sections[i]);
                            }));
    document.finalSection = ref(sections.back());
    return document;
}

SectionProps wide(Emu width) { return only(&SectionProps::pageWidth, width); }

// Three sections with the widths 1, 2 and 3. Story 7 is a header of the first with a style, bold text, a
// field with markers, a bookmark and a content control.
struct Session {
    explicit Session(std::u16string_view text, std::u16string_view author = {}) {
        Marked marked = parse(text);
        std::vector<SectionProps> all;
        for (Emu i = 1; all.size() < sectionsOf(marked.document).size(); ++i)
            all.push_back(wide(i));
        start(withSections(marked.document, all), marked.selection, author);
    }
    void start(const Document& document, Selection selection, std::u16string_view author) {
        editor = std::make_unique<Editor>(document);
        REQUIRE(editor->setSelection(selection).ok());
        editor->setTracking(!author.empty());
        editor->setAuthor(author);
    }
    void run(const Transaction& transaction) {
        const Document before = editor->document();
        const Selection selection = editor->selection();
        const Result<void> done = editor->run(transaction);
        INFO((done ? std::string() : done.error().message));
        REQUIRE(done.ok());
        CHECK(validate(editor->document()).empty());
        if (transaction.steps.empty())
            return;
        const Document after = editor->document();
        REQUIRE(editor->undo());
        CHECK(editor->document() == before);
        CHECK(editor->selection() == selection);
        REQUIRE(editor->redo());
        CHECK(editor->document() == after);
    }
    StoryId edit(std::size_t section, StoryKind kind = StoryKind::Header, PagePart part = PagePart::Default) {
        const Result<HeaderFooterEdit> result = editHeaderFooter(editor->context(), section, kind, part);
        REQUIRE(result.ok());
        run(result.value().transaction);
        const Ref<Story> story = document().stories->find(result.value().story);
        REQUIRE(story);
        CHECK(story->kind == kind);
        CHECK(headerFooterOf(document(), section, kind, part) == story->id);
        CHECK(editor->selection().head.block == first(story->id));
        return story->id;
    }
    void link(std::size_t section, StoryKind kind = StoryKind::Header, PagePart part = PagePart::Default) {
        run(linkHeaderFooter(editor->context(), section, kind, part).value());
    }
    void type(std::u16string_view text) { run(insertText(editor->context(), text)); }

    const Document& document() const { return editor->document(); }
    BlockId first(StoryId story) const { return blockId(document().stories->find(story)->blocks.front()); }
    std::u16string text(StoryId story) const {
        std::u16string result;
        eachNode(document().stories->find(story)->blocks, [&result]([[maybe_unused]] const auto& node) {
            if constexpr (requires { node->text; })
                result += node->text;
        });
        return result;
    }
    // The text of the header that each section shows, "-" for none.
    std::u16string headers() const {
        std::u16string result;
        for (std::size_t i = 0; i < sectionsOf(document()).size(); ++i) {
            const auto story = headerFooterOf(document(), i, StoryKind::Header, PagePart::Default);
            result += (i > 0 ? u" " : u"") + (story ? text(*story) : u"-");
        }
        return result;
    }

    std::unique_ptr<Editor> editor;
};

} // namespace

// --- Properties

TEST_CASE("the sections of a document are in reading order") {
    const Session s(u"{a} {b}S W({c}S) {^d}");
    const std::vector<SectionEnd> all = sectionsOf(s.document());
    REQUIRE(all.size() == 3);
    CHECK(widthOf(all[1].props) == 2);
    CHECK(all[2].paragraph == BlockId{});
    CHECK(sectionAt(s.document(), {all[0].paragraph, 0}) == 0);
    CHECK(sectionAt(s.document(), {all[1].paragraph, 1}) == 1);
    CHECK(sectionAt(s.document(), s.editor->selection().head) == 2);
}

TEST_CASE("section formatting changes the touched sections, or all") {
    const auto widthsAfter = [](std::u16string_view text, SectionScope scope) {
        Session s(text);
        const Selection selection = s.editor->selection();
        s.run(applySectionProps(s.editor->context(), SectionPropsPatch().set(&SectionProps::pageWidth, 9),
                                scope));
        CHECK(s.editor->selection() == selection);
        std::string result;
        for (const SectionEnd& each : sectionsOf(s.document()))
            result += std::to_string(widthOf(each.props));
        return result;
    };
    CHECK(widthsAfter(u"{a^b}S {c}S {d}", SectionScope::Selected) == "923");
    CHECK(widthsAfter(u"{ab}S {c}S {d^}", SectionScope::Selected) == "129");
    CHECK(widthsAfter(u"{ab}S T({c]c}) {}S {d[}", SectionScope::Selected) == "199");
    CHECK(widthsAfter(u"{ab}S {c^}S {d}", SectionScope::Document) == "999");
}

TEST_CASE("each section can get formatting that depends on its own") {
    Session s(u"{a}S {b^}S {c}");
    const Document before = s.document();
    s.run(applySectionProps(
        s.editor->context(),
        [](const SectionProps& old) {
            SectionProps now = old;
            now.pageWidth = 10 + old.pageWidth.value_or(0);
            now.headerDefault = StoryId{77}; // not by this command
            return now;
        },
        SectionScope::Document));
    const std::vector<SectionEnd> all = sectionsOf(s.document());
    for (std::size_t i = 0; i < all.size(); ++i) {
        CHECK(widthOf(all[i].props) == static_cast<Emu>(11 + i));
        CHECK_FALSE(all[i].props->headerDefault);
    }
    REQUIRE(s.editor->undo()); // one step
    CHECK(s.document() == before);
}

TEST_CASE("tracked section formatting records the first old properties once, without headers") {
    for (const std::u16string_view text : {u"{a^}S {b}", u"{a}S {^b}"}) {
        Session s(text);
        s.edit(0);
        s.run(applySectionProps(
            s.editor->context(),
            SectionPropsPatch().set(&SectionProps::headerDefault, StoryId{77}).set(&SectionProps::gutter, 1),
            SectionScope::Document));
        const Document start = s.document();
        s.editor->setTracking(true);
        s.editor->setAuthor(u"Ann");
        for (const Emu width : {7, 8})
            s.run(applySectionProps(s.editor->context(),
                                    SectionPropsPatch().set(&SectionProps::pageWidth, width),
                                    SectionScope::Document));
        for (const SectionEnd& each : sectionsOf(s.document())) {
            REQUIRE(each.props->propsChange);
            CHECK(widthOf(each.props->propsChange->old) <= 2);
            CHECK_FALSE(each.props->propsChange->old->headerDefault);
        }
        const Document marked = s.document();
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
        CHECK(s.document() == start);
        REQUIRE(s.editor->undo());
        CHECK(s.document() == marked);
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Accept));
        for (const SectionEnd& each : sectionsOf(s.document())) {
            CHECK_FALSE(each.props->propsChange);
            CHECK(widthOf(each.props) == 8);
        }
    }
}

TEST_CASE("a tracked change back of a section leaves no record") {
    Session s(u"{a^}", u"Ann");
    const Document start = s.document();
    for (const Emu width : {7, 1})
        s.run(applySectionProps(s.editor->context(), SectionPropsPatch().set(&SectionProps::pageWidth, width),
                                SectionScope::Selected));
    CHECK(s.document() == start);
}

TEST_CASE("the look of sections has what they share") {
    Session s(u"{a^}S {b}");
    s.run(applySectionProps(s.editor->context(), SectionPropsPatch().set(&SectionProps::landscape, true),
                            SectionScope::Document));
    CHECK(sectionLookOf(s.editor->context(), SectionScope::Selected).pageWidth == 1);
    const SectionProps all = sectionLookOf(s.editor->context(), SectionScope::Document);
    CHECK_FALSE(all.pageWidth);
    CHECK(all.landscape == true);
}

// --- Breaks

TEST_CASE("in a header that several sections show the caller says which one is meant") {
    Session s(u"{a^}S {b}S {c}");
    s.edit(0); // the caret is in it now
    const auto change = [&s](SectionScope scope, std::size_t section) {
        s.run(applySectionProps(s.editor->context(), SectionPropsPatch().set(&SectionProps::pageWidth, 9),
                                scope, section));
        std::vector<Emu> result;
        for (const SectionEnd& each : sectionsOf(s.document()))
            result.push_back(widthOf(each.props));
        return result;
    };
    CHECK(sectionLookOf(s.editor->context(), SectionScope::Selected, 1).pageWidth == 2);
    CHECK(sectionLookOf(s.editor->context(), SectionScope::Selected, 3) == SectionProps{});
    CHECK(change(SectionScope::Selected, 3) == std::vector<Emu>{1, 2, 3}); // there is none
    CHECK(change(SectionScope::Selected, 1) == std::vector<Emu>{1, 9, 3});
    CHECK(change(SectionScope::Document, 1) == std::vector<Emu>{9, 9, 9});
}

TEST_CASE("a page break replaces the selection") {
    check(u"{a[b]c}", pageBreak, u"{a%^c}");
    check(u"{^}", pageBreak, u"{%^}");
    check(u"{a[b} {c]d}", pageBreak, u"{a%^d}");
    check(u"{a[b]c}", pageBreak, u"{a-b-+%^+c}", StoryKind::Body, u"Ann");
}

TEST_CASE("a page break is refused where no page can end") {
    const auto isRefused = [](const Marked& marked) {
        Editor editor(marked.document);
        REQUIRE(editor.setSelection(marked.selection).ok());
        return !insertPageBreak(editor.context()).ok();
    };
    CHECK(isRefused(parse(u"T({a^}) {}")));
    const Marked header = parse(u"{a^}");
    CHECK(isRefused({movedTo(StoryKind::Header, header.document), header.selection}));
    CHECK_FALSE(isRefused(parse(u"W({a^}) {}")));
}

TEST_CASE("a section break ends the paragraph and the section at the caret") {
    check(u"{a^b} {c}", sectionBreak, u"{a}S {^b} {c}");
    check(u"{ab^} {c}", sectionBreak, u"{ab}S {^} {c}");
    check(u"H{ab^} {c}", sectionBreak, u"H{ab}S N{^} {c}");
    check(u"{a[b} {c]d}", sectionBreak, u"{a}S {^d}");
    check(u"n1{^} {c}", sectionBreak, u"n1{}S n1{^} {c}"); // it does not end the list
    check(u"W({a^b}) {c}", sectionBreak, u"W({a}S {^b}) {c}");
    check(u"{a^b} {c}", sectionBreak, u"{a}+S {^b} {c}", StoryKind::Body, u"Ann");
}

TEST_CASE("a section break is refused where no section can end") {
    const auto isRefused = [](const Marked& marked) {
        Editor editor(marked.document);
        REQUIRE(editor.setSelection(marked.selection).ok());
        return !insertSectionBreak(editor.context()).ok();
    };
    CHECK(isRefused(parse(u"T({a^}) {}")));
    CHECK(isRefused(parse(u"F({a^}) {}")));
    CHECK(isRefused(parse(u"{a(b^c)d}")));
    const Marked header = parse(u"{a^}");
    CHECK(isRefused({movedTo(StoryKind::Header, header.document), header.selection}));
}

TEST_CASE("the text before a new section break keeps its section, and what follows starts like it") {
    SectionProps second = wide(5);
    second.start = SectionStart::Continuous;
    second.pageNumberStart = 4;
    second.columnCount = 2;
    for (const std::u16string_view author : {u"", u"Ann"}) {
        Session s(u"{a}S {b^c} {d}S {e}");
        s.edit(1);
        s.type(u"head");
        SectionProps own = second;
        own.headerDefault = headerFooterOf(s.document(), 1, StoryKind::Header, PagePart::Default);
        const Document start = withSections(s.document(), {wide(1), own, wide(3)});
        const BlockId middle = blockId(body(start).at(1));
        s.start(start, {{middle, 1}, {middle, 1}}, author);
        s.run(sectionBreak(s.editor->context()));
        const std::vector<SectionEnd> all = sectionsOf(s.document());
        REQUIRE(all.size() == 4);
        CHECK(all[1].paragraph == middle);
        CHECK(*all[1].props == own);
        CHECK(all[2].props->start == SectionStart::NextPage);
        CHECK_FALSE(all[2].props->pageNumberStart);
        CHECK(all[2].props->columnCount == 2U);
        CHECK(*all[3].props == wide(3));
        CHECK(s.headers() == u"- head head head");
        CHECK(isLinkedToPrevious(s.document(), 2, StoryKind::Header, PagePart::Default));
        if (author.empty())
            continue;
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
        CHECK(s.document() == start);
    }
}

TEST_CASE("a section break in the place of a tracked deletion passes over deleted ones") {
    for (const std::u16string_view author : {u"", u"Ann"}) {
        Session s(u"W({a[b}) {c}S W({d]e}S) {f}", author);
        s.run(sectionBreak(s.editor->context()));
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Accept));
        const std::vector<SectionEnd> all = sectionsOf(s.document());
        REQUIRE(all.size() == 3);
        CHECK(widthOf(all[0].props) == 2); // as if the deletion had come first
        CHECK(widthOf(all[1].props) == 2);
    }
}

TEST_CASE("deleting a new section break leaves the header") {
    Session s(u"{a^b}");
    s.edit(0);
    s.type(u"head");
    const Position place{blockId(body(s.document()).front()), 1};
    REQUIRE(s.editor->setSelection({place, place}).ok());
    s.run(sectionBreak(s.editor->context()));
    CHECK(s.headers() == u"head head");
    s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
    CHECK(s.headers() == u"head");
}

TEST_CASE("a section break over another one keeps the header, tracked as well") {
    // In a list, which has to start with a paragraph, the new break comes before the deleted one.
    for (const std::u16string_view text : {u"W({a[%} {b}S F({c]d} {e}))", u"{a[b} {c}S {d]e}"}) {
        for (const std::u16string_view author : {u"", u"Ann"}) {
            Session s(text, author);
            const Selection selection = s.editor->selection();
            s.edit(0);
            s.type(u"head");
            s.editor->setTracking(false);
            s.run(resolveRevisions(s.editor->context(), {}, Resolution::Accept));
            s.editor->setTracking(!author.empty());
            REQUIRE(s.editor->setSelection(selection).ok());
            const Document before = s.document();
            s.run(sectionBreak(s.editor->context()));
            CHECK(s.headers() == (author.empty() ? u"head head" : u"head head head"));
            if (!author.empty()) {
                s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
                CHECK(s.document() == before);
                REQUIRE(s.editor->undo());
            }
            s.run(resolveRevisions(s.editor->context(), {}, Resolution::Accept));
            CHECK(s.headers() == u"head head");
        }
    }
}

TEST_CASE("text or a break put in before a deleted break leaves the header of the section") {
    for (const int edit : {0, 1, 2}) {
        Session s(u"{e^}S {aa}S {b}S {c}", u"Ann");
        s.editor->setTracking(false);
        s.edit(0);
        s.type(u"k");
        s.edit(2);
        s.type(u"l"); // in a copy of the other one
        CHECK(s.headers() == u"k k lk lk");
        const auto caretIn = [&s](std::size_t paragraph, std::uint32_t offset) {
            const Position place{blockId(body(s.document()).at(paragraph)), offset};
            REQUIRE(s.editor->setSelection({place, place}).ok());
        };
        s.editor->setTracking(true);
        caretIn(3, 0);
        s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
        s.editor->setTracking(edit != 2);
        caretIn(1, 1);
        if (edit == 0) {
            const Document source = parse(u"{p} {q}").document;
            s.run(pasteSlice(s.editor->context(), copySlice(source, {{{1}, 0}, {{2}, 1}})).value());
            CHECK(s.headers() == u"k k lk lk");
        } else {
            s.run(sectionBreak(s.editor->context()));
            CHECK(s.headers() == u"k k k lk lk");
        }
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
        CHECK(s.headers() == (edit == 2 ? u"k k k lk lk" : u"k k lk lk"));
    }
}

TEST_CASE("a new break takes the header of its section, also if the end of that is marked as deleted") {
    for (const bool isTracking : {false, true}) {
        Session s(u"{aa}S {^b}S {c}", u"Ann");
        const Selection selection = s.editor->selection();
        s.edit(1);
        REQUIRE(s.editor->setSelection(selection).ok());
        s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
        s.editor->setTracking(isTracking);
        const Position place{blockId(body(s.document()).front()), 1};
        REQUIRE(s.editor->setSelection({place, place}).ok());
        CHECK(s.headers() == u"-  "); // the first has none, the others an empty one
        s.run(sectionBreak(s.editor->context()));
        CHECK(s.headers() == u"- -  ");
        CHECK(widthOf(sectionsOf(s.document()).front().props) == 1);
    }
}

TEST_CASE("a new break takes the page of its section, whose own break stays for want of a next paragraph") {
    for (const bool isTracking : {false, true}) {
        Session s(u"W(W({[a}) {b}S) T({c]}) {d}", u"Ann");
        s.editor->setTracking(isTracking);
        s.run(sectionBreak(s.editor->context()));
        CHECK(widthOf(sectionsOf(s.document()).front().props) == 1);
    }
}

TEST_CASE("the section that stays when a break goes shows the header it did before") {
    const auto caretIn = [](Session& s, std::size_t paragraph) {
        const Position place{blockId(body(s.document()).at(paragraph)), 0};
        REQUIRE(s.editor->setSelection({place, place}).ok());
    };
    const auto deleteBreakBefore = [&](Session& s, std::size_t paragraph) {
        caretIn(s, paragraph);
        s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
    };
    SECTION("the only one, made after the break") {
        Session s(u"{a^} {b}");
        s.run(sectionBreak(s.editor->context()));
        const StoryId head = s.edit(0);
        s.type(u"head");
        CHECK(s.headers() == u"head head");
        deleteBreakBefore(s, 1);
        CHECK(s.headers() == u"head");
        CHECK(s.document().stories->find(head));
    }
    SECTION("the second of two, and the one that nothing shows any more goes") {
        Session s(u"{a^}S {b}S {c}S {d}");
        const StoryId first = s.edit(0);
        s.type(u"x");
        s.edit(1);
        s.type(u"y");
        CHECK(s.headers() == u"x yx yx yx");
        deleteBreakBefore(s, 2);
        CHECK(s.headers() == u"x yx yx");
        CHECK(s.document().stories->find(first));
        deleteBreakBefore(s, 1);
        CHECK(s.headers() == u"yx yx");
        CHECK_FALSE(s.document().stories->find(first));
    }
    SECTION("each kind and part") {
        Session s(u"{a^}S {b}");
        for (const StoryKind kind : {StoryKind::Header, StoryKind::Footer})
            for (const PagePart part : {PagePart::Default, PagePart::First, PagePart::Even})
                s.edit(0, kind, part);
        const std::size_t count = s.document().stories->size();
        const SectionProps shown = *sectionsOf(s.document()).front().props;
        deleteBreakBefore(s, 1);
        const SectionProps& now = *s.document().finalSection;
        CHECK(now.headerDefault == shown.headerDefault);
        CHECK(now.headerFirst == shown.headerFirst);
        CHECK(now.headerEven == shown.headerEven);
        CHECK(now.footerDefault == shown.footerDefault);
        CHECK(now.footerFirst == shown.footerFirst);
        CHECK(now.footerEven == shown.footerEven);
        CHECK(s.document().stories->size() == count);
    }
    SECTION("a break that stays at the end of a content control") {
        Session s(u"W({a[b} {c} {d}S) {e}S {f]g}");
        const Selection selection = s.editor->selection();
        s.edit(1);
        s.type(u"x");
        REQUIRE(s.editor->setSelection(selection).ok());
        CHECK(s.headers() == u"- x x");
        s.type(u"z");
        CHECK(s.headers() == u"- x");
    }
    SECTION("text, a break and a paste in the place of breaks") {
        for (const int edit : {0, 1, 2}) {
            Session s(u"{a^}S {b}S {} {c}S {d}");
            s.edit(0);
            s.type(u"x");
            s.edit(1);
            s.type(u"y");
            const BlockList& all = body(s.document());
            REQUIRE(s.editor->setSelection({{blockId(all.at(0)), 1}, {blockId(all.at(3)), 0}}).ok());
            if (edit == 0) {
                s.type(u"z");
                CHECK(s.headers() == u"yx yx");
            } else if (edit == 1) {
                s.run(sectionBreak(s.editor->context()));
                CHECK(s.headers() == u"yx yx yx");
            } else {
                const Document source = parse(u"{p} {q}").document;
                const Slice slice = copySlice(source, {{{1}, 0}, {{2}, 1}});
                s.run(pasteSlice(s.editor->context(), slice).value());
                CHECK(s.headers() == u"yx yx");
            }
        }
    }
}

TEST_CASE("headers stay when tracked changes take a section break away") {
    Session s(u"{a^} {b}", u"Ann");
    s.run(sectionBreak(s.editor->context()));
    s.edit(0);
    s.type(u"head");
    const Document inserted = s.document();
    const Selection inHeader = s.editor->selection();

    s.run(resolveRevisions(
        s.editor->context(),
        RevisionFilter{
            TextRange{{blockId(body(inserted).front()), 0}, {blockId(body(inserted).back()), 0}}, {}, {}},
        Resolution::Reject));
    CHECK(sectionsOf(s.document()).size() == 1);
    CHECK(s.headers() == u"head");

    // Accepting a deletion that somebody else marked. The selection is in the header that goes.
    s.start(inserted, inHeader, u"Bo");
    const StoryId second = s.edit(1);
    s.type(u"y");
    const BlockList& all = body(s.document());
    const Position end{blockId(all.at(1)), 0};
    REQUIRE(s.editor->setSelection({end, end}).ok());
    s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
    CHECK(sectionsOf(s.document()).size() == 2);
    REQUIRE(s.editor->setSelection(inHeader).ok());
    s.run(resolveRevisions(s.editor->context(), {}, Resolution::Accept));
    CHECK(sectionsOf(s.document()).size() == 1);
    CHECK(headerFooterOf(s.document(), 0, StoryKind::Header, PagePart::Default) == second);
    CHECK(s.document().stories->size() == 2);
    CHECK(s.editor->selection().head.block == blockId(body(s.document()).front()));
}

TEST_CASE("pasted sections leave the header of the text around them") {
    const auto place = [](const Session& s, std::size_t paragraph, std::uint32_t offset) {
        return Position{blockId(body(s.document()).at(paragraph)), offset};
    };
    const auto caretIn = [&place](Session& s, std::size_t paragraph, std::uint32_t offset) {
        const Position at = place(s, paragraph, offset);
        REQUIRE(s.editor->setSelection({at, at}).ok());
    };
    for (const std::u16string_view author : {u"", u"Ann"}) {
        const auto paste = [](Session& s, const Slice& slice) {
            DropReport dropped;
            const Document before = s.document();
            s.run(pasteSlice(s.editor->context(), slice, &dropped).value());
            if (s.editor->context().tracking) {
                const Document now = s.document();
                s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
                CHECK(std::ranges::equal(
                    sectionsOf(s.document()), sectionsOf(before), {},
                    [](const SectionEnd& each) { return *each.props; },
                    [](const SectionEnd& each) { return *each.props; }));
                REQUIRE(s.editor->undo());
                CHECK(s.document() == now);
            }
            return dropped[Dropped::HeadersAndFooters];
        };
        SECTION(author.empty() ? "in the only section" : "in the only section, tracked") {
            const Document source = parse(u"{p}S {q}").document;
            const Slice slice = copySlice(source, {{{1}, 0}, {{2}, 1}});
            for (const std::uint32_t offset : {0U, 1U}) {
                Session s(u"{ab^}", author);
                s.edit(0);
                s.type(u"h");
                caretIn(s, 0, offset);
                CHECK(paste(s, slice) == 0);
                CHECK(s.headers() == u"h h");
            }
        }
        SECTION(author.empty() ? "with headers of their own" : "with headers of their own, tracked") {
            Session s(u"{a^}S {b}S {cd}S {ef}", author);
            for (const auto& [section, text] : {std::pair(0, u"x"), {2, u"y"}}) {
                s.edit(static_cast<std::size_t>(section));
                s.editor->setTracking(false);
                s.type(text);
                s.editor->setTracking(!author.empty());
            }
            CHECK(s.headers() == u"x x yx yx");
            const Slice slice = copySlice(s.document(), {place(s, 0, 0), place(s, 2, 0)}); // both show x
            // The section names its header, so the pasted ones can have theirs, but for the text before them.
            caretIn(s, 2, 1);
            CHECK(paste(s, slice) == 0);
            CHECK(s.headers() == u"x x yx x yx yx");
            REQUIRE(s.editor->undo());
            caretIn(s, 2, 0);
            CHECK(paste(s, slice) == 0);
            CHECK(s.headers() == u"x x x x yx yx");
            REQUIRE(s.editor->undo());
            // It is linked, and must not come to show theirs.
            caretIn(s, 3, 1);
            CHECK(paste(s, slice) == 1);
            CHECK(s.headers() == u"x x yx yx yx yx");
        }
    }
}

TEST_CASE("a new section over a break shows the header of the section behind, also if the one before does") {
    for (const bool isPaste : {false, true}) {
        Session s(u"{a}S {b[}S {]c}");
        const Selection selection = s.editor->selection();
        s.edit(0);
        s.type(u"x");
        s.edit(1);
        s.type(u"y");
        SectionProps last = wide(3);
        last.headerDefault = headerFooterOf(s.document(), 0, StoryKind::Header, PagePart::Default);
        Document document = s.document();
        document.finalSection = ref(last);
        s.start(document, selection, {});
        CHECK(s.headers() == u"x yx x");
        if (isPaste) {
            const Document source = parse(u"{p}S {q}").document;
            const Slice slice = copySlice(source, {{{1}, 0}, {{2}, 1}});
            s.run(pasteSlice(s.editor->context(), slice).value());
        } else {
            s.run(sectionBreak(s.editor->context()));
        }
        CHECK(s.headers() == u"x x x");
    }
}

TEST_CASE("a new section over a break inherits its header if the section that went showed the same") {
    Session s(u"{a}S {b[}S {]c}S {d}");
    const Selection selection = s.editor->selection();
    s.edit(0);
    s.type(u"x");
    s.start(s.document(), selection, {});
    const Document source = parse(u"{p}S {q}").document;
    s.run(pasteSlice(s.editor->context(), copySlice(source, {{{1}, 0}, {{2}, 1}})).value());
    CHECK(s.headers() == u"x x x x");
    const std::vector<SectionEnd> sections = sectionsOf(s.document());
    CHECK(std::ranges::count_if(sections, [](const SectionEnd& section) {
              return section.props->headerDefault.has_value();
          }) == 1);
}

TEST_CASE("only rejecting leaves out a header that a tracked new section has brought") {
    SECTION("deleting the break keeps it") {
        for (const std::u16string_view author : {u"", u"Ann"}) {
            Session s(u"{a^}S {b}S {c}");
            const StoryId head = s.edit(0);
            s.type(u"h");
            // The first section is new and tracked, the second is linked to it, and the last names it as
            // well.
            Document document = s.document();
            SectionProps last = *document.finalSection;
            last.headerDefault = head;
            document.finalSection = ref(last);
            document = withBody(
                document,
                withParagraph(body(document), blockId(body(document).at(0)), [](Paragraph& paragraph) {
                    RevisionMarks marks;
                    marks.inserted = ChangeMark{ref(RevisionInfo{u"Ann", "2026"}), {}};
                    paragraph.mark.marks = ref(marks);
                }));
            const Position place{blockId(body(document).at(1)), 0};
            s.start(document, {place, place}, author);
            CHECK(s.headers() == u"h h h");
            s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
            CHECK(s.headers() == u"h h");
        }
    }
    SECTION("without tracking also where the end of the next section is marked as deleted") {
        Session s(u"{a}S {^b}S {c}", u"Ann");
        const Selection selection = s.editor->selection();
        const StoryId head = s.edit(0);
        s.editor->setTracking(false);
        s.type(u"h");
        Document document = s.document();
        SectionProps last = *document.finalSection;
        last.headerDefault = head;
        document.finalSection = ref(last);
        const Ref<RevisionInfo> bo = ref(RevisionInfo{u"Bo", "2026"});
        const auto mark = [&](std::size_t index, const RevisionMarks& marks) {
            document =
                withBody(document, withParagraph(body(document), blockId(body(document).at(index)),
                                                 [&](Paragraph& each) { each.mark.marks = ref(marks); }));
        };
        mark(0, {ChangeMark{bo, {}}, {}, {}});
        mark(1, {{}, ChangeMark{bo, {}}, {}});
        s.start(document, selection, {});
        CHECK(s.headers() == u"h h h");
        s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
        CHECK(s.headers() == u"h h");
    }
    SECTION("rejecting does not give it to a section that never showed it") {
        // In a list, which has to start with a paragraph, the new break comes before the deleted one.
        Session s(u"W({a[%} {b}S F({c]d} {e}))", u"Ann");
        const Selection selection = s.editor->selection();
        s.edit(1);
        s.editor->setTracking(false);
        s.type(u"y");
        s.editor->setTracking(true);
        REQUIRE(s.editor->setSelection(selection).ok());
        const Document before = s.document();
        s.run(sectionBreak(s.editor->context()));
        CHECK(s.headers() == u"y y y");
        const Document inserted = s.document();
        s.run(resolveRevisions(s.editor->context(), {}, Resolution::Reject));
        CHECK(s.headers() == u"- y");
        CHECK(s.document() == before);
        // The same if the break is deleted first: what is behind it is marked as deleted.
        REQUIRE(s.editor->undo());
        CHECK(s.document() == inserted);
        s.run(deleteSelection(s.editor->context(), DeleteUnit::GraphemeBefore));
        CHECK(s.headers() == u"- y");
    }
}

// --- Headers and footers

TEST_CASE("a section without a header gets an empty one, which the next sections show") {
    Session s(u"{a}S {b^}S {c}");
    s.edit(1);
    s.type(u"x");
    CHECK(s.headers() == u"- x x");
    CHECK_FALSE(isLinkedToPrevious(s.document(), 1, StoryKind::Header, PagePart::Default));
    CHECK(isLinkedToPrevious(s.document(), 2, StoryKind::Header, PagePart::Default));
    CHECK_FALSE(headerFooterOf(s.document(), 1, StoryKind::Footer, PagePart::Default));
    CHECK_FALSE(headerFooterOf(s.document(), 1, StoryKind::Header, PagePart::First));
    // It is its own already, so nothing changes.
    const Document before = s.document();
    s.edit(1);
    CHECK(s.document() == before);
}

TEST_CASE("each kind and part has a story of its own") {
    Session s(u"{a^}");
    std::vector<StoryId> all;
    for (const StoryKind kind : {StoryKind::Header, StoryKind::Footer})
        for (const PagePart part : {PagePart::Default, PagePart::First, PagePart::Even}) {
            const StoryId story = s.edit(0, kind, part);
            CHECK(std::ranges::find(all, story) == all.end());
            all.push_back(story);
        }
    CHECK(s.document().finalSection->footerEven == all.back());
}

TEST_CASE("a new header has the style with that name") {
    Session s(u"{a^}");
    Document document = s.document();
    StyleSheet sheet = *document.styles;
    Style style;
    style.id = "Kopf";
    style.name = u"Header";
    sheet.styles.push_back(ref(style));
    document.styles = ref(sheet);
    s.start(document, s.editor->selection(), {});
    const StoryId header = s.edit(0);
    const StoryId footer = s.edit(0, StoryKind::Footer);
    CHECK(get<Paragraph>(s.document().stories->find(header)->blocks, 0).props->style == "Kopf");
    CHECK_FALSE(get<Paragraph>(s.document().stories->find(footer)->blocks, 0).props->style);
}

TEST_CASE("making a linked header the section's own copies it with new IDs") {
    const Marked marked = parse(u"H{a*b*(cd)<3x=3y>3} T({e}) {-f-+g^+}");
    Document document = movedTo(StoryKind::Header, marked.document);
    AnchorRecord mark{{{50},
                       AnchorKind::Bookmark,
                       {blockId(body(marked.document).at(0)), 0},
                       {blockId(body(marked.document).at(0)), 1}},
                      ref(AnchorPayload{u"_hidden", {}, {}, {}})};
    REQUIRE(applyStep(document, SetAnchor{mark.anchor.id, mark}).ok());
    Paragraph end = p(u"first");
    end.id = {200000};
    end.mark.sectionBreak = ref(only(&SectionProps::headerDefault, StoryId{3}));
    document = withBody(document, body(document).insert(0, std::vector<Block>{ref(end)}));
    REQUIRE(validate(document).empty());
    Session s(u"{^}");
    s.start(document, {{{100000}, 0}, {{100000}, 0}}, u"Ann");

    const StoryId copy = s.edit(1);
    CHECK(copy != StoryId{3});
    CHECK(headerFooterOf(s.document(), 0, StoryKind::Header, PagePart::Default) == StoryId{3});
    CHECK(*s.document().stories->find({3}) == *document.stories->find({3}));
    CHECK(s.text(copy) == u"ab" + s.text({3}).substr(2, 7) + u"eg");
    const Paragraph& head = get<Paragraph>(s.document().stories->find(copy)->blocks, 0);
    CHECK(head.props->style == "Heading");
    CHECK(head.runs.at(1).props->bold == true);
    CHECK(s.document().anchors->size() == 4); // the bookmark and the control, twice
    // Typing in the copy leaves the original alone.
    s.type(u"new");
    CHECK(*s.document().stories->find({3}) == *document.stories->find({3}));
}

TEST_CASE("a section that is linked again shows the header before, and its own goes") {
    Session s(u"{a}S {b^}S {c}");
    const StoryId first = s.edit(0);
    s.type(u"x");
    const StoryId second = s.edit(1);
    s.type(u"y");
    CHECK(s.headers() == u"x yx yx");
    s.link(1);
    CHECK(s.headers() == u"x x x");
    CHECK_FALSE(s.document().stories->find(second));
    CHECK(s.editor->selection().head.block == s.first(first)); // it was in the story that went
    REQUIRE(s.editor->undo());
    CHECK(s.headers() == u"x yx yx");
    CHECK(s.editor->selection().head.block == s.first(second));

    s.link(1);
    s.link(1); // nothing to do
    s.link(0); // the first section has none before it
    CHECK(s.headers() == u"- - -");
    CHECK(s.document().stories->size() == 1);
    CHECK(s.editor->selection().head.block == blockId(body(s.document()).front()));
}

TEST_CASE("an own header leaves another one of a later section alone") {
    Session s(u"{a^}S {b}S {c}S {d}");
    for (const std::size_t section : {0U, 2U, 1U}) {
        s.edit(section);
        s.type(section == 0 ? u"x" : section == 1 ? u"y" : u"z");
    }
    CHECK(s.headers() == u"x yx zx zx");
    s.link(1);
    CHECK(s.headers() == u"x x zx zx");
}

TEST_CASE("sections that name the same story as the one before are linked to it") {
    Session s(u"{a^b}");
    s.edit(0);
    s.type(u"x");
    for (int i = 0; i < 2; ++i) {
        const Position place{blockId(body(s.document()).front()), 1};
        REQUIRE(s.editor->setSelection({place, place}).ok());
        s.run(sectionBreak(s.editor->context()));
    }
    REQUIRE(sectionsOf(s.document()).size() == 3);
    s.edit(1);
    s.type(u"y");
    CHECK(s.headers() == u"x yx yx");
    s.link(1);
    CHECK(s.headers() == u"x x x");
    s.edit(0);
    s.type(u"z");
    CHECK(s.headers() == u"zx zx zx");
}

TEST_CASE("a story that a tracked change of a section still names stays") {
    Session s(u"{a^}");
    const StoryId story = s.edit(0);
    Document document = s.document();
    SectionProps props = *document.finalSection;
    props.propsChange =
        ref(PropsChange<SectionProps>{ref(RevisionInfo{u"Bo", "2026"}), document.finalSection});
    document.finalSection = ref(props);
    const BlockId first = blockId(body(document).front());
    s.start(document, {{first, 0}, {first, 0}}, {});
    s.link(0);
    CHECK(s.document().stories->find(story));
}

TEST_CASE("commands on headers refuse what is no header and no section") {
    Session s(u"{a^}");
    CHECK_FALSE(editHeaderFooter(s.editor->context(), 1, StoryKind::Header, PagePart::Default).ok());
    CHECK_FALSE(editHeaderFooter(s.editor->context(), 0, StoryKind::Body, PagePart::Default).ok());
    CHECK_FALSE(linkHeaderFooter(s.editor->context(), 1, StoryKind::Header, PagePart::Default).ok());
    CHECK_FALSE(headerFooterOf(s.document(), 1, StoryKind::Header, PagePart::Default));
}

TEST_CASE("other headers for even pages are a setting of the document") {
    Session s(u"{a^}");
    s.run(setEvenAndOddHeaders(s.editor->context(), true));
    CHECK(s.document().settings->evenAndOddHeaders);
    CHECK(setEvenAndOddHeaders(s.editor->context(), true).steps.empty());
}

} // namespace de::test::sections
