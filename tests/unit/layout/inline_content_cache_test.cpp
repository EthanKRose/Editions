#include "layout/inline_content_cache.h"

#include "support/fields.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

using enum RevisionView;

// A cache with the paragraph it is asked for.
struct Asked {
    Document document;
    Ref<Paragraph> paragraph;
    DerivedData derived;
    StyleResolver resolver;
    InlineContentCache cache;

    explicit Asked(Document asked, std::size_t bytes = InlineContentCache::defaultBytes)
        : document(std::move(asked)), paragraph(std::get<Ref<Paragraph>>(body(document).at(0))),
          derived(computeDerivedData(document)), cache(bytes) {}

    Ref<InlineContent> get(RevisionView view = AllMarkup, const TablePlace& place = {}) {
        return cache.get(document, paragraph, derived, view, resolver, place);
    }
};

} // namespace

TEST_CASE("the same paragraph gives the same object, another one its own") {
    Asked asked(doc(p({r(u"a"), seq(), field(FieldKind::Page, u"PAGE", {}, u"7")})));
    const Ref<InlineContent> first = asked.get();
    CHECK(first->text == u"a17");
    CHECK(asked.get() == first);
    asked.derived = computeDerivedData(asked.document); // new, but with equal values
    CHECK(asked.get() == first);

    asked.paragraph = ref(p(u"b"));
    CHECK(asked.get()->text == u"b");
    CHECK(asked.cache.size() == 2);
}

TEST_CASE("a field in capitals is known again") {
    const RunProps caps = only(&RunProps::caps, true);
    Field number;
    number.spec = {FieldKind::Seq, u" SEQ a \\* alphabetic ", u"a", false};
    number.cached = slice({r(u"x", caps)});
    Asked asked(doc(p({r(u"x"), obj(number)})));
    const Ref<InlineContent> first = asked.get();
    CHECK(first->text == u"xA");
    CHECK(asked.get() == first);
}

TEST_CASE("the cache keeps its keys alive") {
    Asked asked(doc(p(u"a")));
    const std::weak_ptr<const Paragraph> paragraph = asked.paragraph = ref(p(u"b"));
    asked.get();
    asked.paragraph = nullptr;
    CHECK_FALSE(paragraph.expired());
}

TEST_CASE("each change of a field's value counts while the paragraph stays the same") {
    Asked asked(doc(p({r(u"a"), field(FieldKind::PageRef, u"PAGEREF x", u"x", u"7")})));
    CHECK(asked.get()->text == u"a7");
    FieldValue& value = asked.derived.pageValues[{BlockId{1}, 1}];
    value = {u"7", false}; // the same text, but in one look and no longer the saved result
    CHECK_FALSE(asked.get()->fields.at(0).isSaved);
    value.text = u"8";
    CHECK(asked.get()->text == u"a8");
    value.missingTarget = true;
    CHECK(asked.get()->looks.at(1).missingTarget);
    const Ref<InlineContent> last = asked.get();
    CHECK(asked.get() == last);
    value.text = u"Missing reference"; // the target is there, but hidden
    CHECK(asked.get()->text == u"aMissing reference");
    CHECK(asked.get() == asked.get());
    asked.derived.pageValues.clear();
    CHECK(asked.get()->text == u"a7");
    CHECK(asked.cache.size() == 1);
}

TEST_CASE("another view, style sheet, numbering or place in a table counts") {
    Asked asked(doc(p({r(u"a"), deleted(r(u"b"))})));
    CHECK(asked.get()->text == u"ab");
    CHECK(asked.get(Final)->text == u"a");
    CHECK(asked.get()->text == u"ab");

    StyleSheet sheet;
    sheet.defaultRun = ref(bold());
    asked.document.styles = ref(sheet);
    CHECK(asked.get()->spans.at(0).font.weight == 700);
    const Ref<InlineContent> before = asked.get();
    asked.document.numbering = ref(Numbering{});
    CHECK(asked.get() != before);

    Style style;
    style.id = "Striped";
    style.kind = StyleKind::Table;
    TablePartStyle part;
    part.part = TablePart::FirstRow;
    part.run = ref(only(&RunProps::italic, true));
    style.parts = {part};
    sheet.styles = {ref(style)};
    asked.document.styles = ref(sheet);
    TableProps props = only(&TableProps::style, "Striped");
    props.look = TableLook{};
    props.look->firstRow = true;
    TablePlace place{ref(props), 0, 3, 0, 1};
    CHECK(asked.get(AllMarkup, place)->spans.at(0).font.italic);
    CHECK(asked.get(AllMarkup, place) == asked.get(AllMarkup, place));
    place.row = 1;
    CHECK_FALSE(asked.get(AllMarkup, place)->spans.at(0).font.italic);
    CHECK_FALSE(asked.get()->spans.at(0).font.italic);
}

TEST_CASE("each number of a place in a table counts") {
    Asked asked(doc(p(u"a")));
    const TablePlace start{ref(TableProps{}), 1, 5, 1, 5};
    for (std::uint32_t TablePlace::* const number :
         {&TablePlace::row, &TablePlace::rows, &TablePlace::column, &TablePlace::columns}) {
        const Ref<InlineContent> before = asked.get(AllMarkup, start);
        CHECK(asked.get(AllMarkup, start) == before);
        TablePlace other = start;
        ++(other.*number);
        CHECK(asked.get(AllMarkup, other) != before);
    }
}

TEST_CASE("the size counts what the paragraph holds but does not show") {
    const auto bytes = [](const std::vector<Piece>& pieces) {
        Asked asked(doc(p(pieces)));
        asked.get();
        return asked.cache.bytes();
    };
    constexpr std::size_t large = 100'000;
    OpaqueXml xml;
    xml.xml = std::string(large, 'x');
    CHECK(bytes({obj(OpaqueInline{ref(xml), MarkerRole::None, {}})}) > large);
    Image image;
    image.original = ref(xml);
    CHECK(bytes({obj(image)}) > large);

    Piece inner = field(FieldKind::Unknown, u"X", {}, std::u16string(large, u'x'));
    inner.run.props = ref(only(&RunProps::hidden, true));
    Field outer;
    outer.cached = slice({inner});
    CHECK(bytes({obj(outer)}) > 2 * large);
    CHECK(bytes({r(u"x")}) < 10'000);
}

TEST_CASE("the cache stays within its size, and the results outlive it") {
    constexpr std::size_t limit = 200'000;
    Asked asked(doc(p(u"a")), limit);
    const Ref<InlineContent> first = asked.get();
    std::size_t most = 0;
    for (int i = 0; i < 1000; ++i) {
        asked.paragraph = ref(p(std::u16string(100, static_cast<char16_t>(u'a' + i % 26))));
        CHECK(asked.get()->text == asked.paragraph->text);
        CHECK(asked.cache.bytes() <= limit);
        most = std::max(most, asked.cache.size());
    }
    CHECK(most > 20);
    CHECK(first->text == u"a");

    asked.paragraph = ref(p(std::u16string(limit, u'x'))); // larger than the cache: shown, but not kept
    CHECK(asked.get()->text.size() == limit);
    CHECK(asked.cache.bytes() <= limit);
    CHECK(asked.get() != nullptr);
}
