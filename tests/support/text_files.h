#pragma once

#include "core/model/validate.h"
#include "io/base/exporter.h"
#include "io/base/importer.h"
#include "io/base/unicode.h"
#include "support/build.h"
#include "support/xml.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Reading and writing text files, for tests of the plain text and Markdown formats.
namespace de::test {

struct WrittenText {
    std::string file;
    std::vector<std::string> lost; // what the report says, in its order
};

inline std::vector<std::string> detailsOf(const LossReport& report) {
    std::vector<std::string> result;
    result.reserve(report.items.size());
    for (const LossItem& each : report.items)
        result.push_back(toUtf8(each.detail));
    return result;
}

template <class Exporter>
WrittenText writtenBy(Exporter&& exporter, const Document& document, const ExportContext& context = {}) {
    MemorySink sink;
    const auto result = exporter.write(document, context, sink, {});
    INFO((result.ok() ? std::string() : result.error().message));
    REQUIRE(result.ok());
    std::string file;
    for (const std::byte each : sink.bytes())
        file += static_cast<char>(each);
    return {std::move(file), detailsOf(result.value())};
}

template <class Importer> ImportResult readBy(Importer&& importer, std::string_view file) {
    MemorySource source(bytesOf(file));
    auto result = importer.read(source, {}, {});
    INFO((result.ok() ? std::string() : result.error().message + ": " + result.error().context));
    REQUIRE(result.ok());
    REQUIRE(validate(result.value().document).empty());
    return std::move(result).value();
}

// Why it is refused.
template <class Importer>
std::string refusalBy(Importer&& importer, std::string_view file, const Limits& limits = {}) {
    MemorySource source(bytesOf(file));
    const auto result = importer.read(source, limits, {});
    REQUIRE_FALSE(result.ok());
    return result.error().message;
}

} // namespace de::test
