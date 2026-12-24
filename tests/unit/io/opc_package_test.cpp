#include "io/docx/opc_package.h"
#include "support/package.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using Entries = std::vector<RawEntry>;

de::Result<de::OpcPackage> open(std::string_view file, const de::Limits& limits = {}) {
    de::MemorySource source(bytesOf(file));
    return de::OpcPackage::read(source, limits);
}
de::Result<de::OpcPackage> open(const Entries& entries, const de::Limits& limits = {}) {
    return open(zipOf(entries), limits);
}

std::string problemOf(const Entries& entries, const de::Limits& limits = {}) {
    const auto package = open(entries, limits);
    return package ? "" : package.error().message;
}

std::string textOf(const de::Part* part) {
    REQUIRE(part != nullptr);
    std::string text;
    const auto unpacked = de::OpcPackage::bytesOf(*part);
    for (const std::byte byte : unpacked.value())
        text += static_cast<char>(byte);
    return text;
}

std::vector<std::byte> written(const de::OpcPackage& package) {
    de::MemorySink sink;
    REQUIRE(package.write(sink).ok());
    return sink.bytes();
}

de::OpcPackage reopened(const de::OpcPackage& package) {
    const std::vector<std::byte> file = written(package);
    de::MemorySource source(file);
    auto again = de::OpcPackage::read(source, {});
    REQUIRE(again.ok());
    return std::move(again).value();
}

std::vector<std::byte> bytes(std::string_view text) {
    const auto view = bytesOf(text);
    return {view.begin(), view.end()};
}

bool mentions(const std::string& message, std::string_view word) {
    return message.find(word) != std::string::npos;
}

constexpr auto damaged = "the file is damaged or not complete";

} // namespace

TEST_CASE("a package has parts with content types and relationships") {
    const auto read = open(smallPackage());
    REQUIRE(read.ok());
    const de::OpcPackage& package = read.value();
    CHECK(package.parts().size() == 5);
    REQUIRE(package.mainPart() != nullptr);
    CHECK(package.mainPart()->entry.name == "word/document.xml");
    CHECK(package.mainPart()->contentType == mainType);
    CHECK(package.find("WORD/media/image1.png")->contentType == "image/png");
    CHECK(package.find("custom/unknown.bin")->contentType.empty());
    CHECK(package.find("word/none.xml") == nullptr);
    CHECK(package.find("../word/document.xml") == nullptr);
    CHECK(textOf(package.mainPart()) == "<document>text</document>");

    const auto relationships = package.relationships("word/document.xml");
    REQUIRE(relationships.size() == 2);
    CHECK(relationships[0] ==
          de::Relationship{"rId1", std::string(officeRelationships) + "image", "media/image1.png", false});
    CHECK(relationships[1].target == "https://example.com/?a=1&b");
    CHECK(relationships[1].external);
    CHECK(package.relationships("custom/unknown.bin").empty());

    const auto xml = de::OpcPackage::xmlOf(*package.mainPart(), {});
    REQUIRE(xml.ok());
    CHECK(xml.value().root().text() == "text");
    CHECK(de::OpcPackage::xmlOf(*package.find("custom/unknown.bin"), {}).error().context ==
          "custom/unknown.bin");
}

TEST_CASE("a package that nobody changed is written with every part as it was") {
    Entries entries = smallPackage();
    entries.push_back({"word/theme.xml", std::string(5000, ' ')});
    const de::ZipEntry packed = de::pack("", bytes(std::string(5000, 'x'))).value();
    std::string deflated;
    for (const std::byte byte : packed.packed())
        deflated += static_cast<char>(byte);
    entries.push_back({"word/large.bin", deflated, 8, 0, packed.crc, packed.size});
    const auto package = open(entries);
    REQUIRE(package.ok());

    const auto file = de::readZip(written(package.value()), {});
    REQUIRE(file.ok());
    CHECK(file.value().size() == entries.size());
    CHECK(file.value().at(0).name == "[Content_Types].xml");
    for (const RawEntry& before : entries) {
        CAPTURE(before.name);
        const auto after = std::ranges::find(file.value(), before.name, &de::ZipEntry::name);
        REQUIRE(after != file.value().end());
        CHECK(after->method == before.method);
        CHECK(std::ranges::equal(after->packed(), bytesOf(before.packed)));
    }
}

TEST_CASE("changing a copy leaves the original alone") {
    const auto read = open(smallPackage());
    REQUIRE(read.ok());
    de::OpcPackage copy = read.value();
    REQUIRE(copy.setPart("word/document.xml", std::string(mainType), bytes("<new/>")).ok());
    REQUIRE(copy.setPart("word/media/image2.jpg", "image/jpeg", bytes("jpg")).ok());
    REQUIRE(copy.setPart("custom/known.bin", "application/known", bytes("known")).ok());
    REQUIRE(copy.setPart("word/notes.xml", "application/notes+xml", bytes("<notes/>")).ok());
    REQUIRE(copy.setRelationships("word/document.xml", {{"rId1", "urn:t", "notes.xml", false},
                                                        {"a", "urn:t", "https://x/?a&\"", true}})
                .ok());
    REQUIRE(copy.setRelationships("word/notes.xml", {{"rId1", "urn:t", "document.xml", false}}).ok());
    REQUIRE(copy.removePart("word/media/image1.png").ok());

    const de::OpcPackage again = reopened(copy);
    CHECK(again.parts().size() == 8);
    CHECK(textOf(again.mainPart()) == "<new/>");
    CHECK(again.find("word/media/image1.png") == nullptr);
    CHECK(again.find("word/media/image2.jpg")->contentType == "image/jpeg");
    CHECK(again.find("word/notes.xml")->contentType == "application/notes+xml");
    CHECK(again.find("custom/unknown.bin")->contentType.empty());
    CHECK(again.find("custom/known.bin")->contentType == "application/known"); // its type is its own
    REQUIRE(again.relationships("word/document.xml").size() == 2);
    CHECK(again.relationships("word/document.xml")[1] ==
          de::Relationship{"a", "urn:t", "https://x/?a&\"", true});
    CHECK(again.relationships("word/notes.xml").size() == 1);

    CHECK(textOf(read.value().mainPart()) == "<document>text</document>");
    CHECK(read.value().find("word/media/image1.png") != nullptr);
    CHECK(read.value().relationships("word/document.xml").size() == 2);
}

TEST_CASE("a removed part takes its relationships and its content type along") {
    de::OpcPackage package = open(smallPackage()).value();
    REQUIRE(package.setPart("word/notes.xml", "application/notes+xml", bytes("<n/>")).ok());
    REQUIRE(package.setRelationships("word/notes.xml", {{"rId1", "urn:t", "a", true}}).ok());
    REQUIRE(package.removePart("Word/Notes.xml").ok());
    CHECK(package.find("word/_rels/notes.xml.rels") == nullptr);
    CHECK(package.relationships("word/notes.xml").empty());
    REQUIRE(package.setRelationships("word/document.xml", {}).ok());
    CHECK(package.find("word/_rels/document.xml.rels") == nullptr);
    CHECK(reopened(package).find("word/notes.xml") == nullptr);
}

TEST_CASE("an empty content type counts as none") { // found by random changes
    Entries entries = smallPackage();
    entries[0].packed =
        typesPart(mainType, R"(<Override PartName="/word/media/image1.png" ContentType=""/>)");
    de::OpcPackage package = open(entries).value();
    CHECK(package.find("word/media/image1.png")->contentType == "image/png");
    REQUIRE(package.removePart("custom/unknown.bin").ok());
    CHECK(reopened(package).find("word/media/image1.png")->contentType == "image/png");
}

TEST_CASE("a new package can be made and opened") {
    de::OpcPackage package;
    CHECK(package.mainPart() == nullptr);
    REQUIRE(package.setPart("word/document.xml", std::string(mainType), bytes("<d/>")).ok());
    REQUIRE(package
                .setRelationships("", {{"rId1", std::string(officeRelationships) + "officeDocument",
                                        "word/document.xml", false}})
                .ok());
    CHECK(reopened(package).mainPart()->contentType == mainType);
    CHECK(written(package) == written(package)); // no date or chance in it
    CHECK_FALSE(package.setPart("../evil.xml", "", {}).ok());
    CHECK_FALSE(package.setPart("[Content_Types].xml", "", {}).ok());
}

TEST_CASE("harmful names of parts are refused") {
    for (const char* name : {"/word/a.xml", "../a.xml", "word\\a.xml", "C:/a.xml", "%2e%2e/a.xml"}) {
        CAPTURE(name);
        Entries entries = smallPackage();
        entries.push_back({name, "x"});
        CHECK(mentions(problemOf(entries), "name"));
    }
    Entries entries = smallPackage();
    entries.push_back({std::string("a\0b", 3), "x"});
    CHECK(mentions(problemOf(entries), "name"));
    entries.back() = {"WORD/Document.xml", "x"};
    CHECK(mentions(problemOf(entries), "same name"));
    entries.back() = {"[content_types].XML", "x"};
    CHECK(mentions(problemOf(entries), "same name"));
}

TEST_CASE("names of old archives are checked in the form in which they are written") {
    Entries entries = smallPackage();
    entries.push_back({"word/caf\x82.png", "x"});
    {
        const auto package = open(entries);
        REQUIRE(package.ok());
        CHECK(reopened(package.value()).find("word/caf\xC3\xA9.png") != nullptr);
    }
    entries.push_back({"word/caf\xC3\xA9.png", "x"});
    CHECK(mentions(problemOf(entries), "same name"));
    entries.back() = {"../\x82.png", "x"};
    CHECK(mentions(problemOf(entries), "name that is not allowed"));
    entries.back() = {"\x82.png", "x", 0, 1U << 11U}; // says that it is UTF-8
    CHECK(mentions(problemOf(entries), "name that is not allowed"));
}

TEST_CASE("lists of relationships are changed as such only") {
    de::OpcPackage package = open(smallPackage()).value();
    CHECK_FALSE(package.setPart("word/_rels/document.xml.rels", "x/y", bytes("<a/>")).ok());
    CHECK_FALSE(package.setPart("_rels/.RELS", "x/y", bytes("<a/>")).ok());
    CHECK_FALSE(package.removePart("word/_rels/Document.xml.rels").ok());
    CHECK(package.relationships("word/document.xml").size() == 2);
    CHECK(reopened(package).relationships("word/document.xml").size() == 2);
    CHECK(package.setPart("word/other.rels", "x/y", bytes("<a/>")).ok()); // no such list
    CHECK(package.removePart("word/none.xml").ok());
}

TEST_CASE("a list of relationships has the limits of one whatever its type and place") {
    Entries entries = smallPackage();
    const std::string list = relationshipsPart({relationshipTo("rId1", "image", std::string(2000, 'x'))});
    entries.push_back({"custom/_rels/unknown.bin.rels", list});
    entries[0].packed = typesPart(
        mainType, R"(<Override PartName="/custom/_rels/unknown.bin.rels" ContentType="image/png"/>)");
    de::Limits limits;
    limits.xmlPart = list.size() - 1;
    CHECK(mentions(problemOf(entries, limits), "an XML part: at most"));
    limits.xmlPart = list.size();
    limits.relationships = 4;
    CHECK(problemOf(entries, limits).empty());
    limits.relationships = 3; // without this list it would be enough
    CHECK(problemOf(entries, limits) == "relationships of the file: at most 3");
}

TEST_CASE("folders in the archive are no parts, but their names count") {
    Entries entries = smallPackage();
    entries.push_back({"word/", ""});
    {
        const auto package = open(entries);
        REQUIRE(package.ok());
        CHECK(package.value().parts().size() == 5);
    }
    // Java deflates also nothing, which takes two bytes.
    entries.back() = {"word/", std::string("\x03\0", 2), 8, 0, 0, 0};
    CHECK(problemOf(entries).empty());
    {
        const auto package = open(entries);
        REQUIRE(package.ok());
        CHECK(package.value().parts().size() == 5);
    }
    entries.back() = {"word/", "\x4B\x04", 8, 0, 0, 0}; // damaged, so nobody knows what it holds
    CHECK(mentions(problemOf(entries), "name"));
    entries.back() = {"../word/", ""};
    CHECK(mentions(problemOf(entries), "name"));
    entries.back() = {"word/", "hidden"};
    CHECK(mentions(problemOf(entries), "name"));
}

TEST_CASE("files of other kinds are refused with a message that says so") {
    CHECK(mentions(open("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1 and more").error().message, "password"));
    CHECK(mentions(open("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1 and more").error().message, ".doc"));
    CHECK(mentions(open("just text").error().message, "not a Word document"));
    CHECK(mentions(open("").error().message, "not a Word document"));
    CHECK(mentions(problemOf({{"content.xml", "<a/>"}}), "not a Word document"));

    Entries entries = smallPackage();
    entries[0].packed =
        typesPart("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml");
    CHECK(mentions(problemOf(entries), "not a Word document"));
    entries[0].packed = typesPart("application/vnd.ms-word.document.macroEnabled.main+xml");
    CHECK(mentions(problemOf(entries), "macros"));
    entries[0].packed = typesPart(
        mainType,
        R"(<Override PartName="/custom/unknown.bin" ContentType="application/vnd.ms-office.vbaProject"/>)");
    CHECK(mentions(problemOf(entries), "macros"));

    entries = smallPackage();
    entries[1].packed = relationshipsPart(
        {R"(Id="r" Type="http://purl.oclc.org/ooxml/officeDocument/relationships/officeDocument" Target="word/document.xml")"});
    CHECK(mentions(problemOf(entries), "Strict"));

    entries = smallPackage();
    entryNamed(entries, "word/document.xml").flags = 1;
    CHECK(mentions(problemOf(entries), "password"));
}

TEST_CASE("a template is opened like a document") {
    Entries entries = smallPackage();
    entries[0].packed =
        typesPart("application/vnd.openxmlformats-officedocument.wordprocessingml.template.main+xml");
    CHECK(problemOf(entries).empty());
}

TEST_CASE("a DOCTYPE in the parts that describe the package is refused") {
    for (const char* name : {"[Content_Types].xml", "_rels/.rels", "word/_rels/document.xml.rels"}) {
        Entries entries = smallPackage();
        std::string& xml = entryNamed(entries, name).packed;
        xml = "<!DOCTYPE x>" + xml.substr(xml.starts_with("<?") ? xml.find("?>") + 2 : 0);
        CAPTURE(name);
        CHECK(mentions(problemOf(entries), "DOCTYPE"));
    }
}

TEST_CASE("a file without its main part or with a damaged one is not opened") {
    for (const char* name :
         {"[Content_Types].xml", "_rels/.rels", "word/document.xml", "word/_rels/document.xml.rels"}) {
        Entries entries = smallPackage();
        entryNamed(entries, name).crc = 1;
        CAPTURE(name);
        CHECK(problemOf(entries) == damaged);
    }
    Entries entries = smallPackage();
    entryNamed(entries, "word/document.xml").name = "word/other.xml";
    CHECK(problemOf(entries) == damaged);
    entries = smallPackage();
    entries[1].packed = relationshipsPart({relationshipTo("rId1", "officeDocument", "../document.xml")});
    CHECK(problemOf(entries) == damaged);
}

TEST_CASE("another part that is damaged is marked and kept") {
    Entries entries = smallPackage();
    entryNamed(entries, "word/media/image1.png").crc = 1;
    entries.push_back(
        {"custom/_rels/unknown.bin.rels", "<Relationships><Relationship Id='1'/></Relationships>"});
    const auto package = open(entries);
    REQUIRE(package.ok());
    const de::Part* image = package.value().find("word/media/image1.png");
    CHECK(image->isDamaged);
    CHECK_FALSE(package.value().mainPart()->isDamaged);
    CHECK(de::OpcPackage::bytesOf(*image).error().message == damaged);
    CHECK(package.value().find("custom/_rels/unknown.bin.rels")->isDamaged);
    CHECK(package.value().relationships("custom/unknown.bin").empty());

    const auto file = de::readZip(written(package.value()), {}).value();
    const auto after = std::ranges::find(file, "word/media/image1.png", &de::ZipEntry::name);
    CHECK(std::ranges::equal(after->packed(), image->entry.packed()));
    CHECK(after->crc == 1);
}

TEST_CASE("each limit of a package allows its value and nothing above it") {
    const Entries entries = smallPackage();
    const std::string file = zipOf(entries);
    std::size_t all = 0;
    for (const RawEntry& entry : entries)
        all += entry.packed.size();

    const auto isExact = [&](auto limit, std::size_t most, std::string_view message) {
        CAPTURE(message);
        de::Limits limits;
        limits.*limit = most;
        CHECK(problemOf(entries, limits).empty());
        limits.*limit = most - 1;
        const auto package = open(entries, limits);
        REQUIRE_FALSE(package.ok());
        CHECK(package.error().code == de::ErrorCode::LimitExceeded);
        CHECK(mentions(package.error().message, message));
    };
    isExact(&de::Limits::docxFile, file.size(), "the file: at most");
    isExact(&de::Limits::zipEntries, entries.size(), "parts of the file: at most");
    isExact(&de::Limits::unpacked, all, "all parts of the file unpacked: at most");
    isExact(&de::Limits::xmlPart, entries[0].packed.size(), "an XML part: at most");
    isExact(&de::Limits::mediaPart, 16, "a media part: at most");
    isExact(&de::Limits::relationships, 3, "relationships of the file: at most 2");
}

TEST_CASE("a part that is unpacked in vain counts for the limit of all") {
    // Otherwise many damaged ones take any amount of time.
    Entries entries = smallPackage();
    for (const char* name : {"x/1.bin", "x/2.bin", "x/3.bin"})
        entries.push_back({name, std::string(100'000, 'x'), 0, 0, 1});
    de::Limits limits;
    limits.unpacked = 250'000;
    CHECK(mentions(problemOf(entries, limits), "all parts of the file unpacked"));
}

TEST_CASE("reading ends when it is cancelled or the source fails") {
    std::stop_source stop;
    stop.request_stop();
    const std::string file = zipOf(smallPackage());
    de::MemorySource source(bytesOf(file));
    CHECK(de::OpcPackage::read(source, {}, stop.get_token()).error().message == de::cancelledError().message);

    class LostDisk : public de::ByteSource {
    public:
        de::Result<std::size_t> read(std::uint64_t offset, std::span<std::byte> into) override {
            if (offset > 0)
                return de::Error{de::ErrorCode::InvalidArgument, "the disk is gone", {}};
            into[0] = std::byte{'P'};
            return std::size_t{1};
        }
    } lost;
    CHECK(de::OpcPackage::read(lost, {}).error().message == "the disk is gone");
}
