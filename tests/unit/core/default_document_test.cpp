#include "core/style/default_document.h"

#include "core/model/validate.h"
#include "core/style/resolver.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace de;
using namespace de::test;

TEST_CASE("the default document is valid, empty, and has the page size asked for") {
    for (const PageSize size : {PageSize::A4, PageSize::Letter}) {
        const Document d = defaultDocument(size);
        CHECK(validate(d).empty());
        REQUIRE(d.stories->body());
        CHECK(d.stories->body()->blocks.size() == 1);
        const SectionProps& section = *d.finalSection;
        CHECK(section.pageWidth == (size == PageSize::A4 ? 7560000 : 7772400));
        CHECK(section.pageHeight == (size == PageSize::A4 ? 10692000 : 10058400));
        for (const std::optional<Emu>& margin :
             {section.marginTop, section.marginBottom, section.marginLeft, section.marginRight})
            CHECK(margin == 914400); // 2.54 cm
        CHECK(d.styles->defaultRun->kerningFrom == fromPoints(1));
    }
}

TEST_CASE("the default document has the built-in styles with their docx IDs and names") {
    struct Expected {
        const char* id;
        std::u16string name;
        StyleKind kind = StyleKind::Paragraph;
    };
    const Expected expected[] = {
        {"Normal", u"Normal"},
        {"Title", u"Title"},
        {"Heading1", u"heading 1"},
        {"Heading2", u"heading 2"},
        {"Heading3", u"heading 3"},
        {"Heading4", u"heading 4"},
        {"Heading5", u"heading 5"},
        {"Heading6", u"heading 6"},
        {"ListParagraph", u"List Paragraph"},
        {"Caption", u"caption"},
        {"TOC1", u"toc 1"},
        {"TOC2", u"toc 2"},
        {"TOC3", u"toc 3"},
        {"Header", u"header"},
        {"Footer", u"footer"},
        {"FootnoteText", u"footnote text"},
        {"FootnoteReference", u"footnote reference", StyleKind::Character},
        {"CommentText", u"annotation text"},
        {"Hyperlink", u"Hyperlink", StyleKind::Character},
        {"DefaultParagraphFont", u"Default Paragraph Font", StyleKind::Character},
        {"TableNormal", u"Normal Table", StyleKind::Table},
    };
    const Document d = defaultDocument(PageSize::A4);
    StyleResolver resolver;
    for (const Expected& each : expected) {
        INFO(each.id);
        const Ref<Style> style = d.styles->find(each.id);
        REQUIRE(style);
        CHECK(style->name == each.name);
        CHECK(style->kind == each.kind);
        if (style->basedOn)
            CHECK(d.styles->find(*style->basedOn));
        if (style->next)
            CHECK(d.styles->find(*style->next));
    }

    const auto normal = resolver.run(d, ref(ParagraphProps{}), ref(RunProps{}));
    CHECK(normal->fontAscii == u"Arial");
    CHECK(normal->size == fromPoints(11));
    for (int level = 1; level <= 6; ++level) {
        const auto heading = ref(only(&ParagraphProps::style, "Heading" + std::to_string(level)));
        const auto props = resolver.paragraph(d, heading);
        CHECK(props->outlineLevel == static_cast<std::uint32_t>(level - 1));
        CHECK(props->keepWithNext == true);
        CHECK(resolver.run(d, heading, ref(RunProps{}))->fontAscii == u"Arial");
    }
}
