#include "io/base/unicode.h"
#include "io/docx/xml_writer.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace {

// What follows the declaration of XML.
std::string written(de::XmlWriter& writer) {
    constexpr std::string_view declaration =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    const std::string xml = writer.finish();
    REQUIRE(xml.starts_with(declaration));
    return xml.substr(declaration.size());
}

} // namespace

TEST_CASE("elements, attributes and text are written in order") {
    de::XmlWriter writer;
    writer.start("w:p");
    writer.attribute("xmlns:w", "urn:w");
    writer.start("w:t");
    writer.text(u" \u20AC ");
    writer.end();
    writer.start("w:b");
    writer.end();
    writer.end();
    CHECK(written(writer) == "<w:p xmlns:w=\"urn:w\"><w:t> \xE2\x82\xAC </w:t><w:b/></w:p>");
}

TEST_CASE("whatever text is written, a reader gets it back") {
    const std::string text = " <&>\"'\t\n\r]]> \xF0\x9F\x91\xA9 ";
    de::XmlWriter writer;
    writer.start("a");
    writer.attribute("b", text);
    writer.text(text);
    writer.end();
    const auto document = parseXml(writer.finish());
    REQUIRE(document.ok());
    CHECK(document.value().root().attribute("", "b") == text);
    CHECK(document.value().root().text() == text);
}

TEST_CASE("what XML forbids is written as U+FFFD") {
    de::XmlWriter writer;
    writer.start("a");
    writer.attribute("b", std::u16string{u'x', char16_t(0xD83D)});
    writer.text(std::string_view("\0\x1F\xFF\xEF\xBF\xBF", 6));
    writer.end();
    CHECK(de::toUtf16(written(writer)) == u"<a b=\"x\uFFFD\">\uFFFD\uFFFD\uFFFD\uFFFD</a>");
}

TEST_CASE("kept XML gets the declarations that are missing at its new place") {
    const std::vector<de::NamespaceBinding> needs{{"w", "urn:w"}, {"m", "urn:m"}, {"r", "urn:r&1"}};
    de::XmlWriter writer;
    writer.start("w:p");
    writer.attribute("xmlns:w", "urn:w");
    writer.start("x");
    writer.attribute("xmlns:m", "urn:m");
    writer.raw("<m:a/>", needs);
    writer.end();
    writer.start("x");
    writer.attribute("xmlns:w", "urn:other");
    writer.raw("<m:a b='1'><w:c/></m:a>", needs); // m is no longer in force, and w is another one
    writer.end();
    writer.end();
    const std::string xml = written(writer);
    CHECK(xml == "<w:p xmlns:w=\"urn:w\"><x xmlns:m=\"urn:m\"><m:a xmlns:r=\"urn:r&amp;1\"/></x>"
                 "<x xmlns:w=\"urn:other\"><m:a xmlns:w=\"urn:w\" xmlns:m=\"urn:m\" xmlns:r=\"urn:r&amp;1\" "
                 "b='1'><w:c/></m:a></x></w:p>");
    CHECK(parseXml(xml).ok());
}

TEST_CASE("kept XML with a default namespace keeps it") {
    de::XmlWriter writer;
    writer.start("w:p");
    writer.attribute("xmlns:w", "urn:w");
    writer.raw("<a/>", std::vector<de::NamespaceBinding>{{"", "urn:d"}});
    writer.end();
    CHECK(written(writer) == "<w:p xmlns:w=\"urn:w\"><a xmlns=\"urn:d\"/></w:p>");
}
