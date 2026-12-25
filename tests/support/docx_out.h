#pragma once

#include "io/docx/docx_exporter.h"
#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>

// Writing .docx files, for tests of the writer.
namespace de::test {

struct Written {
    std::string file;
    LossReport report;
};

inline Written write(const Document& document, const ExportContext& context = {}) {
    MemorySink sink;
    auto result = DocxExporter().write(document, context, sink, {});
    INFO((result.ok() ? std::string() : result.error().message + ": " + result.error().context));
    REQUIRE(result.ok());
    std::string file;
    for (const std::byte each : sink.bytes())
        file += static_cast<char>(each);
    return {std::move(file), std::move(result).value()};
}

inline OpcPackage packageOf(std::string_view file) {
    MemorySource source(bytesOf(file));
    auto package = OpcPackage::read(source, {});
    REQUIRE(package.ok());
    return std::move(package).value();
}

inline std::string partOf(const OpcPackage& package, std::string_view name) {
    const Part* const part = package.find(name);
    REQUIRE(part != nullptr);
    const auto bytes = OpcPackage::bytesOf(*part);
    REQUIRE(bytes.ok());
    std::string text;
    for (const std::byte each : bytes.value())
        text += static_cast<char>(each);
    return text;
}
inline std::string partOf(std::string_view file, std::string_view name) {
    return partOf(packageOf(file), name);
}

inline Document withoutPackage(Document document) {
    document.original = nullptr;
    return document;
}

// Where two documents differ, for the message of a failing test. Empty: nowhere.
inline std::string differenceOf(const Document& a, const Document& b) {
    std::string result;
    const auto compare = [&](bool isSame, std::string_view what) {
        if (!isSame)
            result += std::string(what) + " ";
    };
    compare(*a.styles == *b.styles, "styles");
    compare(*a.numbering == *b.numbering, "numbering");
    compare(*a.settings == *b.settings, "settings");
    compare(*a.finalSection == *b.finalSection, "section");
    compare(*a.anchors == *b.anchors, "anchors");
    compare(*a.comments == *b.comments, "comments");
    compare(a.stories->size() == b.stories->size(), "number-of-stories");
    Document rest = b;
    rest.stories = a.stories;
    if (!equalIgnoringBlockIds(a, b) && (result.empty() || !(*a.stories == *b.stories)))
        result += "stories?";
    return result;
}

} // namespace de::test
