#include "io/docx/part_name.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace std::string_view_literals;

TEST_CASE("all spellings of the name of a part have one key") {
    CHECK(de::partKey("word/document.xml") == "word/document.xml");
    CHECK(de::partKey("Word/Document.XML") == "word/document.xml");
    CHECK(de::partKey("word/my%20%64oc.xml") == "word/my doc.xml");
    CHECK(de::partKey("[Content_Types].xml") == "[content_types].xml");
    CHECK(de::partKey("a/b..c/.rels") == "a/b..c/.rels"); // two periods within a name are harmless
    CHECK(de::partKey("100%/50%zz") == "100%/50%zz");
    CHECK(de::partKey("\xC3\xA9.png") == "\xC3\xA9.png");
}

TEST_CASE("names that could lead somewhere else are refused") {
    for (const std::string_view name : {""sv,
                                        "/word/document.xml"sv,
                                        "../a"sv,
                                        "word/../../a"sv,
                                        "word/.."sv,
                                        "./a"sv,
                                        "word//a"sv,
                                        "word/"sv,
                                        "word\\document.xml"sv,
                                        "..\\a"sv,
                                        "C:/a"sv,
                                        "c:a"sv,
                                        "a\0b"sv,
                                        "a\nb"sv,
                                        "%2e%2e/a"sv,
                                        "word/%2E%2E/a"sv,
                                        "a%2fb"sv,
                                        "a%5Cb"sv,
                                        "a%00b"sv,
                                        "%2Fa"sv,
                                        "%43:/a"sv,
                                        "a\xFF"sv,
                                        "a%FF"sv}) {
        CAPTURE(name);
        CHECK(de::partKey(name) == std::nullopt);
    }
}

TEST_CASE("the target of a relationship is resolved against its source") {
    CHECK(de::resolveTarget("", "word/document.xml") == "word/document.xml");
    CHECK(de::resolveTarget("", "/word/document.xml") == "word/document.xml");
    CHECK(de::resolveTarget("word/document.xml", "media/image1.png") == "word/media/image1.png");
    CHECK(de::resolveTarget("word/document.xml", "../customXml/item1.xml") == "customXml/item1.xml");
    CHECK(de::resolveTarget("word/document.xml", "./a/../styles.xml#here") == "word/styles.xml");
    CHECK(de::resolveTarget("word/document.xml", "/docProps/app.xml?x") == "docProps/app.xml");
}

TEST_CASE("a target outside the package leads nowhere") {
    for (const std::string_view target : {""sv, "#place"sv, "../../a"sv, "/../a"sv, ".."sv, "/"sv, "a/"sv,
                                          "http://example.com/a"sv, "file:///etc/passwd"sv, "..\\a"sv}) {
        CAPTURE(target);
        CHECK(de::resolveTarget("word/document.xml", target) == std::nullopt);
    }
}

TEST_CASE("the relationships of a part are beside it") {
    CHECK(de::relationshipsNameOf("") == "_rels/.rels");
    CHECK(de::relationshipsNameOf("a.xml") == "_rels/a.xml.rels");
    CHECK(de::relationshipsNameOf("word/document.xml") == "word/_rels/document.xml.rels");
}
