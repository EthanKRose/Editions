#pragma once

#include "core/base/result.h"
#include "io/base/byte_stream.h"
#include "io/base/cancel_token.h"
#include "io/base/limits.h"
#include "io/docx/xml.h"
#include "io/docx/zip.h"

#include <cstddef>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

// From one part, or from the package, to a part or to something outside. The ID is valid in its source only.
struct Relationship {
    std::string id, type, target; // the target as written: see resolveTarget()
    bool external = false;        // never followed

    friend bool operator==(const Relationship&, const Relationship&) = default;
};

// One part of a package. Its bytes stay packed until someone asks for them.
struct Part {
    ZipEntry entry;          // its name is that of the part: word/document.xml
    std::string contentType; // empty if the package has none for it
    // It cannot be unpacked. It is still kept and written as it is.
    bool isDamaged = false;
};

// The parts of a .docx file with their content types and relationships (SPEC 8.2). A value: a copy shares the
// packed bytes, so an exporter changes a copy of the original and writes that. What nobody changed is written
// with the same packed bytes. const functions may be called on any thread.
class OpcPackage {
public:
    using Parts = std::map<std::string, Part, std::less<>>; // by partKey()

    OpcPackage(); // no parts yet; .xml and .rels have their content types

    // Reads everything into memory and unpacks each part once to check it, so that no later call can hit a
    // limit. Refuses what is not an ordinary Word document, each kind with a message of its own; a damaged
    // main part or list of its relationships, too. Other damaged parts are only marked.
    static Result<OpcPackage> read(ByteSource& source, const Limits& limits, const CancelToken& cancel = {});

    // All but [Content_Types].xml; also those that hold relationships.
    const Parts& parts() const { return parts_; }
    const Part* find(std::string_view name) const; // null if there is none
    // What the office document relationship of the package leads to. Not null in a package that was read.
    const Part* mainPart() const;
    // In the order of the file. None if the source has none or their list is damaged.
    std::span<const Relationship> relationships(std::string_view source) const; // empty: of the package

    // The unpacked bytes. Fails for a damaged part. May throw std::bad_alloc.
    static Result<std::vector<std::byte>> bytesOf(const Part& part, const CancelToken& cancel = {});
    // The same as XML. The context of an error is the name of the part.
    static Result<XmlDocument> xmlOf(const Part& part, const Limits& limits, const CancelToken& cancel = {});

    // Adds a part or replaces its content and type. Fails for a name that partKey() refuses, and for that of
    // a list of relationships, which setRelationships() writes. The three may throw std::bad_alloc.
    Result<void> setPart(std::string_view name, std::string contentType, std::vector<std::byte> bytes,
                         const CancelToken& cancel = {});
    // With its own relationships. Those to it are for the caller. Does nothing if there is no such part, and
    // fails for a list of relationships.
    Result<void> removePart(std::string_view name);
    // All relationships of the source; none removes the list.
    Result<void> setRelationships(std::string_view source, std::vector<Relationship> relationships);

    // Whether read() with these limits takes as many parts and relationships of such sizes.
    Result<void> checkSize(const Limits& limits) const;
    // The whole package as a file. May throw std::bad_alloc.
    Result<void> write(ByteSink& sink, const CancelToken& cancel = {}) const;

private:
    static Result<OpcPackage> readParts(ByteSource& source, const Limits& limits, const CancelToken& cancel);
    Result<void> addEntries(std::vector<ZipEntry> entries, const CancelToken& cancel);
    Result<void> readTypes(const Limits& limits, const CancelToken& cancel);
    Result<void> checkParts(const Limits& limits, const CancelToken& cancel);
    Result<void> readAllRelationships(const Limits& limits, const CancelToken& cancel);
    Result<void> checkKind() const;
    Result<void> store(const std::string& key, std::string_view name, std::string contentType,
                       std::vector<std::byte> bytes, const CancelToken& cancel);
    std::string_view defaultType(std::string_view key) const; // empty if there is none

    Parts parts_;
    std::map<std::string, std::vector<Relationship>, std::less<>>
        relationships_;                                             // by partKey() of the source
    std::vector<std::pair<std::string, std::string>> defaultTypes_; // extension in lower case, and type
    ZipEntry types_;                                                // [Content_Types].xml as it was read
    bool areTypesValid_ = false;                                    // it still fits the parts
};

} // namespace de
