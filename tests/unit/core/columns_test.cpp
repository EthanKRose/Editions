#include "core/commands/resolve_revisions.h"
#include "core/commands/sections.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Columns, and the kinds of breaks.
namespace de::test::columns {

namespace {

struct Session {
    explicit Session(const Marked& start, bool isTracking = false) : editor(start.document) {
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setAuthor(u"Ann");
        editor.setTracking(isTracking);
    }
    void run(const Result<Transaction>& transaction) {
        INFO((transaction ? std::string() : transaction.error().message));
        REQUIRE(transaction.ok());
        REQUIRE_FALSE(transaction.value().steps.empty());
        const Document before = editor.document();
        REQUIRE(editor.run(transaction.value()).ok());
        CHECK(validate(editor.document()).empty());
        const Document after = editor.document();
        REQUIRE(editor.undo());
        CHECK(editor.document() == before);
        REQUIRE(editor.redo());
        CHECK(editor.document() == after);
    }
    SectionProps section(std::size_t index = 0) const {
        return *sectionsOf(editor.document()).at(index).props;
    }

    Editor editor;
};

// 200 points between the margins.
SectionProps page() {
    SectionProps result = only(&SectionProps::pageWidth, fromPoints(300));
    result.marginLeft = result.marginRight = fromPoints(50);
    return result;
}
Marked parsed(std::u16string_view text, const SectionProps& last = page()) {
    Marked result = parse(text);
    result.document.finalSection = ref(last);
    return result;
}
SectionColumns equal(std::uint32_t count, Emu spacing, bool hasLine = false) {
    return {count, spacing, hasLine, {}};
}

Transaction columnBreak(const EditContext& context) { return insertColumnBreak(context).value(); }

} // namespace

TEST_CASE("a section break of each kind says how the section behind it starts") {
    for (const SectionStart start :
         {SectionStart::NextPage, SectionStart::Continuous, SectionStart::EvenPage, SectionStart::OddPage})
        for (const SectionStart old : {SectionStart::NextPage, SectionStart::OddPage}) {
            SectionProps props = page();
            props.start = old;
            for (const bool isTracking : {false, true}) {
                Session s(parsed(u"{a^b}", props), isTracking);
                const Document before = s.editor.document();
                s.run(insertSectionBreak(s.editor.context(), start));
                CHECK(s.section(0).start == old);
                CHECK(s.section(1).start == start);
                if (!isTracking)
                    continue;
                s.run(resolveRevisions(s.editor.context(), {}, Resolution::Reject));
                CHECK(s.editor.document() == before);
            }
        }
    Session s(parsed(u"{a^b}")); // nothing is said, which is the next page
    s.run(insertSectionBreak(s.editor.context(), SectionStart::NextPage));
    CHECK_FALSE(s.section(1).start);
}

TEST_CASE("a column break is a letter of the text of the body") {
    Session s(parsed(u"{a[x]b}"));
    s.run(insertColumnBreak(s.editor.context()));
    const Paragraph& paragraph = get<Paragraph>(body(s.editor.document()), 0);
    CHECK(paragraph.text == u"a\uFFFCb");
    CHECK(std::get<Ref<Break>>(paragraph.objects.at(0))->kind == BreakKind::Column);
    CHECK(s.editor.undoLabel() == UndoLabel::InsertColumnBreak);
    for (const auto& [text, kind] :
         {std::pair(u"T({a^}) {}", StoryKind::Body), std::pair(u"{a^}", StoryKind::Header)}) {
        Marked start = parse(text);
        start.document = movedTo(kind, start.document);
        Session other(start);
        const Result<Transaction> refused = insertColumnBreak(other.editor.context());
        REQUIRE_FALSE(refused.ok());
        CHECK(refused.error().message == "a column can only end in the text of the body, not in a table");
    }
    Session tracked(parsed(u"{a^b}"), true);
    const Document before = tracked.editor.document();
    tracked.run(columnBreak(tracked.editor.context()));
    tracked.run(resolveRevisions(tracked.editor.context(), {}, Resolution::Reject));
    CHECK(tracked.editor.document() == before);
}

TEST_CASE("columns are given to the selected section or to all") {
    Session s(parsed(u"{a}S {b^}"));
    s.run(setColumns(s.editor.context(), equal(3, fromPoints(10), true), SectionScope::Selected));
    CHECK(s.editor.undoLabel() == UndoLabel::Columns);
    CHECK_FALSE(s.section(0).columnCount);
    CHECK(s.section(1).columnCount == 3U);
    CHECK(s.section(1).columnSpacing == fromPoints(10));
    CHECK(s.section(1).columnSeparator == true);

    s.run(setColumns(s.editor.context(), {2, {}, false, {}}, SectionScope::Selected, 0U));
    CHECK(s.section(0).columnCount == 2U);
    CHECK_FALSE(s.section(0).columnSpacing);

    const std::vector<Column> unequal{{fromPoints(50), fromPoints(20)}, {fromPoints(130), 0}};
    s.run(setColumns(s.editor.context(), {1, {}, false, unequal}, SectionScope::Document));
    for (const std::size_t i : {0U, 1U}) {
        CHECK(s.section(i).unequalColumns == unequal);
        CHECK(s.section(i).columnCount == 2U);
        CHECK_FALSE(s.section(i).columnSpacing);
        CHECK_FALSE(s.section(i).columnSeparator);
    }
    s.run(setColumns(s.editor.context(), {}, SectionScope::Document));
    CHECK(s.section(1) == page());
    const Result<Transaction> same = setColumns(s.editor.context(), {}, SectionScope::Document);
    REQUIRE(same.ok());
    CHECK(same.value().steps.empty());
}

TEST_CASE("columns that do not fit are refused") {
    Session s(parsed(u"{a^}"));
    const auto reason = [&s](const SectionColumns& columns) {
        const Result<Transaction> result = setColumns(s.editor.context(), columns, SectionScope::Document);
        return result ? std::string() : result.error().message;
    };
    const std::string count = "a section has between 1 and 45 columns";
    const std::string tight = "the columns do not fit between the margins, or are narrower than half an inch";
    CHECK(reason(equal(0, 0)) == count);
    CHECK(reason(equal(46, 0)) == count);
    CHECK(reason({1, {}, false, std::vector<Column>(46)}) == count);
    CHECK(reason(equal(5, fromPoints(5))).empty()); // of 36 points
    CHECK(reason(equal(5, fromPoints(6))) == tight);
    CHECK(reason(equal(2, -1)) == tight);
    const Emu wide = fromPoints(100);
    CHECK(reason({1, {}, false, {{wide, 0}, {wide, wide}}}).empty()); // behind the last one is no space
    CHECK(reason({1, {}, false, {{wide, fromPoints(2)}, {wide, 0}}}) == tight);
    CHECK(reason({1, {}, false, {{fromPoints(35), 0}}}) == tight);
    CHECK(reason({1, {}, false, {{wide, -1}, {wide, 0}}}) == tight);
}

TEST_CASE("columns are not tracked, and rejecting an older change of the section keeps them") {
    Session s(parsed(u"{a^}"), true);
    s.run(applySectionProps(s.editor.context(),
                            SectionPropsPatch().set(&SectionProps::marginLeft, fromPoints(40)),
                            SectionScope::Selected));
    REQUIRE(s.section().propsChange);
    s.run(setColumns(s.editor.context(), equal(2, 0), SectionScope::Selected));
    s.run(resolveRevisions(s.editor.context(), {}, Resolution::Reject));
    SectionProps wanted = page();
    wanted.columnCount = 2;
    wanted.columnSpacing = 0;
    CHECK(s.section() == wanted);
    s.run(setColumns(s.editor.context(), equal(3, 0), SectionScope::Selected));
    CHECK_FALSE(s.section().propsChange);
}

} // namespace de::test::columns
