#include "io/docx/docx_verifier.h"

#include "io/base/unicode.h"
#include "io/docx/docx_importer.h"
#include "io/docx/docx_summary.h"
#include "io/docx/opc_package.h"
#include "io/docx/part_name.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace de {

namespace {

Error failed(std::string what, std::string where) {
    return Error{ErrorCode::InvalidArgument, "the file that was written is wrong: " + std::move(what),
                 std::move(where)};
}

// ---- The parts ----

// XML 1.0 forbids most control characters, also as &#1;. The parser takes them.
bool hasForbiddenCharacter(std::string_view xml) {
    const auto isForbidden = [](std::uint32_t code) {
        return (code < 0x20 && code != '\t' && code != '\n' && code != '\r') ||
               (code >= 0xD800 && code <= 0xDFFF) || code == 0xFFFE || code == 0xFFFF || code > 0x10FFFF;
    };
    for (std::size_t at = 0; at < xml.size(); ++at) {
        const auto unit = static_cast<unsigned char>(xml[at]);
        if (isForbidden(unit))
            return true;
        if (unit == 0xEF && xml.size() - at >= 3) { // U+FFFE and U+FFFF
            const std::string_view character = xml.substr(at, 3);
            if (character == "\xEF\xBF\xBE" || character == "\xEF\xBF\xBF")
                return true;
        }
        if (unit != '&' || at + 1 == xml.size() || xml[at + 1] != '#')
            continue;
        at += 2;
        const bool isHex = at < xml.size() && xml[at] == 'x';
        std::uint32_t code = 0;
        for (at += isHex ? 1 : 0; at < xml.size() && xml[at] != ';' && code <= 0x10FFFF; ++at) {
            const char digit = xml[at];
            const int value = digit >= '0' && digit <= '9'            ? digit - '0'
                              : isHex && digit >= 'a' && digit <= 'f' ? digit - 'a' + 10
                              : isHex && digit >= 'A' && digit <= 'F' ? digit - 'A' + 10
                                                                      : -1;
            if (value < 0)
                return true;
            code = code * (isHex ? 16 : 10) + static_cast<std::uint32_t>(value);
        }
        if (isForbidden(code))
            return true;
    }
    return false;
}

// What an attribute that names a relationship must lead to. Empty: anything.
std::string_view expectedType(const XmlElement& element) {
    if (element.namespaceUri() == drawingUri && element.localName() == "blip")
        return "/image";
    if (element.namespaceUri() != wordUri)
        return "";
    const std::string_view name = element.localName();
    return name == "headerReference"   ? "/header"
           : name == "footerReference" ? "/footer"
           : name == "hyperlink"       ? "/hyperlink"
                                       : "";
}

// The IDs in the part that lead nowhere or to something else.
std::set<std::string> brokenIds(const OpcPackage& package, const Part& part, const XmlElement& root) {
    std::map<std::string_view, bool> known; // whether the target is there
    std::map<std::string_view, std::string_view> types;
    for (const Relationship& each : package.relationships(part.entry.name)) {
        const auto name = each.external ? std::nullopt : resolveTarget(part.entry.name, each.target);
        known.emplace(each.id, each.external || (name && package.find(*name) != nullptr));
        types.emplace(each.id, each.type);
    }
    std::set<std::string> result;
    forEachElement(root, [&](const XmlElement& element) {
        for (const XmlAttribute& each : element.attributes()) {
            if (!isRelationshipId(each))
                continue;
            const auto found = known.find(each.value);
            if (found == known.end() || !found->second ||
                !types.at(found->first).ends_with(expectedType(element)))
                result.emplace(each.value);
        }
        return true;
    });
    return result;
}

bool isXml(const Part& part) {
    return part.contentType.ends_with("+xml") || part.contentType.ends_with("/xml");
}

// The notes and comments that the text of a package refers to, and those that it has, such as "endnote 2".
// Not from endnotes, which we do not write.
struct References {
    std::set<std::string> asked, there;
    std::set<std::string> ranges, marks; // of comments: what they are on, and the sign that Word shows

    static bool isList(const Part& part) { // of notes or comments
        return part.contentType.ends_with("notes+xml") || part.contentType.ends_with("comments+xml");
    }
    void addList(const Part& part, const XmlElement& root) {
        if (isList(part))
            for (const XmlElement& each : childrenOf(root))
                if (each.namespaceUri() == wordUri &&
                    part.contentType.ends_with(std::string(each.localName()) + "s+xml"))
                    there.insert(nameOf(each, each.localName()));
    }
    void addText(const Part& part, const XmlElement& root) {
        const std::string_view type = part.contentType;
        if (!type.ends_with(".main+xml") && !type.ends_with("header+xml") && !type.ends_with("footer+xml") &&
            !type.ends_with("footnotes+xml") && !type.ends_with("comments+xml"))
            return;
        forEachElement(root, [&](const XmlElement& each) {
            if (each.namespaceUri() != wordUri)
                return true;
            if (each.is(wordUri, "footnoteReference"))
                asked.insert(nameOf(each, "footnote"));
            else if (each.is(wordUri, "endnoteReference"))
                asked.insert(nameOf(each, "endnote"));
            else if (each.is(wordUri, "commentReference"))
                marks.insert(nameOf(each, "comment"));
            else if (each.is(wordUri, "commentRangeStart"))
                ranges.insert(nameOf(each, "comment"));
            return !each.localName().ends_with("Pr"); // there is no text in properties
        });
    }
    std::set<std::string> missing() const {
        std::set<std::string> result;
        for (const std::set<std::string>* const all : {&asked, &marks})
            std::ranges::set_difference(*all, there, std::inserter(result, result.end()));
        for (const std::string& each : ranges)
            if (there.contains(each) && !marks.contains(each))
                result.insert("the reference to " + each);
        return result;
    }

private:
    static std::string nameOf(const XmlElement& element, std::string_view kind) {
        return std::string(kind) + " " + std::string(element.attribute(wordUri, "id").value_or(""));
    }
};

// All broken IDs of a package that was opened: those may stay as they are.
std::set<std::string> brokenBefore(const OpcPackage* original, const CancelToken& cancel) {
    std::set<std::string> result;
    if (original == nullptr)
        return result;
    for (const auto& [key, part] : original->parts()) {
        if (part.isDamaged || !isXml(part))
            continue;
        if (const auto xml = OpcPackage::xmlOf(part, Limits(), cancel))
            result.merge(brokenIds(*original, part, xml.value().root()));
    }
    return result;
}

// What already led nowhere in a package that was opened.
std::set<std::string> missingBefore(const OpcPackage* original, const CancelToken& cancel) {
    References references;
    if (original != nullptr)
        for (const auto& [key, part] : original->parts())
            if (!part.isDamaged && isXml(part))
                if (const auto xml = OpcPackage::xmlOf(part, Limits(), cancel)) {
                    references.addList(part, xml.value().root());
                    references.addText(part, xml.value().root());
                }
    return references.missing();
}

Result<void> checkParts(const OpcPackage& written, const OpcPackage* original, const CancelToken& cancel) {
    std::optional<std::set<std::string>> before;
    References references; // of the parts that we wrote, to any part
    for (const auto& [key, part] : written.parts()) {
        const Part* const old = original == nullptr ? nullptr : original->find(part.entry.name);
        const bool isOld = old != nullptr && old->entry.crc == part.entry.crc &&
                           old->entry.size == part.entry.size && old->isDamaged == part.isDamaged;
        if (!isXml(part))
            continue;
        if (isOld) {
            if (!part.isDamaged && References::isList(part))
                if (const auto xml = OpcPackage::xmlOf(part, Limits(), cancel))
                    references.addList(part, xml.value().root());
            continue;
        }
        const auto bytes = OpcPackage::bytesOf(part, cancel);
        if (!bytes)
            return bytes.error();
        const auto* const text = reinterpret_cast<const char*>(bytes.value().data()); // NOLINT: bytes as text
        if (hasForbiddenCharacter({text, bytes.value().size()}))
            return failed("a character that XML forbids", part.entry.name);
        const auto xml = XmlDocument::parse(bytes.value(), Limits(), cancel);
        if (!xml)
            return xml.error();
        for (std::string id : brokenIds(written, part, xml.value().root())) {
            if (!before)
                before = brokenBefore(original, cancel);
            // One that was taken in another part got a longer name there.
            while (!before->contains(id) && id.ends_with('x'))
                id.pop_back();
            if (!before->contains(id))
                return failed("the relationship " + id + " leads nowhere", part.entry.name);
        }
        references.addList(part, xml.value().root());
        references.addText(part, xml.value().root());
    }
    if (const std::set<std::string> missing = references.missing(); !missing.empty()) {
        const std::set<std::string> known = missingBefore(original, cancel);
        for (const std::string& each : missing)
            if (!known.contains(each))
                return failed(each + " is missing", "");
    }
    return {};
}

// ---- The content ----

// The first thing that the reader of the file cannot keep. Empty if there is none, or if the reader of the
// original file could not keep it either.
std::u16string lostIn(const LossReport& report, const Document& document, const CancelToken& cancel) {
    const auto isLost = [](const LossItem& each) { return each.severity == LossSeverity::Lost; };
    if (std::ranges::none_of(report.items, isLost))
        return {};
    LossReport before;
    if (document.original)
        if (auto old = DocxImporter::read(document.original, Limits(), cancel))
            before = std::move(old).value().report;
    for (const LossItem& each : report.items)
        if (isLost(each) && std::ranges::none_of(before.items, [&](const LossItem& known) {
                return isLost(known) && (known.code == LossCode::More ||
                                         (known.code == each.code && known.detail == each.detail));
            }))
            return each.detail.empty() ? u"more" : each.detail;
    return {};
}

} // namespace

Result<void> verifyDocx(const Document& document, ByteSource& file, const CancelToken& cancel) {
    try {
        auto read = OpcPackage::read(file, Limits(), cancel);
        if (!read)
            return read.error();
        const auto package = std::make_shared<const OpcPackage>(std::move(read).value());
        if (const auto parts = checkParts(*package, document.original.get(), cancel); !parts)
            return parts;
        const auto again = DocxImporter::read(package, Limits(), cancel);
        if (!again)
            return again.error();
        const DocumentSummary found = summaryOf(again.value().document);
        if (!summaryOf(document).isIn(found) && !summaryOf(document, true).isIn(found))
            return failed("its text is another one", "");
        if (const std::u16string lost = lostIn(again.value().report, document, cancel); !lost.empty())
            return failed("something in it is lost when it is opened", toUtf8(lost));
        return {};
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "check a document"};
    } catch (const std::exception& other) { // such as one of the source
        return Error{ErrorCode::InvalidArgument, other.what(), "check a document"};
    }
}

} // namespace de
