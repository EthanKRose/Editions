#include "support/fake_shaper.h"
#include "support/fields.h"
#include "support/golden.h"
#include "support/layout.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Lines of paragraphs in columns of 100 points. A letter is 5 points wide and a line 10 high.

using namespace de;
using namespace de::test;

namespace {

class Cases {
public:
    void add(const std::string& name, const Document& document, double width = 100) {
        FakeShaper shaper;
        const Broken shown = broken(document, shaper, pt(width));
        json_ += json_.empty() ? "{\n  \"" : ",\n  \"";
        json_ += name + "\": " + golden::toJson(shown.layout, shown.content);
    }
    void add(const std::string& name, const ParagraphProps& props, Paragraph paragraph, double width = 100) {
        add(name, doc(with(props, std::move(paragraph))), width);
    }
    std::string json() const { return json_ + "\n}\n"; }

private:
    std::string json_;
};

constexpr const char16_t* words = u"one two three four five six seven eight nine";
constexpr const char16_t* hebrew =
    u"\u05D0\u05D1\u05D2 \u05D3\u05D4\u05D5 \u05D6\u05D7\u05D8 \u05D9\u05DB\u05DC "
    u"\u05DE\u05E0\u05E1 \u05E2\u05E4\u05E6";

ParagraphProps rightToLeft(ParagraphProps props = {}) {
    props.rightToLeft = true;
    return props;
}

} // namespace

TEST_CASE("golden lines: alignment and justified text") {
    Cases cases;
    for (const auto& [name, alignment] :
         {std::pair{"start", Alignment::Start}, std::pair{"center", Alignment::Center},
          std::pair{"end", Alignment::End}, std::pair{"justify", Alignment::Justify},
          std::pair{"distribute", Alignment::Distribute}}) {
        const ParagraphProps props = only(&ParagraphProps::alignment, alignment);
        cases.add(name, props, p(words));
        cases.add(std::string(name) + ", right to left", rightToLeft(props), p(hebrew), 70);
    }
    golden::check("lines-alignment", cases.json());
}

TEST_CASE("golden lines: indents") {
    Cases cases;
    ParagraphProps props;
    props.indentStart = pt(20);
    props.indentEnd = pt(10);
    cases.add("both sides", props, p(words));
    cases.add("both sides, right to left", rightToLeft(props), p(hebrew), 70);
    props.indentFirstLine = pt(15);
    cases.add("first line", props, p(words));
    props.indentFirstLine = pt(-15);
    cases.add("hanging", props, p(words));
    props.indentStart = props.indentEnd = pt(-10);
    props.indentFirstLine = {};
    cases.add("negative", props, p(words));
    golden::check("lines-indents", cases.json());
}

TEST_CASE("golden lines: line spacing") {
    Cases cases;
    const Paragraph mixed =
        p({r(u"small and "), r(u"large", only(&RunProps::size, pt(20))), r(u" words here")});
    for (const auto& [name, spacing] :
         {std::pair{"one and a half", LineSpacing{LineSpacingRule::Multiple, 360}},
          std::pair{"exactly 12", LineSpacing{LineSpacingRule::Exactly, pt(12)}},
          std::pair{"at least 12", LineSpacing{LineSpacingRule::AtLeast, pt(12)}}})
        cases.add(name, only(&ParagraphProps::lineSpacing, spacing), mixed);
    golden::check("lines-spacing", cases.json());
}

TEST_CASE("golden lines: tab stops") {
    Cases cases;
    const auto stops = [](std::vector<TabStop> each) { return only(&ParagraphProps::tabs, std::move(each)); };
    using enum TabKind;
    using enum TabLeader;
    cases.add("each kind with a leader",
              stops({{pt(30), Start, Dot},
                     {pt(80), Center, Hyphen},
                     {pt(130), End, Underscore},
                     {pt(160), Decimal, MiddleDot},
                     {pt(170), Bar, None},
                     {pt(200), Start, Heavy}}),
              p(u"ab\tstart\tcenter\tend\t12.345\tx"), 220);
    cases.add("default stops", {}, p(u"\ta\tb"));
    cases.add("a contents entry", stops({{pt(100), End, Dot}}), p(u"Title\t7"));
    cases.add("a contents entry of two lines", stops({{pt(100), End, Dot}}), p(u"A title that is long\t7"));
    cases.add("right to left", rightToLeft(stops({{pt(50), End, Dot}})), p(u"\u05D0\u05D1\t\u05D2\u05D3"));
    golden::check("lines-tabs", cases.json());
}

TEST_CASE("golden lines: list labels") {
    Cases cases;
    for (const auto& [name, suffix, alignment] :
         {std::tuple{"tab", LabelSuffix::Tab, Alignment::Start},
          std::tuple{"space", LabelSuffix::Space, Alignment::Start},
          std::tuple{"nothing, aligned to its end", LabelSuffix::Nothing, Alignment::End}}) {
        ParagraphProps props = only(&ParagraphProps::numbering, NumId{1});
        props.indentStart = pt(30);
        props.indentFirstLine = pt(-15);
        Document document = doc(with(props, p(words)));
        NumberingLevel level;
        level.text = u"%1.";
        level.suffix = suffix;
        level.alignment = alignment;
        Numbering numbering;
        numbering.abstracts.push_back({{0}, {level}, {}, {}, {}});
        numbering.instances.push_back({{1}, {0}, {}});
        document.numbering = ref(numbering);
        cases.add(name, document);
    }
    golden::check("lines-labels", cases.json());
}

TEST_CASE("golden lines: breaks and objects") {
    Cases cases;
    Image image;
    image.width = pt(40);
    image.height = pt(30);
    cases.add("line breaks", {}, p(u"one\n\ntwo three four five six\n"));
    cases.add("a page break", {}, p({r(u"one "), obj(Break{}), r(u"two")}));
    cases.add("a picture and a note", {},
              p({r(u"one two "), obj(image), r(u" three four"), obj(NoteRef{{2}, false}), r(u" five")}));
    cases.add("a word wider than the line", {}, p(u"a incomprehensibilities b"), 50);
    golden::check("lines-breaks", cases.json());
}
