#include "core/derived/field_values.h"
#include "support/docx.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>
#include <string_view>
#include <vector>

using namespace de;
using namespace de::test;

namespace {

std::string part(std::string_view type, std::string_view inside = "") {
    return "<w:fldChar w:fldCharType=\"" + std::string(type) + "\">" + std::string(inside) + "</w:fldChar>";
}
std::string code(std::string_view text) {
    return "<w:instrText xml:space=\"preserve\">" + std::string(text) + "</w:instrText>";
}
std::string run(std::string_view inside) { return "<w:r>" + std::string(inside) + "</w:r>"; }
std::string text(std::string_view inside) { return run("<w:t>" + std::string(inside) + "</w:t>"); }
std::string p(std::string_view inside) { return "<w:p>" + std::string(inside) + "</w:p>"; }
std::string field(std::string_view instruction, std::string_view result) {
    return run(part("begin")) + run(code(instruction)) + run(part("separate")) + std::string(result) +
           run(part("end"));
}
std::string ins(std::string_view inside, std::string_view author = "Ann") {
    return "<w:ins w:author=\"" + std::string(author) + "\">" + std::string(inside) + "</w:ins>";
}

const Field& fieldAt(const Paragraph& paragraph, std::size_t index) {
    return *std::get<Ref<Field>>(paragraph.objects.at(index));
}
const OpaqueInline& opaque(const Paragraph& paragraph, std::size_t index) {
    return *std::get<Ref<OpaqueInline>>(paragraph.objects.at(index));
}
std::vector<MarkerRole> rolesIn(const Paragraph& paragraph) {
    std::vector<MarkerRole> roles;
    for (const InlineObject& object : paragraph.objects)
        if (const auto* found = std::get_if<Ref<OpaqueInline>>(&object))
            roles.push_back((*found)->role);
    return roles;
}
using enum MarkerRole;
using Roles = std::vector<MarkerRole>;

constexpr std::string_view listCode = " TOC \\o &quot;1-3&quot; ";

} // namespace

TEST_CASE("docx: a field in one paragraph has its instruction, its target and its saved result") {
    const ImportResult result =
        read(docx(p(text("a") + "<w:r><w:rPr><w:i/></w:rPr>" + part("begin") + "</w:r>" +
                    run(code(" PAGE") + code("REF _Toc1 ")) + run(part("separate") + "<w:t>1</w:t>") +
                    "<w:r><w:rPr><w:b/></w:rPr><w:t>2</w:t></w:r>" + run(part("end")) + text("b"))));
    const Paragraph& paragraph = paragraphAt(result, 0);
    CHECK(paragraph.text == u"a\uFFFCb");
    const Field& found = fieldAt(paragraph, 0);
    CHECK(found.spec.kind == FieldKind::PageRef);
    CHECK(found.spec.instruction == u" PAGEREF _Toc1 ");
    CHECK(found.spec.target == u"_Toc1");
    CHECK(found.cached.text == u"12");
    CHECK(found.cached.runs.size() == 2);
    CHECK(found.props->italic == true);
    CHECK(paragraph.runs.at(1).props->italic == true);
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: the kinds of fields") {
    const auto specOf = [](std::string_view instruction) {
        return fieldAt(paragraphAt(read(docx(p(field(instruction, text("x"))))), 0), 0).spec;
    };
    CHECK(specOf("page \\* MERGEFORMAT").kind == FieldKind::Page);
    CHECK(specOf("NUMPAGES").kind == FieldKind::NumPages);
    CHECK((specOf(" REF \\h mark").kind == FieldKind::Ref && specOf(" REF \\h mark").target == u"mark"));
    CHECK((specOf("SEQ \\r 3 &quot;My list&quot;").kind == FieldKind::Seq));
    CHECK(specOf("SEQ \\r 3 &quot;My list&quot;").target == u"My list");
    CHECK((specOf("DATE").kind == FieldKind::Unknown && specOf("DATE").target.empty()));
}

TEST_CASE("docx: a simple field, locked, and what is unknown about it") {
    const ImportResult result =
        read(docx(p("<w:fldSimple w:instr=\" SEQ Figure \" w:fldLock=\"1\" w:dirty=\"1\" x:a=\"2\">" +
                    text("3") + "</w:fldSimple>")));
    const Field& found = fieldAt(paragraphAt(result, 0), 0);
    CHECK((found.spec.kind == FieldKind::Seq && found.spec.locked && found.spec.target == u"Figure"));
    CHECK(found.cached.text == u"3");
    CHECK(keptIn(found.spec.unknown) == Lines{" w:dirty=1", " x:a=2"});
    CHECK(result.document.anchors->size() == 0);

    const ImportResult lock = read(
        docx(p(run("<w:fldChar w:fldCharType=\"begin\" w:fldLock=\"1\"/>" + code("PAGE") + part("end")))));
    CHECK(fieldAt(paragraphAt(lock, 0), 0).spec.locked);
    CHECK(fieldAt(paragraphAt(lock, 0), 0).cached.text.empty());

    // With data of a form it stays what it is, around text that can be edited.
    const ImportResult data = read(
        docx(p("<w:fldSimple w:instr=\"PAGE\"><w:fldData>AA</w:fldData>" + text("3") + "</w:fldSimple>")));
    CHECK(paragraphAt(data, 0).text == u"3");
    CHECK(data.document.anchors->at(0).anchor.kind == AnchorKind::InlineWrapper);
}

TEST_CASE("docx: a field for a link becomes a link") {
    const ImportResult result =
        read(docx(p(field(" HYPERLINK &quot;https://e.org/a&quot; \\l &quot;b&quot; \\o &quot;tip&quot; \\n ",
                          text("x") + text("y")) +
                    "<w:fldSimple w:instr=\"HYPERLINK \\l c\">" + text("z") + "</w:fldSimple>")));
    const Paragraph& paragraph = paragraphAt(result, 0);
    CHECK(paragraph.text == u"xyz");
    REQUIRE(paragraph.runs.size() == 2);
    const Link link = *paragraph.runs[0].link;
    CHECK((link.url == u"https://e.org/a" && link.anchor == u"b" && link.tooltip == u"tip"));
    CHECK(keptIn(link.unknown) == Lines{" w:tgtFrame=_blank"});
    CHECK((paragraph.runs[1].link->url.empty() && paragraph.runs[1].link->anchor == u"c"));
    CHECK(result.report.items.empty());
    // One with a switch that a link has no place for stays a field, and so does one that shows nothing.
    const ImportResult others = read(docx(p(field("HYPERLINK a \\q", text("x")) + field("HYPERLINK a", ""))));
    CHECK(fieldAt(paragraphAt(others, 0), 0).spec.kind == FieldKind::Unknown);
    CHECK(fieldAt(paragraphAt(others, 0), 1).cached.text.empty());
}

TEST_CASE("docx: a field in the result of another, and markers of ranges in one") {
    const ImportResult result =
        read(docx(p(text("a") + field("REF x", text("1") + "<w:bookmarkStart w:id=\"1\" w:name=\"n\"/>" +
                                                   field("PAGE", text("2")) + "<w:bookmarkEnd w:id=\"1\"/>" +
                                                   text("3")))));
    const Paragraph& paragraph = paragraphAt(result, 0);
    CHECK(paragraph.text == u"a\uFFFC");
    const Field& outer = fieldAt(paragraph, 0);
    CHECK(outer.cached.text == u"1\uFFFC3");
    CHECK(std::get<Ref<Field>>(outer.cached.objects.at(0))->cached.text == u"2");
    const Anchor range = result.document.anchors->at(0).anchor; // around the outer one: nothing is inside
    CHECK((range.start.offset == 1 && range.end.offset == 2));
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repaired w:bookmarkStart", "Approximated Repaired w:bookmarkEnd"});
}

TEST_CASE("docx: a field without a visible result is one thing") {
    const std::string box = part("begin", "<w:ffData><w:checkBox/></w:ffData>");
    const ImportResult result =
        read(docx(p(text("a") + "<w:r><w:rPr><w:b/></w:rPr>" + box + "</w:r>" + run(code(" FORMCHECKBOX ")) +
                    run(part("separate")) + run(part("end")) + text("b"))));
    const Paragraph& paragraph = paragraphAt(result, 0);
    CHECK(paragraph.text == u"a\uFFFCb");
    CHECK(rolesIn(paragraph) == Roles{None});
    CHECK(opaque(paragraph, 0).xml->xml ==
          "<w:kept><w:r><w:rPr><w:b/></w:rPr><w:fldChar "
          "w:fldCharType=\"begin\"><w:ffData><w:checkBox/></w:ffData>"
          "</w:fldChar></w:r><w:r><w:instrText xml:space=\"preserve\"> FORMCHECKBOX </w:instrText></w:r>"
          "<w:r><w:fldChar w:fldCharType=\"separate\"/></w:r><w:r><w:fldChar "
          "w:fldCharType=\"end\"/></w:r></w:kept>");
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:fldChar"});
}

TEST_CASE("docx: other fields are markers around a result that can be edited") {
    // A field in the instruction; the data of a form; more than one paragraph.
    const ImportResult result =
        read(docx(p(run(part("begin")) + run(code("IF ")) + field("PAGE", text("9")) + run(code(" = 1")) +
                    run(part("separate")) + text("yes") + run(part("end"))) +
                  p(run(part("begin", "<w:ffData/>") + code("FORMTEXT") + part("separate") + "<w:t>in</w:t>" +
                        part("end"))) +
                  p(field("QUOTE", text("one") + "</w:p><w:p>" + text("two"))) + "<w:p/>"));
    const Paragraph& nested = paragraphAt(result, 0);
    CHECK(nested.text == u"\uFFFC\uFFFCyes\uFFFC");
    CHECK(rolesIn(nested) == Roles{FieldBegin, FieldSeparate, FieldEnd});
    CHECK(opaque(nested, 0).xml->plainText == u"9");
    CHECK(opaque(nested, 0).xml->xml.find("PAGE") != std::string::npos);
    CHECK(opaque(nested, 1).xml->xml == "<w:fldChar w:fldCharType=\"separate\"/>");
    CHECK(opaque(nested, 0).pair == opaque(nested, 2).pair);
    CHECK(opaque(nested, 0).pair != PairId{});
    CHECK(paragraphAt(result, 1).text == u"\uFFFC\uFFFCin\uFFFC");
    CHECK(paragraphAt(result, 2).text == u"\uFFFC\uFFFCone");
    CHECK(paragraphAt(result, 3).text == u"two\uFFFC");
    CHECK(opaque(paragraphAt(result, 3), 0).pair == opaque(paragraphAt(result, 2), 0).pair);
    CHECK(opaque(paragraphAt(result, 3), 0).pair != opaque(nested, 0).pair);
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:fldChar (3)"});
}

TEST_CASE("docx: parts of fields that do not belong together stay where they are") {
    const ImportResult result = read(docx(
        p(run(part("end") + part("separate") + code("x"))) +                           // without a begin
        p(run(part("begin") + code("PAGE")) + "</w:p><w:p>" + run(part("separate"))) + // the code goes on
        p("<w:sdt><w:sdtContent>" + run(part("begin")) + "</w:sdtContent></w:sdt>" +
          run(code("PAGE") + part("end"))) +
        p(run(part("odd") + part("begin") + code("DATE"))))); // unfinished
    for (std::size_t i = 0; i < 5; ++i)
        for (const MarkerRole role : rolesIn(paragraphAt(result, i)))
            CHECK((role == None || i == 3));
    CHECK(rolesIn(paragraphAt(result, 3)) == Roles{FieldBegin, FieldCode, FieldEnd}); // around a control
    CHECK(paragraphAt(result, 0).text.size() == 3);
    CHECK(paragraphAt(result, 1).text.size() == 2);
    CHECK(paragraphAt(result, 2).text.size() == 1);
    CHECK(paragraphAt(result, 3).text.size() == 3);
    CHECK(paragraphAt(result, 4).text.size() == 3);
}

TEST_CASE("docx: a field with one tracked change around all of it has that mark, others are markers") {
    const std::string all = field("PAGE", text("1"));
    const std::string first = run(part("begin")) + run(code("PAGE"));
    const std::string last = run(part("separate")) + text("1") + run(part("end"));
    const ImportResult result = read(docx(p(ins(all)) + p(ins(first) + ins(last)) +
                                          p(run(part("begin") + code("PAGE") + part("separate")) + text("1") +
                                            ins(text("2")) + run(part("end"))) +
                                          p(ins(first) + last)));
    for (std::size_t i = 0; i < 2; ++i) {
        const Paragraph& paragraph = paragraphAt(result, i);
        REQUIRE(paragraph.objects.size() == 1);
        CHECK(fieldAt(paragraph, 0).cached.runs.at(0).marks == nullptr);
        REQUIRE(paragraph.runs.at(0).marks);
        CHECK(paragraph.runs[0].marks->inserted.has_value());
    }
    const Paragraph& changed = paragraphAt(result, 2);
    CHECK(rolesIn(changed) == Roles{FieldBegin, FieldSeparate, FieldEnd});
    CHECK(changed.text == u"\uFFFC\uFFFC12\uFFFC");
    CHECK(rolesIn(paragraphAt(result, 3)) == Roles{FieldBegin, FieldCode, FieldSeparate, FieldEnd});
}

TEST_CASE("docx: a code that goes over paragraphs or has changes in it is kept in pieces") {
    const ImportResult result =
        read(docx(p(text("a") + run(part("begin")) + run(code("IF ")) + ins(run(code("x "))) +
                    field("PAGE", text("9"))) +
                  p(run(code(" = 1") + "<w:tab/>") + "<w:fldSimple w:instr=\"DATE\">" + text("8") +
                    "</w:fldSimple>" + run(part("separate")) + text("yes") + run(part("end")) + text("b"))));
    const Paragraph& first = paragraphAt(result, 0);
    const Paragraph& second = paragraphAt(result, 1);
    // What the fields in the code show is no text of the document.
    CHECK(first.text == u"a" + std::u16string(8, objectCharacter));
    CHECK(rolesIn(first) ==
          Roles{FieldBegin, FieldCode, FieldCode, FieldCode, FieldCode, FieldCode, FieldCode, FieldCode});
    CHECK(second.text == std::u16string(4, objectCharacter) + u"yes" + objectCharacter + u"b");
    CHECK(rolesIn(second) == Roles{FieldCode, FieldCode, FieldCode, FieldSeparate, FieldEnd});
    CHECK(opaque(first, 2).xml->xml == code("x "));
    REQUIRE(first.runs.size() == 3);
    CHECK(first.runs[1].marks->inserted.has_value());
    for (const InlineObject& object : second.objects)
        CHECK(std::get<Ref<OpaqueInline>>(object)->pair == opaque(first, 0).pair);
    CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:fldChar"});

    // Without a result there is no separate.
    const ImportResult none =
        read(docx(p(run(part("begin")) + ins(run(code("x")))) + p(run(part("end")) + text("b"))));
    CHECK(rolesIn(paragraphAt(none, 0)) == Roles{FieldBegin, FieldCode});
    CHECK(rolesIn(paragraphAt(none, 1)) == Roles{FieldEnd});
}

TEST_CASE("docx: a contents list is a block") {
    const std::string start = run(part("begin")) + run(code(listCode)) + run(part("separate"));
    const auto list = [](const ImportResult& result) -> const FieldBlock& {
        return get<FieldBlock>(body(result.document), 0);
    };
    // Its end in the last entry, and alone in the paragraph behind it, which stays with its section.
    const ImportResult inside =
        read(docx(p(start + text("a")) + p(text("b") + run(part("end"))) + p(text("c"))));
    REQUIRE(body(inside.document).size() == 2);
    CHECK(list(inside).field->kind == FieldKind::Toc);
    CHECK(list(inside).field->instruction == u" TOC \\o \"1-3\" ");
    REQUIRE(list(inside).children.size() == 2);
    CHECK(get<Paragraph>(list(inside).children, 0).text == u"a");
    CHECK(get<Paragraph>(list(inside).children, 1).text == u"b");
    CHECK(inside.report.items.empty());

    const ImportResult alone = read(docx(p(start + text("a")) + "<w:p><w:pPr><w:sectPr/></w:pPr>" +
                                         run(part("end")) + "</w:p>" + p(text("c"))));
    REQUIRE(body(alone.document).size() == 3);
    CHECK(list(alone).children.size() == 1);
    CHECK(paragraphAt(alone, 1).text.empty());
    CHECK(paragraphAt(alone, 1).mark.sectionBreak != nullptr);
    CHECK(alone.report.items.empty());
}

TEST_CASE("docx: a contents list that is no block of its own becomes markers") {
    const std::string start = run(part("begin")) + run(code(listCode)) + run(part("separate"));
    const std::string end = run(part("end"));
    const std::string section = "<w:pPr><w:sectPr/></w:pPr>";
    const std::vector<std::string> lists{
        p(text("x") + start + text("a")) + p(text("b") + end),                 // text in front of it
        p(start + text("a")) + p(text("b") + end + text("x")),                 // and behind it
        "<w:p>" + section + start + text("a") + "</w:p>" + p(text("b") + end), // a section ends in it
        "<w:sdt><w:sdtContent>" + p(start + text("a")) + "</w:sdtContent></w:sdt>" + p(text("b") + end)};
    for (const std::string& blocks : lists) {
        const ImportResult result = read(docx(blocks));
        CAPTURE(blocks);
        CHECK_FALSE(std::holds_alternative<Ref<FieldBlock>>(body(result.document).at(0)));
        CHECK(linesOf(result.report) == Lines{"Preserved UnknownElement w:fldChar"});
    }
    // A table cannot be the last of the list, so the paragraph with the end is.
    const ImportResult table = read(docx(p(start + text("a")) +
                                         "<w:tbl><w:tblGrid><w:gridCol/></w:tblGrid><w:tr><w:tc>"
                                         "<w:p/></w:tc></w:tr></w:tbl>" +
                                         p(end)));
    CHECK(get<FieldBlock>(body(table.document), 0).children.size() == 3);
}

TEST_CASE("docx: fields may be nested up to the limit") {
    Limits limits;
    limits.document.fieldNesting = 3;
    const auto nested = [](std::size_t depth) {
        std::string all = text("x");
        for (std::size_t i = 0; i < depth; ++i)
            all = field("PAGE", all);
        return docx(p(all));
    };
    CHECK(errorOf(nested(3), limits).empty());
    CHECK(errorOf(nested(4), limits).find("nesting of fields: at most 3") != std::string::npos);
}

TEST_CASE("docx: a prefix that means two things in a field that is kept keeps both meanings") {
    const auto data = [](std::string_view uri) {
        return "<w:ffData><y:a xmlns:y=\"" + std::string(uri) + "\"/></w:ffData>";
    };
    const std::string outer = "<w:r xmlns:y=\"urn:one&amp;\">" + part("begin", "<y:b/>") + "</w:r>";
    const ImportResult result = read(docx(p(outer + "<w:r xmlns:y=\"urn:two&amp;\"><y:c/>" + part("end") +
                                            "</w:r>" + run(part("begin", data("urn:three")) + part("end")))));
    const OpaqueXml& both = *opaque(paragraphAt(result, 0), 0).xml;
    CHECK(both.xml.find("<y:c xmlns:y=\"urn:two&amp;\"") != std::string::npos);
    CHECK(both.namespaces.size() == 2); // w and the first y
}

TEST_CASE("docx: the look of a run that only holds code or a mark is left out without a report") {
    const std::string look = "<w:rPr><w:webHidden/><w14:ligatures w14:val=\"none\"/>"
                             "<w:rPrChange w:author=\"Ann\"><w:rPr/></w:rPrChange></w:rPr>";
    const std::string list = p(run(look + part("begin")) + run(look + code(listCode)) +
                               run(look + part("separate")) + text("a") + run(look + part("end")));
    const std::string more =
        p(run(part("begin")) + run(look + code("PAGE")) + run(look + part("separate")) + text("1") +
          run(look + part("end")) + "<w:commentRangeStart w:id=\"1\"/>" + text("b") +
          "<w:commentRangeEnd w:id=\"1\"/>" + run(look + "<w:commentReference w:id=\"1\"/>"));
    const ImportResult result =
        read(docx(list + more, {comments("<w:comment w:id=\"1\">" +
                                         p(run(look + "<w:annotationRef/>") + text("c")) + "</w:comment>")}));
    CHECK(linesOf(result.report) == Lines{"Preserved NotShown w:comment"});
}

TEST_CASE("docx: a section that ends inside a contents list whose end stands alone keeps it from being one") {
    const std::string start = run(part("begin")) + run(code(listCode)) + run(part("separate"));
    const ImportResult result = read(docx(p(start + text("a")) + "<w:p><w:pPr><w:sectPr/></w:pPr>" +
                                          text("b") + "</w:p>" + p(text("c")) + p(run(part("end")))));
    CHECK(body(result.document).size() == 4);
    CHECK(rolesIn(paragraphAt(result, 0)) == Roles{FieldBegin, FieldSeparate});
    CHECK(rolesIn(paragraphAt(result, 3)) == Roles{FieldEnd});
}

TEST_CASE("docx: a box to tick has a label") {
    const ImportResult result = read(docx(p(run(part("begin", "<w:ffData><w:checkBox/></w:ffData>")) +
                                            run(code("FORMCHECKBOX")) + run(part("end")))));
    CHECK(opaque(paragraphAt(result, 0), 0).xml->label == u"Checkbox");
}

TEST_CASE("docx writer: a result with a picture or a page break stays if its text is the same") {
    const std::string inside = GENERATE("<w:pict><x:y/></w:pict>", "<w:br w:type=\"page\"/>");
    const std::string content = text("Fig ") + run(inside) + text("cat");
    const Document opened = read(docx(p("<w:bookmarkStart w:id=\"1\" w:name=\"pic1\"/>" + content +
                                        "<w:bookmarkEnd w:id=\"1\"/>") +
                                      p(field(" REF pic1 \\h ", content))))
                                .document;
    const FieldValues values = computeFieldValues(opened);
    const Written written = write(opened, {values, {}});
    const std::string xml = partOf(written.file, "word/document.xml");
    const std::size_t first = xml.find(inside);
    REQUIRE(first != std::string::npos);
    CHECK(xml.find(inside, first + 1) != std::string::npos);
}

TEST_CASE("docx writer: a picture that a new result does not have is reported") {
    const std::string content = text("Fig ") + run("<w:pict><x:y/></w:pict>") + text("cat");
    const Document opened = read(docx(p("<w:bookmarkStart w:id=\"1\" w:name=\"pic1\"/>" + text("other") +
                                        "<w:bookmarkEnd w:id=\"1\"/>") +
                                      p(field(" REF pic1 \\h ", content))))
                                .document;
    const Written written = write(opened, {computeFieldValues(opened), {}});
    CHECK(linesOf(written.report) == Lines{"Lost UnknownElement w:drawing"});
    CHECK(partOf(written.file, "word/document.xml").find("w:pict") == std::string::npos);
}
