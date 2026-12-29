#include "io/docx/opc_package.h"

#include "io/docx/package_xml.h"
#include "io/docx/part_name.h"

#include <algorithm>
#include <new>
#include <utility>

namespace de {

namespace {

constexpr std::string_view typesName = "[Content_Types].xml", typesKey = "[content_types].xml";
constexpr std::string_view relationshipsType = "application/vnd.openxmlformats-package.relationships+xml";
constexpr std::string_view officeDocument =
    "http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument";
constexpr std::string_view strictPrefix = "http://purl.oclc.org/ooxml/";
constexpr std::string_view mainTypePrefix = "application/vnd.openxmlformats-officedocument.wordprocessingml.";
constexpr std::string_view macroProject = "application/vnd.ms-office.vbaproject";

Error refused(std::string message, std::string context = {}) {
    return {ErrorCode::InvalidArgument, std::move(message), std::move(context)};
}
Error damagedFile(std::string context) {
    return refused("the file is damaged or not complete", std::move(context));
}
Error noWordDocument() { return refused("the file is not a Word document (.docx)"); }

std::string lowerCase(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return result;
}

bool holdsXml(std::string_view key, std::string_view contentType) {
    const std::string type = lowerCase(contentType);
    return type.ends_with("+xml") || type.ends_with("/xml") || key.ends_with(".rels");
}

bool startsWith(std::span<const std::byte> bytes, std::string_view start) {
    return bytes.size() >= start.size() &&
           std::ranges::equal(bytes.first(start.size()), std::as_bytes(std::span(start)));
}

std::string_view extensionOf(std::string_view key) {
    const std::string_view name = key.substr(key.rfind('/') + 1); // npos + 1 is 0
    const std::size_t period = name.rfind('.');
    return period == std::string_view::npos ? std::string_view{} : name.substr(period + 1);
}

Error withContext(Error error, const std::string& context) {
    error.context = context;
    return error;
}

} // namespace

OpcPackage::OpcPackage()
    : defaultTypes_{{"rels", std::string(relationshipsType)}, {"xml", "application/xml"}} {}

Result<OpcPackage> OpcPackage::read(ByteSource& source, const Limits& limits, const CancelToken& cancel) {
    try {
        return readParts(source, limits, cancel);
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", "open a document"};
    }
}

Result<OpcPackage> OpcPackage::readParts(ByteSource& source, const Limits& limits,
                                         const CancelToken& cancel) {
    auto file = readAll(source, limits.docxFile, cancel);
    if (!file)
        return file.error();
    if (startsWith(file.value(), "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1"))
        return refused("the file is protected with a password, or it is an old .doc file; Editions opens "
                       "neither");
    if (!startsWith(file.value(), "PK\x03\x04"))
        return noWordDocument();
    auto entries = readZip(std::move(file).value(), limits);
    if (!entries)
        return entries.error();

    OpcPackage package;
    if (const auto done = package.addEntries(std::move(entries).value(), cancel); !done)
        return done.error();
    if (const auto done = package.readTypes(limits, cancel); !done)
        return done.error();
    if (const auto done = package.checkParts(limits, cancel); !done)
        return done.error();
    if (const auto done = package.readAllRelationships(limits, cancel); !done)
        return done.error();
    return package;
}

Result<void> OpcPackage::addEntries(std::vector<ZipEntry> entries, const CancelToken& cancel) {
    bool hasTypes = false;
    for (ZipEntry& entry : entries) {
        std::uint64_t unpacked = 0;
        const bool isFolder = entry.name.ends_with('/') && checkEntry(entry, 0, unpacked, cancel).ok();
        if (cancel.stop_requested())
            return cancelledError();
        auto key = partKey(std::string_view(entry.name).substr(0, entry.name.size() - (isFolder ? 1 : 0)));
        if (!key)
            return refused("the file has a part with a name that is not allowed", entry.name);
        if (isFolder)
            continue;
        const bool isTypes = *key == typesKey;
        if (isTypes ? hasTypes : parts_.contains(*key))
            return refused("the file has two parts with the same name", entry.name);
        if (isTypes) {
            types_ = std::move(entry);
            hasTypes = true;
        } else {
            parts_.emplace(*std::move(key), Part{std::move(entry), {}, false});
        }
    }
    if (!hasTypes)
        return noWordDocument();
    return {};
}

Result<void> OpcPackage::readTypes(const Limits& limits, const CancelToken& cancel) {
    const std::uint64_t most = std::min<std::uint64_t>(limits.xmlPart, limits.unpacked);
    const auto bytes = unpack(types_, most, cancel);
    if (!bytes)
        return bytes.error().code == ErrorCode::LimitExceeded ? tooLarge("an XML part", most) : bytes.error();
    const auto document = XmlDocument::parse(bytes.value(), limits, cancel);
    if (!document)
        return withContext(document.error(), types_.name);
    const auto types = contentTypesOf(document.value());
    if (!types)
        return withContext(types.error(), types_.name);

    defaultTypes_.clear();
    std::map<std::string, std::string, std::less<>> defaults;
    for (const auto& [extension, type] : types.value().defaults)
        if (defaults.emplace(lowerCase(extension), type).second)
            defaultTypes_.emplace_back(lowerCase(extension), type);
    for (auto& [key, part] : parts_) {
        const auto type = defaults.find(extensionOf(key));
        if (type != defaults.end())
            part.contentType = type->second;
    }
    for (const auto& [name, type] : types.value().overrides) {
        const auto key = partKey(std::string_view(name).substr(name.starts_with('/') ? 1 : 0));
        const auto part = key ? parts_.find(*key) : parts_.end();
        if (part != parts_.end() && !type.empty())
            part->second.contentType = type;
    }
    areTypesValid_ = true;
    return {};
}

Result<void> OpcPackage::checkParts(const Limits& limits, const CancelToken& cancel) {
    std::uint64_t left = limits.unpacked - types_.size; // which is its real size by now
    for (auto& [key, part] : parts_) {
        const bool isXml = holdsXml(key, part.contentType);
        const std::uint64_t most = isXml ? limits.xmlPart : limits.mediaPart;
        std::uint64_t unpacked = 0;
        const auto checked = checkEntry(part.entry, std::min(most, left), unpacked, cancel);
        if (cancel.stop_requested())
            return cancelledError();
        if (!checked && checked.error().code == ErrorCode::LimitExceeded)
            return withContext(left < most ? tooLarge("all parts of the file unpacked", limits.unpacked)
                                           : tooLarge(isXml ? "an XML part" : "a media part", most),
                               part.entry.name);
        part.isDamaged = !checked.ok();
        left -= unpacked;
    }
    return {};
}

Result<void> OpcPackage::readAllRelationships(const Limits& limits, const CancelToken& cancel) {
    std::size_t count = 0;
    const auto readOf = [&](const std::string& sourceKey, Part& list) -> Result<void> {
        const auto document = xmlOf(list, limits, cancel);
        if (!document)
            return document.error();
        auto relationships = relationshipsOf(document.value());
        if (!relationships)
            return withContext(relationships.error(), list.entry.name);
        count += relationships.value().size();
        if (count > limits.relationships)
            return tooMany("relationships of the file", limits.relationships);
        relationships_[sourceKey] = std::move(relationships).value();
        return {};
    };

    const auto ofPackage = parts_.find(relationshipsNameOf(""));
    if (ofPackage == parts_.end())
        return noWordDocument();
    if (const auto done = readOf("", ofPackage->second); !done)
        return done;
    if (const auto kind = checkKind(); !kind)
        return kind;
    const Part* const main = mainPart();
    if (main == nullptr || main->isDamaged)
        return damagedFile(main == nullptr ? "" : main->entry.name);

    for (const auto& [sourceKey, source] : parts_) {
        const auto list = parts_.find(relationshipsNameOf(sourceKey));
        if (list == parts_.end())
            continue;
        auto done = readOf(sourceKey, list->second);
        if (cancel.stop_requested())
            return cancelledError();
        if (done)
            continue;
        if (&source == main || done.error().code == ErrorCode::LimitExceeded)
            return done;
        list->second.isDamaged = true;
    }
    return {};
}

Result<void> OpcPackage::checkKind() const {
    const auto relationships = this->relationships("");
    if (std::ranges::any_of(relationships, [](const auto& r) { return r.type.starts_with(strictPrefix); }))
        return refused("the document is in the format Strict Open XML; save it in Word as an ordinary Word "
                       "document (.docx) first");
    if (std::ranges::any_of(parts_, [](const auto& part) {
            const std::string type = lowerCase(part.second.contentType);
            return type == macroProject || type.ends_with(".macroenabled.main+xml") ||
                   type.ends_with(".macroenabledtemplate.main+xml");
        }))
        return refused("the document can contain macros (.docm), and Editions does not open such files");
    if (std::ranges::none_of(relationships, [](const auto& r) { return r.type == officeDocument; }))
        return noWordDocument();
    if (const Part* const main = mainPart()) {
        const std::string type = lowerCase(main->contentType);
        if (type != std::string(mainTypePrefix) + "document.main+xml" &&
            type != std::string(mainTypePrefix) + "template.main+xml")
            return noWordDocument();
    }
    return {};
}

const Part* OpcPackage::find(std::string_view name) const {
    const auto key = partKey(name);
    const auto part = key ? parts_.find(*key) : parts_.end();
    return part == parts_.end() ? nullptr : &part->second;
}

const Part* OpcPackage::mainPart() const {
    for (const Relationship& relationship : relationships("")) {
        if (relationship.type != officeDocument || relationship.external)
            continue;
        const auto name = resolveTarget("", relationship.target);
        return name ? find(*name) : nullptr;
    }
    return nullptr;
}

std::span<const Relationship> OpcPackage::relationships(std::string_view source) const {
    const auto key = source.empty() ? std::string() : partKey(source).value_or(".."); // which no part has
    const auto list = relationships_.find(key);
    if (list == relationships_.end())
        return {};
    return list->second;
}

Result<std::vector<std::byte>> OpcPackage::bytesOf(const Part& part, const CancelToken& cancel) {
    if (part.isDamaged)
        return damagedFile(part.entry.name);
    auto bytes = unpack(part.entry, part.entry.size, cancel);
    if (!bytes)
        return withContext(bytes.error(), part.entry.name);
    return bytes;
}

Result<XmlDocument> OpcPackage::xmlOf(const Part& part, const Limits& limits, const CancelToken& cancel) {
    const auto bytes = bytesOf(part, cancel);
    if (!bytes)
        return bytes.error();
    auto document = XmlDocument::parse(bytes.value(), limits, cancel);
    if (!document)
        return withContext(document.error(), part.entry.name);
    return document;
}

std::string_view OpcPackage::defaultType(std::string_view key) const {
    const auto found = std::ranges::find(defaultTypes_, extensionOf(key),
                                         [](const auto& d) { return std::string_view(d.first); });
    return found == defaultTypes_.end() ? std::string_view{} : std::string_view(found->second);
}

Result<void> OpcPackage::setPart(std::string_view name, std::string contentType, std::vector<std::byte> bytes,
                                 const CancelToken& cancel) {
    const auto key = partKey(name);
    if (!key || *key == typesKey || isRelationshipsKey(*key))
        return refused("a part cannot have this name", std::string(name));
    return store(*key, name, std::move(contentType), std::move(bytes), cancel);
}

Result<void> OpcPackage::store(const std::string& key, std::string_view name, std::string contentType,
                               std::vector<std::byte> bytes, const CancelToken& cancel) {
    auto entry = pack(std::string(name), std::move(bytes), cancel);
    if (!entry)
        return entry.error();
    Part& part = parts_[key];
    areTypesValid_ = areTypesValid_ && !part.entry.name.empty() && part.contentType == contentType;
    part = {std::move(entry).value(), std::move(contentType), false};
    return {};
}

Result<void> OpcPackage::removePart(std::string_view name) {
    const auto key = partKey(name);
    if (key && isRelationshipsKey(*key))
        return refused("relationships are removed from their part", std::string(name));
    if (!key || parts_.erase(*key) == 0)
        return {};
    parts_.erase(relationshipsNameOf(*key));
    relationships_.erase(*key);
    areTypesValid_ = false;
    return {};
}

Result<void> OpcPackage::setRelationships(std::string_view source, std::vector<Relationship> relationships) {
    const auto key = source.empty() ? std::string() : partKey(source).value_or(".."); // which no part has
    const auto part = parts_.find(key);
    if (!source.empty() && part == parts_.end())
        return refused("there is no such part", std::string(source));
    const std::string name =
        relationshipsNameOf(source.empty() ? std::string_view{} : part->second.entry.name);
    if (relationships.empty()) {
        if (parts_.erase(relationshipsNameOf(key)) != 0)
            areTypesValid_ = false;
        relationships_.erase(key);
        return {};
    }
    if (const auto set = store(relationshipsNameOf(key), name, std::string(relationshipsType),
                               relationshipsXml(relationships), {});
        !set)
        return set;
    relationships_[key] = std::move(relationships);
    return {};
}

Result<void> OpcPackage::checkSize(const Limits& limits) const {
    if (parts_.size() + 1 > limits.zipEntries) // with the content types
        return tooMany("parts of the file", limits.zipEntries);
    std::size_t count = 0;
    for (const auto& [source, list] : relationships_)
        count += list.size();
    if (count > limits.relationships)
        return tooMany("relationships of the file", limits.relationships);
    std::uint64_t unpacked = 0;
    for (const auto& [key, part] : parts_) {
        if (part.isDamaged)
            continue; // its size is only what the file claims
        const bool isXml = holdsXml(key, part.contentType);
        const std::uint64_t most = isXml ? limits.xmlPart : limits.mediaPart;
        if (part.entry.size > most)
            return withContext(tooLarge(isXml ? "an XML part" : "a media part", most), part.entry.name);
        unpacked += part.entry.size;
    }
    if (unpacked > limits.unpacked)
        return tooLarge("all parts of the file unpacked", limits.unpacked);
    return {};
}

Result<void> OpcPackage::write(ByteSink& sink, const CancelToken& cancel) const {
    std::vector<ZipEntry> entries;
    entries.reserve(parts_.size() + 1);
    if (areTypesValid_) {
        entries.push_back(types_);
    } else {
        ContentTypes types;
        types.defaults = defaultTypes_;
        for (const auto& [key, part] : parts_)
            if (!part.contentType.empty() && part.contentType != defaultType(key))
                types.overrides.emplace_back(part.entry.name, part.contentType);
        auto entry = pack(std::string(typesName), contentTypesXml(types), cancel);
        if (!entry)
            return entry.error();
        entries.push_back(std::move(entry).value());
    }
    for (const auto& [key, part] : parts_)
        entries.push_back(part.entry);
    return writeZip(entries, sink, cancel);
}

} // namespace de
