#pragma once

#include "io/docx/docx_exporter.h"
#include "io/docx/docx_verifier.h"
#include "support/docx.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

// What the check before a save finds wrong. Empty: nothing.
inline std::string verified(const Document& document, std::string_view file) {
    MemorySource source(bytesOf(file));
    const auto result = verifyDocx(document, source, {});
    return result.ok() ? "" : result.error().message + ": " + result.error().context;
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

// Where two documents with the same IDs differ, for the message of a failing test. Empty: nowhere.
inline std::string differenceOf(const Document& a, const Document& b) {
    std::string result;
    const auto compare = [&](bool isSame, const std::string& what) {
        if (!isSame)
            result += what + " ";
    };
    compare(*a.styles == *b.styles, "styles");
    compare(*a.numbering == *b.numbering, "numbering");
    compare(*a.settings == *b.settings, "settings");
    compare(*a.finalSection == *b.finalSection, "section");
    compare(*a.comments == *b.comments, "comments");
    compare(a.stories->size() == b.stories->size(), "number-of-stories");
    if (a.anchors->size() != b.anchors->size())
        result += "number-of-anchors ";
    else
        for (std::size_t i = 0; i < a.anchors->size(); ++i)
            compare(a.anchors->at(i) == b.anchors->at(i), "anchor-" + std::to_string(i + 1));
    for (const Ref<Story>& story : *a.stories) {
        const Ref<Story> other = b.stories->find(story->id);
        if (!other || *other == *story)
            continue;
        result += "story-" + std::to_string(story->id.value) + ":";
        for (std::size_t i = 0; i < std::max(story->blocks.size(), other->blocks.size()); ++i)
            if (i >= story->blocks.size() || i >= other->blocks.size() ||
                !(story->blocks.at(i) == other->blocks.at(i)))
                result += "block-" + std::to_string(i) + " ";
        if (story->docxId != other->docxId || story->kind != other->kind)
            result += "kind-or-name ";
    }
    if (result.empty() && !(a == b))
        result = "something";
    return result;
}

} // namespace de::test
