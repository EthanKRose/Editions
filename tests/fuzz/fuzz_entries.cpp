#include "fuzz/fuzz_entries.h"

#include "core/commands/text.h"
#include "core/edit/editor.h"
#include "core/model/validate.h"
#include "core/model/walk.h"
#include "fuzz/seeds.h"
#include "io/docx/docx_exporter.h"
#include "io/docx/docx_importer.h"
#include "io/docx/docx_verifier.h"
#include "io/docx/opc_package.h"
#include "io/docx/part_name.h"
#include "io/docx/xml_writer.h"
#include "io/markdown/markdown_exporter.h"
#include "io/markdown/markdown_importer.h"
#include "io/rtf/rtf_exporter.h"
#include "io/rtf/rtf_importer.h"
#include "io/text/text_exporter.h"
#include "io/text/text_importer.h"
#include "support/package.h"
#include "support/rich_docx.h"
#include "support/xml.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fuzz {

namespace {

void require(bool holds, const char* what) {
    if (!holds)
        throw std::logic_error(what);
}

// Small, so that no input takes long or much memory.
de::Limits smallLimits() {
    de::Limits limits;
    limits.unpacked = 4 * de::Limits::megabyte;
    limits.xmlPart = de::Limits::megabyte;
    limits.mediaPart = 2 * de::Limits::megabyte;
    limits.zipEntries = 1000;
    limits.xmlDepth = 64;
    limits.xmlNodes = 10'000;
    limits.xmlNamespaces = 64;
    limits.relationships = 1000;
    limits.rtfDepth = 64;
    limits.keptBytes = 16 * de::Limits::megabyte;
    return limits;
}

de::Result<de::OpcPackage> open(std::span<const std::byte> file, const de::Limits& limits) {
    de::MemorySource source(file);
    return de::OpcPackage::read(source, limits);
}

// Writes the package, reads it again and compares.
void checkWritten(const de::OpcPackage& package) {
    de::MemorySink sink;
    require(package.write(sink).ok(), "a package that was read cannot be written");
    const auto again = open(sink.bytes(), {});
    require(again.ok(), "a written package cannot be read");
    require(again.value().parts().size() == package.parts().size(), "a part is lost");
    for (const auto& [key, part] : package.parts()) {
        const de::Part* const other = again.value().find(part.entry.name);
        require(other != nullptr, "a part is lost");
        require(std::ranges::equal(other->entry.packed(), part.entry.packed()), "a part has changed");
        require(other->contentType == part.contentType, "a content type has changed");
        require(other->isDamaged == part.isDamaged, "a damaged part has changed");
        require(std::ranges::equal(again.value().relationships(part.entry.name),
                                   package.relationships(part.entry.name)),
                "relationships have changed");
        for (const de::Relationship& relationship : package.relationships(part.entry.name))
            if (const auto name = de::resolveTarget(part.entry.name, relationship.target))
                require(de::partKey(*name).has_value(), "a target leads to a forbidden name");
        if (!part.isDamaged)
            require(de::OpcPackage::bytesOf(part).ok(), "a checked part cannot be unpacked");
    }
}

void checkPackage(std::span<const std::byte> file) {
    auto package = open(file, smallLimits());
    if (!package)
        return;
    require(package.value().mainPart() != nullptr, "a package without a main part");
    checkWritten(package.value());
    // With a change, the content types are written anew.
    de::OpcPackage changed = package.value();
    require(changed.setPart("added/part.bin", "application/x-added", {}).ok(), "no part added");
    std::vector<de::Relationship> relationships(changed.relationships("").begin(),
                                                changed.relationships("").end());
    require(changed.setRelationships("", std::move(relationships)).ok(), "no relationships written");
    checkWritten(changed);
}

void checkElement(const de::XmlElement& element, const de::Limits& limits) {
    const std::string source = element.xml();
    const auto namespaces = element.namespaces();
    const auto fragment = de::XmlDocument::parseFragment(source, namespaces, limits);
    require(fragment.ok(), "the XML of an element cannot be read");
    const de::XmlElement again = fragment.value().root();
    require(again.name() == element.name() && again.namespaceUri() == element.namespaceUri(),
            "an element has another name");
    require(again.text() == element.text(), "an element has another text");
    require(again.xml() == source, "an element has another content");
    require(again.namespaces() == namespaces, "an element needs other namespaces");

    // Where the prefixes that it needs mean something else, or nothing.
    de::XmlWriter writer;
    writer.start("place");
    writer.attribute("xmlns:a", "urn:not-the-same");
    writer.raw(source, namespaces);
    writer.end();
    const auto placed = parseXml(writer.finish());
    require(placed.ok(), "kept XML cannot be read at another place");
    const de::XmlElement there = placed.value().root().firstChild();
    require(there.is(element.namespaceUri(), element.localName()) && there.text() == element.text(),
            "kept XML has changed at another place");
}

std::vector<std::byte> written(de::Exporter&& exporter, const de::ImportResult& content) {
    de::ExportContext context;
    context.form = content.form;
    de::MemorySink sink;
    require(exporter.write(content.document, context, sink, {}).ok(), "a document cannot be written");
    return sink.bytes();
}

// RTF has what is cut off a picture in twips, and the document as a part of the picture. The size on the page
// stays the same.
std::vector<std::byte> withoutCrops(std::vector<std::byte> file) {
    std::string text;
    for (const std::byte each : file)
        text += static_cast<char>(each);
    for (const std::string_view word : {"\\piccrop", "\\picwgoal", "\\pichgoal"})
        for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at))
            text.erase(at, text.find('\\', at + 1) - at);
    file.resize(text.size());
    std::ranges::transform(text, file.begin(), [](char each) { return static_cast<std::byte>(each); });
    return file;
}

// Nothing if the file is refused; `verify` gets what was written of it.
// `comparable` takes out what may change a little each time.
template <class NewImporter, class Exporter, class Verify, class Comparable = std::identity>
void checkFile(std::span<const std::byte> file, NewImporter newImporter, Exporter /*type*/, Verify verify,
               Comparable comparable = {}) {
    de::MemorySource source(file);
    const auto read = newImporter().read(source, smallLimits(), {});
    if (!read) {
        require(read.error().message != de::invalidDocument, "the importer broke a rule");
        return;
    }
    require(de::validate(read.value().document).empty(), "an invalid document");
    const std::vector<std::byte> once = written(Exporter(), read.value());
    de::MemorySource first(once);
    const de::Result<void> check = verify(read.value(), first);
    require(check.ok(), check.ok() ? "" : check.error().message.c_str());
    de::MemorySource second(once);
    const auto again = newImporter().read(second, {}, {});
    require(again.ok(), "a written file cannot be read");
    require(comparable(written(Exporter(), again.value())) == comparable(once),
            "a file is another one after it was read and written again");
}

void checkSaved(const de::Document& document) {
    de::MemorySink sink;
    require(de::DocxExporter().write(document, {}, sink, {}).ok(), "a document cannot be written");
    de::MemorySource written(sink.bytes());
    const auto check = de::verifyDocx(document, written, {});
    require(check.ok(), check.ok() ? "" : check.error().message.c_str());
}

// Without the text of the first half of the paragraphs in the body. Nothing if a command refuses that.
std::optional<de::Document> withoutFirstHalf(const de::Document& document) {
    std::vector<std::pair<de::BlockId, std::uint32_t>> paragraphs;
    de::walk(document.stories->body()->blocks, [&](de::BlockId id, const de::Paragraph* paragraph) {
        if (paragraph != nullptr)
            paragraphs.emplace_back(id, static_cast<std::uint32_t>(paragraph->text.size()));
    });
    if (paragraphs.empty())
        return {};
    const auto [last, length] = paragraphs[paragraphs.size() / 2];
    de::Editor editor(document);
    editor.setTracking(false);
    const de::TextRange half{{paragraphs.front().first, 0}, {last, length}};
    if (!editor.run(de::insertText(editor.context(), u"", half)).ok())
        return {};
    require(de::validate(editor.document()).empty(), "a deletion made the document invalid");
    return editor.document();
}

} // namespace

void zip(std::span<const std::byte> file) { checkPackage(file); }

void description(std::span<const std::byte> xml) {
    std::string text;
    for (const std::byte byte : xml)
        text += static_cast<char>(byte);
    const std::size_t end = std::min(text.find('\0'), text.size());
    std::vector<RawEntry> entries = smallPackage();
    entries[0].packed = text.substr(0, end);
    entries[1].packed = text.substr(std::min(end + 1, text.size()));
    const std::string file = zipOf(entries);
    checkPackage(bytesOf(file));
}

void xml(std::span<const std::byte> part) {
    const de::Limits limits = smallLimits();
    const auto document = de::XmlDocument::parse(part, limits);
    if (!document)
        return;
    int left = 50; // elements to look at closely
    std::vector<de::XmlElement> open{document.value().root()};
    while (!open.empty() && left-- > 0) {
        const de::XmlElement element = open.back();
        open.pop_back();
        checkElement(element, limits);
        for (de::XmlElement child = element.firstChild(); child; child = child.next())
            open.push_back(child);
    }
}

void docx(std::span<const std::byte> parts) {
    static const std::vector<RawEntry> fixture = de::test::richDocx();
    std::vector<RawEntry> entries = fixture;
    std::string text;
    for (const std::byte byte : parts)
        text += static_cast<char>(byte);
    std::size_t start = 0;
    for (const std::string_view name : docxParts) {
        const std::size_t end = std::min(text.find('\0', start), text.size());
        entryNamed(entries, name).packed = text.substr(start, end - start);
        start = std::min(end + 1, text.size());
    }
    const std::string file = zipOf(entries);
    de::MemorySource source(bytesOf(file));
    const auto result = de::DocxImporter().read(source, smallLimits(), {});
    // The importer refuses what it made itself if that breaks a rule. That must never be needed.
    require(result.ok() || result.error().message != de::invalidDocument, "the importer broke a rule");
    require(!result.ok() || de::validate(result.value().document).empty(), "an invalid document");
    if (!result.ok())
        return;

    // What can be opened can be saved, and so can what is left when something in it is deleted.
    const de::Document& document = result.value().document;
    checkSaved(document);
    if (const auto rest = withoutFirstHalf(document))
        checkSaved(*rest);
}

void text(std::span<const std::byte> file) {
    checkFile(
        file, [] { return de::TextImporter(); }, de::TextExporter(),
        [](const de::ImportResult& content, de::ByteSource& written) {
            return de::verifyText(content.document, written, {});
        });
}

void markdown(std::span<const std::byte> file) {
    checkFile(
        file, [] { return de::MarkdownImporter(); }, de::MarkdownExporter(),
        [](const de::ImportResult& content, de::ByteSource& written) {
            de::ExportContext context;
            context.form = content.form;
            return de::verifyMarkdown(content.document, context, written, {});
        });
}

void rtf(std::span<const std::byte> file) {
    checkFile(
        file, [] { return de::RtfImporter(); }, de::RtfExporter(),
        [](const de::ImportResult& content, de::ByteSource& written) {
            return de::verifyRtf(content.document, written, {});
        },
        withoutCrops);
}

} // namespace fuzz
