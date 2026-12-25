#include "core/style/default_document.h"
#include "io/docx/docx_exporter.h"
#include "support/docx.h"
#include "support/docx_out.h"

#include <catch2/catch_test_macros.hpp>

using namespace de;
using namespace de::test;

TEST_CASE("docx writer: a new document gives a file with everything that is needed and nothing personal") {
    const Document document = defaultDocument(PageSize::Letter);
    const Written written = write(document);
    CHECK(written.report.items.empty());
    const ImportResult again = read(written.file);
    CHECK(again.report.items.empty());
    CHECK(differenceOf(withoutPackage(again.document), document) == "");
    CHECK(equalIgnoringBlockIds(withoutPackage(again.document), document));
    const OpcPackage package = packageOf(written.file);
    std::string names;
    for (const auto& [key, part] : package.parts())
        names += part.entry.name + " ";
    CHECK(names == "_rels/.rels docProps/app.xml docProps/core.xml word/_rels/document.xml.rels "
                   "word/document.xml word/settings.xml word/styles.xml ");
    CHECK(write(document).file == written.file);
}
