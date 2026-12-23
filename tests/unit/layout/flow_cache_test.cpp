#include "layout/flow_cache.h"

#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/layout.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>

using namespace de;
using namespace de::test;

namespace {

// Asks for the first paragraph of a document.
struct Asked {
    FakeShaper shaper;
    FlowCache cache;
    explicit Asked(std::size_t bytes = FlowCache::defaultBytes) : cache(shaper, bytes) {}

    // Whether the lines had to be made.
    bool makes(const Document& document, Emu width = pt(100), std::uint32_t notesBefore = 0) {
        const std::size_t before = shaper.shapings;
        const Leaves leaves(document);
        const Flow flow =
            cache.get(document, computeDerivedData(document), leaves.all.at(0), width, notesBefore);
        const Ref<ParagraphLayout> again =
            FlowCache(other_)
                .get(document, computeDerivedData(document), leaves.all.at(0), width, notesBefore)
                .layout;
        CHECK(flow.layout->lines.size() == again->lines.size());
        for (std::size_t i = 0; i < again->lines.size(); ++i)
            CHECK(*flow.layout->lines[i] == *again->lines[i]);
        return shaper.shapings != before;
    }

private:
    FakeShaper other_;
};

} // namespace

TEST_CASE("lines are made again only if something changed that they depend on") {
    Document document = doc(p(u"aaa bbb\tccc"));
    Asked asked;
    CHECK(asked.makes(document));
    CHECK_FALSE(asked.makes(document));
    CHECK_FALSE(asked.makes(document, pt(100), 3)); // it has no notes
    CHECK(asked.makes(document, pt(20)));
    CHECK(asked.makes(document));

    StyleSheet sheet;
    document.styles = ref(sheet); // new, but with nothing new in it
    CHECK_FALSE(asked.makes(document));
    sheet.defaultRun = ref(bold());
    document.styles = ref(sheet);
    CHECK(asked.makes(document));
    sheet.defaultParagraph = ref(only(&ParagraphProps::alignment, Alignment::Center));
    document.styles = ref(sheet);
    CHECK(asked.makes(document));
    Document empty = doc(p()); // only the look of the paragraph mark counts
    asked.makes(empty);
    const Document same = empty;
    sheet = {};
    sheet.defaultRun = ref(only(&RunProps::size, pt(30)));
    empty.styles = ref(sheet);
    asked.makes(empty); // nothing is shaped for it, but the lines are checked
    asked.makes(same);
    DocSettings settings;
    settings.defaultTabStop = pt(12);
    document.settings = ref(settings);
    CHECK(asked.makes(document));
}

TEST_CASE("the numbers of notes, list labels and the paragraph mark count for the lines") {
    Asked asked;
    const Document note = doc(p({obj(NoteRef{{2}, false})}));
    CHECK(asked.makes(note));
    CHECK_FALSE(asked.makes(note));
    CHECK(asked.makes(note, pt(100), 1));

    Document listed = doc(with(only(&ParagraphProps::numbering, NumId{1}), p(u"a")));
    NumberingLevel level;
    level.text = u"%1.";
    Numbering numbering;
    numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
    numbering.instances.push_back({{1}, {0}, {}});
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
    CHECK_FALSE(asked.makes(listed));
    numbering.abstracts[0].levels[0].text = u"(%1)";
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
    numbering.abstracts[0].levels[0].run = ref(only(&RunProps::size, pt(30)));
    listed.numbering = ref(numbering);
    CHECK(asked.makes(listed));
}

TEST_CASE("the cache of lines is bounded and keeps its keys alive") {
    Asked asked(20'000);
    for (int i = 0; i < 100; ++i) {
        CHECK(asked.makes(doc(p(std::u16string(100, u'x')))));
        CHECK(asked.cache.bytes() <= 20'000);
    }
    CHECK(asked.cache.bytes() > 0);
    // Hidden text is in no line, but the cache keeps it.
    const Document hidden = doc(p({r(u"a"), r(std::u16string(5'000, u'x'), only(&RunProps::hidden, true))}));
    Asked roomy(100'000);
    CHECK(roomy.makes(hidden));
    CHECK(roomy.cache.bytes() > 10'000);
    Asked narrow(10'000);
    CHECK(narrow.makes(hidden));
    CHECK(narrow.makes(hidden)); // too large
    const Document large = doc(p(std::u16string(10'000, u'x')));
    CHECK(asked.makes(large));
    CHECK(asked.makes(large)); // larger than all of it, so it is not kept
}
