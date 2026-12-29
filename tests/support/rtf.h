#pragma once

#include "core/model/validate.h"
#include "core/style/resolver.h"
#include "io/base/unicode.h"
#include "io/rtf/rtf_importer.h"
#include "support/build.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Reading RTF for tests.
namespace de::test {

// The value, which must be there.
template <class T> T valueOf(const std::optional<T>& value) {
    REQUIRE(value.has_value());
    return value.value_or(T{});
}

inline Result<ImportResult> tryRtf(std::string_view file, const Limits& limits = {}) {
    MemorySource source(bytesOf(file));
    return RtfImporter().read(source, limits, {});
}

inline ImportResult readRtf(std::string_view file) {
    auto result = tryRtf(file);
    INFO((result.ok() ? std::string() : result.error().message + ": " + result.error().context));
    REQUIRE(result.ok());
    REQUIRE(validate(result.value().document).empty());
    return std::move(result).value();
}

inline std::string rtfFixture(const std::string& name) {
    std::ifstream file(std::string(DE_FIXTURE_DIR "/rtf/") + name, std::ios::binary);
    REQUIRE(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}

// The content of a file with a font, some colors and these words at its start.
inline std::string rtf(std::string_view content, std::string_view tables = {}) {
    return R"({\rtf1\ansi\ansicpg1252\deff0{\fonttbl{\f0 Arial;}{\f1 Georgia;}{\f2\fcharset2 Symbol;}})"
           R"({\colortbl;\red255\green0\blue0;\red0\green0\blue255;\red255\green255\blue0;\red1\green2\blue3;})" +
           std::string(tables) + "\n" + std::string(content) + "}";
}

inline Ref<Paragraph> paragraphAt(const Document& document, std::size_t index) {
    return std::get<Ref<Paragraph>>(document.stories->body()->blocks.at(index));
}
inline Ref<Table> tableAt(const Document& document, std::size_t index) {
    return std::get<Ref<Table>>(document.stories->body()->blocks.at(index));
}

// The text with an end of line behind each paragraph, `|` behind each cell and `/` behind each row.
inline std::string shown(const BlockList& list) {
    std::string result;
    for (const Block& each : list) {
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&each)) {
            result += toUtf8((*paragraph)->text) + "\n";
        } else if (const auto* table = std::get_if<Ref<Table>>(&each)) {
            for (const Ref<Row>& row : (*table)->rows) {
                for (const Ref<Cell>& one : row->cells) {
                    std::string content = shown(one->children);
                    content.pop_back();
                    result += content + "|";
                }
                result += '/';
            }
        }
    }
    return result;
}
inline std::string shown(const Document& document) { return shown(document.stories->body()->blocks); }

// How the character looks, and the paragraph.
inline RunProps lookAt(const Document& document, std::size_t index, std::uint32_t offset) {
    const Paragraph& paragraph = *paragraphAt(document, index);
    for (const Run& run : paragraph.runs)
        if (offset < run.end)
            return *StyleResolver().run(document, paragraph.props, run.props);
    throw std::out_of_range("no text there"); // MSVC warns of a return after FAIL, others miss one
}
inline ParagraphProps lookOf(const Document& document, std::size_t index) {
    return *StyleResolver().paragraph(document, paragraphAt(document, index)->props);
}

inline std::vector<std::string> told(const LossReport& report) {
    std::vector<std::string> result;
    result.reserve(report.items.size());
    for (const LossItem& each : report.items)
        result.push_back(toUtf8(each.detail));
    return result;
}

} // namespace de::test
