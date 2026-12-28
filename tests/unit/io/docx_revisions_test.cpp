#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace de;
using namespace de::test;

namespace {

constexpr std::string_view by = " w:id=\"1\" w:author=\"Ann\" w:date=\"2026-01-02T03:04:05Z\"";

std::string change(std::string_view name, std::string_view inside = "", std::string_view attributes = by) {
    return "<w:" + std::string(name) + std::string(attributes) + ">" + std::string(inside) +
           "</w:" + std::string(name) + ">";
}
std::string run(std::string_view text, std::string_view props = "") {
    return "<w:r><w:rPr>" + std::string(props) + "</w:rPr><w:t>" + std::string(text) + "</w:t></w:r>";
}
std::string paragraph(std::string_view inside, std::string_view props = "") {
    return "<w:p><w:pPr>" + std::string(props) + "</w:pPr>" + std::string(inside) + "</w:p>";
}
std::string deleted(std::string_view text) {
    return "<w:r><w:delText>" + std::string(text) + "</w:delText></w:r>";
}

bool isBy(const Ref<RevisionInfo>& info, std::u16string_view author) {
    return info != nullptr && info->author == author;
}
bool isOnly(const Ref<RevisionMarks>& marks, bool isInserted) {
    return marks && marks->inserted.has_value() == isInserted && marks->deleted.has_value() != isInserted &&
           !marks->formatted;
}

} // namespace

TEST_CASE("docx: inserted and deleted runs have marks") {
    const std::string other = " w:id=\"9\" w:author=\"Bob\"";
    const ImportResult result =
        read(docx(paragraph(run("a") + change("ins", run("b") + change("del", deleted("c"), other)) +
                            change("del", deleted("d")))));
    const Paragraph& read = paragraphAt(result, 0);
    CHECK(read.text == u"abcd");
    REQUIRE(read.runs.size() == 4);
    CHECK(read.runs[0].marks == nullptr);
    CHECK(isOnly(read.runs[1].marks, true));
    REQUIRE(read.runs[2].marks);
    const RevisionMarks both = *read.runs[2].marks;
    CHECK(isBy(both.inserted.value_or(ChangeMark{}).info, u"Ann"));
    CHECK(isBy(both.deleted.value_or(ChangeMark{}).info, u"Bob"));
    CHECK(both.deleted.value_or(ChangeMark{}).info->dateText.empty());
    CHECK(isOnly(read.runs[3].marks, false));
    const Ref<RevisionInfo> info = read.runs[3].marks->deleted.value_or(ChangeMark{}).info;
    CHECK(info->dateText == "2026-01-02T03:04:05Z");
    CHECK(info == both.inserted.value_or(ChangeMark{}).info); // one author and date, one object
    CHECK(result.report.items.empty());
}

TEST_CASE("docx: the date in UTC wins, and the local one is kept beside it") {
    const std::string both =
        " xmlns:du=\"http://schemas.microsoft.com/office/word/2023/wordml/word16du\""
        " w:author=\"Ann\" w:date=\"2026-01-02T03:04:05Z\" du:dateUtc=\"2026-01-02T01:04:05Z\"";
    const ImportResult result = read(docx(paragraph(change("ins", run("a"), both))));
    const RevisionInfo& info = *paragraphAt(result, 0).runs.at(0).marks->inserted.value_or(ChangeMark{}).info;
    CHECK(info.dateText == "2026-01-02T01:04:05Z");
    CHECK(keptIn(info.unknown) == Lines{" w:date=2026-01-02T03:04:05Z"});
}

TEST_CASE("docx: the end of a paragraph has marks of its own") {
    const ImportResult result =
        read(docx(paragraph("", "<w:rPr>" + change("ins") + change("del") + "<w:b/>" +
                                    change("rPrChange", "<w:rPr><w:i/></w:rPr>") + "</w:rPr>") +
                  paragraph("", "<w:rPr><w:b/></w:rPr>")));
    const ParagraphMark& mark = paragraphAt(result, 0).mark;
    CHECK(mark.props->bold == true);
    CHECK(mark.props->unknown == UnknownProps{});
    REQUIRE(mark.marks);
    CHECK(mark.marks->inserted.has_value());
    CHECK(mark.marks->deleted.has_value());
    REQUIRE(mark.marks->formatted);
    CHECK(mark.marks->formatted->old->italic == true);
    CHECK(paragraphAt(result, 1).mark.marks == nullptr);
}

TEST_CASE("docx: changed properties keep the old ones") {
    const std::string table =
        "<w:tbl><w:tblPr>" + change("tblPrChange", "<w:tblPr><w:jc w:val=\"center\"/></w:tblPr>") +
        "</w:tblPr><w:tblGrid><w:gridCol/><w:gridCol/></w:tblGrid><w:tr><w:trPr>" + change("ins") +
        change("del") + change("trPrChange", "<w:trPr><w:cantSplit/></w:trPr>") + "</w:trPr><w:tc><w:tcPr>" +
        change("cellIns") + change("tcPrChange", "<w:tcPr><w:noWrap/></w:tcPr>") +
        "</w:tcPr><w:p/></w:tc><w:tc><w:tcPr>" + change("cellDel") + "</w:tcPr><w:p/></w:tc></w:tr></w:tbl>";
    const ImportResult result = read(
        docx(paragraph(run("a", "<w:b/>" + change("rPrChange", "<w:rPr><w:i/></w:rPr>")),
                       "<w:keepNext/>" + change("pPrChange", "<w:pPr><w:keepLines/></w:pPr>")) +
             table + "<w:p/><w:sectPr><w:titlePg/>" +
             change("sectPrChange", "<w:sectPr><w:type w:val=\"oddPage\"/></w:sectPr>") + "</w:sectPr>"));
    const Paragraph& first = paragraphAt(result, 0);
    REQUIRE(first.runs.at(0).marks);
    CHECK(first.runs[0].marks->formatted->old->italic == true);
    CHECK(isBy(first.runs[0].marks->formatted->info, u"Ann"));
    REQUIRE(first.propsChange);
    CHECK(first.propsChange->old->keepLinesTogether == true);
    CHECK(first.props->keepWithNext == true);
    const Table& read = get<Table>(body(result.document), 1);
    REQUIRE(read.propsChange);
    CHECK(read.propsChange->old->alignment == Alignment::Center);
    const Row& row = *read.rows.at(0);
    REQUIRE(row.marks);
    CHECK((row.marks->inserted.has_value() && row.marks->deleted.has_value()));
    REQUIRE(row.propsChange);
    CHECK(row.propsChange->old->cantSplit == true);
    CHECK(isOnly(row.cells.at(0)->marks, true));
    CHECK(row.cells[0]->propsChange->old->noWrap == true);
    CHECK(isOnly(row.cells.at(1)->marks, false));
    REQUIRE(result.document.finalSection->propsChange);
    CHECK(result.document.finalSection->propsChange->old->start == SectionStart::OddPage);
    CHECK(result.document.finalSection->differentFirstPage == true);
    CHECK(linesOf(result.report) == Lines{"Preserved NotShown w:rPrChange (7)"});
}

TEST_CASE("docx: a move joins its two halves by name") {
    const auto range = [](std::string_view half, std::string_view id, std::string_view name,
                          std::string_view inside) {
        return "<w:" + std::string(half) + "RangeStart w:id=\"" + std::string(id) + "\" w:name=\"" +
               std::string(name) + "\"/>" + std::string(inside) + "<w:" + std::string(half) +
               "RangeEnd w:id=\"" + std::string(id) + "\"/>";
    };
    const ImportResult result = read(
        docx(range("moveFrom", "1", "one",
                   paragraph(change("moveFrom", deleted("x")), "<w:rPr>" + change("moveFrom") + "</w:rPr>")) +
             paragraph(range("moveTo", "3", "two", change("moveTo", run("y"))) +
                       range("moveTo", "5", "one", change("moveTo", run("x")))) +
             paragraph(change("moveTo", run("alone")))));
    const auto moveOf = [](const std::optional<ChangeMark>& mark) {
        return mark.value_or(ChangeMark{}).move.value_or(MoveId{});
    };
    const Paragraph& from = paragraphAt(result, 0);
    const Paragraph& to = paragraphAt(result, 1);
    const MoveId one = moveOf(from.runs.at(0).marks->deleted);
    CHECK(one != MoveId{});
    CHECK(moveOf(from.mark.marks->deleted) == one);
    REQUIRE(to.runs.size() == 2);
    CHECK(moveOf(to.runs[1].marks->inserted) == one);
    CHECK(moveOf(to.runs[0].marks->inserted) != one);
    const Paragraph& alone = paragraphAt(result, 2);
    CHECK(isOnly(alone.runs.at(0).marks, true)); // without a range there is nothing to join
    CHECK(moveOf(alone.runs[0].marks->inserted) == MoveId{});
    CHECK(result.document.anchors->size() == 0);
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repaired w:moveTo", "Preserved NotShown w:rPrChange"});
}

TEST_CASE("docx: what is unknown about a change stays with it, and deeper nesting is reported") {
    const ImportResult result = read(
        docx(paragraph(change("ins", run("a"), " w:author=\"A\" x:b=\"1\"") +
                       change("ins", change("ins", run("c"))) + run("d", change("rPrChange", "<x:e/>")))));
    const Paragraph& read = paragraphAt(result, 0);
    CHECK(keptIn(read.runs.at(0).marks->inserted.value_or(ChangeMark{}).info->unknown) == Lines{" x:b=1"});
    CHECK(read.runs.at(2).marks->formatted->old->unknown == UnknownProps{});
    CHECK(linesOf(result.report) ==
          Lines{"Approximated Repeated w:ins", "Lost UnknownElement x:e", "Preserved NotShown w:rPrChange"});
}
