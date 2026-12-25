#pragma once

#include "core/base/document_limits.h"
#include "core/base/result.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace de {

// What a file may hold (SPEC 8.6). Checked against what is really read or unpacked, never against sizes that
// the file claims. A value equal to the limit is allowed. A plain value; tests use smaller ones.
struct Limits {
    static constexpr std::size_t megabyte = std::size_t{1024} * 1024;

    DocumentLimits document;
    std::size_t docxFile = 512 * megabyte;
    std::size_t rtfFile = 256 * megabyte;
    std::size_t textFile = 64 * megabyte;                    // Markdown too
    std::uint64_t unpacked = std::uint64_t{1024} * megabyte; // all parts of a package together
    std::size_t xmlPart = 128 * megabyte;
    std::size_t mediaPart = mostImageBytes; // every part that is not XML
    std::size_t zipEntries = 10'000;
    std::size_t xmlDepth = 256;
    // Elements, attributes, declarations of namespaces, texts, CDATA, comments and processing instructions of
    // one part, each of which takes memory.
    std::size_t xmlNodes = 5'000'000;
    // Declarations that are in force at one place of a part. Each name is looked up among them.
    std::size_t xmlNamespaces = 256;
    std::size_t relationships = 20'000; // of the package
    std::size_t rtfDepth = 256;
    // What the reader makes for content that it keeps without understanding it: a few bytes in the file can
    // stand for a whole object, and one long name can belong to any number of them.
    std::size_t keptBytes = 256 * megabyte;
};

// The errors that name a limit, such as "ZIP entries: at most 10000" and "the file: at most 512 MB".
Error tooMany(const std::string& what, std::uint64_t most);
Error tooLarge(const std::string& what, std::uint64_t mostBytes);

} // namespace de
