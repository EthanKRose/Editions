#include "core/style/default_document.h"
#include "io/docx/docx_exporter.h"
#include "support/docx.h"
#include "support/docx_law.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

using namespace de;
using namespace de::test;
using docx_law::canonical;

TEST_CASE("docx writer: a new document gives a file with everything that is needed and nothing personal") {
    const Document document = defaultDocument(PageSize::Letter);
    const Written written = write(document);
    CHECK(written.report.items.empty());
    const ImportResult again = read(written.file);
    CHECK(again.report.items.empty());
    CHECK(differenceOf(canonical(again.document), canonical(document)) == "");
    const OpcPackage package = packageOf(written.file);
    std::string names;
    for (const auto& [key, part] : package.parts())
        names += part.entry.name + " ";
    CHECK(names == "_rels/.rels docProps/app.xml docProps/core.xml word/_rels/document.xml.rels "
                   "word/document.xml word/settings.xml word/styles.xml ");
    CHECK(write(document).file == written.file);
}

TEST_CASE("docx writer: a contents list in the instruction of another field is there once") {
    const auto part = [](const std::string& type) {
        return "<w:r><w:fldChar w:fldCharType=\"" + type + "\"/></w:r>";
    };
    const std::string list = part("begin") + "<w:r><w:instrText>TOC</w:instrText></w:r>" + part("separate") +
                             "<w:r><w:t>one</w:t></w:r></w:p><w:p>" + part("end");
    const ImportResult first =
        read(docx("<w:p>" + part("begin") + "</w:p><w:p>" + list + "</w:p><w:p>" + part("end") + "</w:p>"));
    const Written written = write(first.document);
    CHECK(verified(first.document, written.file) == "");
    CHECK(differenceOf(canonical(first.document), canonical(read(written.file).document)) == "");
}
