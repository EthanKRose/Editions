#include "io/docx/part_writing.h"

#include "io/base/unicode.h"
#include "io/docx/part_name.h"
#include "io/docx/unknown_content.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <ctime>
#include <optional>
#include <span>

namespace de {

namespace {

// Stands for the content in a shell for a moment.
constexpr std::string_view contentMark = "\xEE\x80\x80"
                                         "content"
                                         "\xEE\x80\x81";

std::optional<XmlDocument> parsed(const std::string& xml, const std::vector<NamespaceBinding>& namespaces,
                                  const CancelToken& cancel) {
    auto result = XmlDocument::parseFragment(xml, namespaces, Limits(), cancel);
    return result ? std::optional(std::move(result).value()) : std::nullopt;
}

} // namespace

std::string localTimeOf(const std::string& utc) {
    // 2026-12-21T10:00:00Z
    const auto numberAt = [&](std::size_t at, std::size_t size) {
        int value = -1;
        const char* const first = utc.data() + at;
        const auto result = std::from_chars(first, first + size, value);
        return result.ptr == first + size ? value : -1;
    };
    if (utc.size() != 20 || utc[4] != '-' || utc[7] != '-' || utc[10] != 'T' || utc[19] != 'Z')
        return utc;
    const std::chrono::year_month_day day{std::chrono::year(numberAt(0, 4)),
                                          std::chrono::month(static_cast<unsigned>(numberAt(5, 2))),
                                          std::chrono::day(static_cast<unsigned>(numberAt(8, 2)))};
    const int hours = numberAt(11, 2);
    const int minutes = numberAt(14, 2);
    const int seconds = numberAt(17, 2);
    if (!day.ok() || int(day.year()) < 1970 || hours < 0 || hours > 23 || minutes < 0 || minutes > 59 ||
        seconds < 0 || seconds > 60)
        return utc;
    const auto time = static_cast<std::time_t>((std::chrono::sys_days(day) + std::chrono::hours(hours) +
                                                std::chrono::minutes(minutes) + std::chrono::seconds(seconds))
                                                   .time_since_epoch()
                                                   .count());
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &time) != 0)
        return utc;
#else
    if (localtime_r(&time, &local) == nullptr)
        return utc;
#endif
    std::array<char, 32> text{};
    const std::size_t size = std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%SZ", &local);
    return {text.data(), size};
}

std::string addressInFile(std::string_view address) {
    const auto isLetter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    const bool hasDrive = address.size() >= 3 && isLetter(address[0]) && address[1] == ':' &&
                          (address[2] == '\\' || address[2] == '/');
    const bool isPath = hasDrive || address.starts_with("\\\\");
    std::string result = isPath ? "file:///" : "";
    for (const char c : address) {
        constexpr std::string_view digits = "0123456789ABCDEF";
        const auto code = static_cast<unsigned char>(c);
        if (code <= ' ' || std::string_view("\"<>^`{|}").find(c) != std::string_view::npos ||
            (isPath && c == '%')) // in the name of a file it is itself
            (result += '%').append({digits[code >> 4U], digits[code & 15U]});
        else
            result += c;
    }
    return result;
}

PartWriting::PartWriting(DocxWriting& whole, std::string partName)
    : document(whole), name(std::move(partName)) {
    const auto old = document.package.relationships(name);
    relationships_.assign(old.begin(), old.end());
    for (const Relationship& each : relationships_) {
        ids_.insert(each.id);
        const auto part = each.external ? std::nullopt : resolveTarget(name, each.target);
        idsByTarget_[keyOf(each.type, part ? *part : each.target, each.external)].push_back(each.id);
    }
}

std::string PartWriting::keyOf(std::string_view type, std::string_view target, bool isExternal) {
    std::string key(type);
    key += isExternal ? " to " : " in ";
    return key += isExternal ? std::string(target) : partKey(target).value_or(std::string(target));
}

bool PartWriting::hasRoomForLink(std::string_view address) const {
    constexpr std::size_t others = 1000; // pictures and the like that may still come
    const std::string type = std::string(relationshipUri) + "/hyperlink";
    return document.relationships + others < Limits().relationships ||
           idsByTarget_.contains(keyOf(type, address, true)) ||
           idsByTarget_.contains(keyOf(type, addressInFile(address), true));
}

std::string PartWriting::relationshipTo(std::string_view type, std::string_view target, bool isExternal,
                                        std::string_view preferred) {
    const std::string key = keyOf(type, target, isExternal);
    if (const auto known = idsByTarget_.find(key); known != idsByTarget_.end()) {
        const std::vector<std::string>& ids = known->second;
        const auto same = std::ranges::find(ids, preferred);
        return *used_.insert(same == ids.end() ? ids.front() : *same).first;
    }
    if (isExternal)
        if (const std::string legal = addressInFile(target); legal != target)
            return relationshipTo(type, legal, true, preferred);
    std::string id(preferred);
    while (id.empty() || ids_.contains(id))
        id = "rId" + std::to_string(lastId_++);
    ids_.insert(id);
    used_.insert(id);
    idsByTarget_[key].push_back(id);
    ++document.relationships;
    // A name with a slash in front is right from every part.
    relationships_.push_back(
        {id, std::string(type), (isExternal ? "" : "/") + std::string(target), isExternal});
    return id;
}

void PartWriting::repair(const XmlElement& root, const std::vector<RelationshipRef>& relationships) {
    forEachElement(root, [&](const XmlElement& each) {
        std::vector<std::pair<std::string, std::string>> changed;
        for (const XmlAttribute& attribute : each.attributes()) {
            if (!isRelationshipId(attribute))
                continue;
            const auto known =
                std::ranges::find(relationships, attribute.value, &RelationshipRef::originalId);
            if (known == relationships.end())
                continue;
            std::string id = known->originalId;
            if (!known->type.empty()) {
                const std::string_view target =
                    std::string_view(known->target)
                        .substr(!known->external && known->target.starts_with('/'));
                id = relationshipTo(known->type, target, known->external, known->originalId);
            } else {
                // It led nowhere in the file, and still does.
                while (ids_.contains(id))
                    id += 'x';
            }
            if (id != attribute.value)
                changed.emplace_back(attribute.name, std::move(id));
        }
        for (const auto& [attribute, id] : changed)
            each.setAttribute(attribute, id);
        return true;
    });
}

std::string PartWriting::xmlOf(const OpaqueXml& kept) {
    const bool hasIds =
        kept.xml.find("docPr") != std::string::npos || kept.xml.find("sdtPr") != std::string::npos;
    if (kept.relationships.empty() && !hasIds)
        return kept.xml;
    const auto xml = parsed(kept.xml, kept.namespaces, document.cancel);
    document.checkStop();
    if (!xml)
        return kept.xml;
    repair(xml->root(), kept.relationships);
    document.makeIdsUnique(xml->root());
    return xml->root().xml();
}

void PartWriting::raw(const OpaqueXml& kept) {
    if (kept.xml.starts_with('<'))
        out.raw(xmlOf(kept), kept.namespaces);
    else // the importer never gives that
        document.add(LossSeverity::Lost, LossCode::UnknownElement, kept.xml);
}

// ---- Shells ----

PartWriting::Shell PartWriting::shellOf(const OpaqueXml& kept) {
    Shell result;
    result.kept = &kept;
    const auto xml = parsed(kept.xml, kept.namespaces, document.cancel);
    document.checkStop();
    // What is in it is written with our prefixes, so they must mean the same there.
    const bool isUsable =
        xml && std::ranges::none_of(document.namespaces(), [&](const NamespaceBinding& each) {
            const std::string declaration = "xmlns:" + each.prefix + "=";
            const std::size_t at = kept.xml.find(declaration);
            return std::ranges::any_of(
                       kept.namespaces,
                       [&](const auto& own) { return own.prefix == each.prefix && own.uri != each.uri; }) ||
                   (at != std::string::npos &&
                    !std::string_view(kept.xml).substr(at + declaration.size() + 1).starts_with(each.uri));
        });
    if (!isUsable) {
        document.add(LossSeverity::Lost, LossCode::UnknownElement, kept.xml);
        result.head = "<w:sdt><w:sdtContent>";
        result.tail = "</w:sdtContent></w:sdt>";
        return result;
    }
    const XmlElement root = xml->root();
    repair(root, kept.relationships);
    document.makeIdsUnique(root);
    const XmlElement holder = partsOf(root).holder;
    if (!holder && root.localName() == "sdt") { // without content in the file
        std::string text = root.xml();
        const bool isEmpty = text.ends_with("/>");
        text.erase(isEmpty ? text.size() - 2 : text.rfind('<'));
        result.head = text + (isEmpty ? "><w:sdtContent>" : "<w:sdtContent>");
        result.tail = "</w:sdtContent></" + std::string(root.name()) + ">";
        return result;
    }
    holder.appendText(contentMark);
    const auto split = [&](std::string& head) {
        const std::string text = root.xml();
        const std::size_t at = text.find(contentMark);
        head = text.substr(0, at);
        result.tail = text.substr(at + contentMark.size());
    };
    split(result.head);
    if (const std::vector<XmlElement> bindings = bindingsOf(root); !bindings.empty()) {
        for (const XmlElement& each : bindings) {
            if (each.localName() == "dataBinding" || each.localName() == "checked")
                result.bindings.emplace_back(each.name());
            removeBinding(root, each);
        }
        split(result.freeHead);
    }
    return result;
}

void PartWriting::startShell(const OpaqueXml& shell) {
    Shell opened = shellOf(shell);
    opened.rest = out.openRaw(opened.head, shell.namespaces);
    opened.content = out.written().size();
    shells_.push_back(std::move(opened));
}

void PartWriting::endShell() {
    const Shell shell = std::move(shells_.back());
    shells_.pop_back();
    if (!shell.freeHead.empty()) {
        std::vector<NamespaceBinding> around = document.namespaces();
        for (const NamespaceBinding& each : shell.kept->namespaces)
            if (std::ranges::find(around, each.prefix, &NamespaceBinding::prefix) == around.end())
                around.push_back(each);
        const auto content = parsed("<w:x>" + std::string(out.written().substr(shell.content)) + "</w:x>",
                                    around, document.cancel);
        document.checkStop();
        if (!content || boundTextOf(childrenOf(content->root())) != shell.kept->plainText) {
            for (const std::string& each : shell.bindings)
                document.add(LossSeverity::Lost, LossCode::UnknownElement, each);
            out.replace(shell.rest, shell.content,
                        std::string_view(shell.freeHead).substr(shell.freeHead.find_first_of(" \t\r\n/>")));
        }
    }
    out.closeRaw(shell.tail);
}

// ---- Changes ----

void PartWriting::writeInfo(const std::string& id, const std::u16string& author, const std::string& date,
                            const UnknownProps& unknown) {
    out.attribute("w:id", id);
    out.attribute("w:author", author);
    const UnknownAttribute* old = nullptr;
    for (const UnknownAttribute& each : unknown.attributes)
        if (each.element.empty() && each.namespaceUri == wordUri && each.name.ends_with(":date"))
            old = &each;
    if (!date.empty() || old != nullptr)
        out.attribute("w:date", old != nullptr ? old->value : localTimeOf(date));
    // A time from a file without the one in UTC is the local one, and we do not know of where.
    if (!date.empty() && (old == nullptr || old->value != date))
        out.attribute("w16du:dateUtc", date);
    for (const UnknownAttribute& each : unknown.attributes)
        if (each.element.empty() && &each != old)
            writeKeptAttribute(out, each.name, each.namespaceUri, each.value);
}

std::unordered_set<std::string> PartWriting::idsIn(const XmlElement& root) const {
    std::unordered_set<std::string> result;
    forEachElement(root, [&](const XmlElement& each) {
        for (const XmlAttribute& attribute : each.attributes())
            if (isRelationshipId(attribute))
                result.emplace(attribute.value);
        return true;
    });
    // The picture of a SmartArt drawing, with all its text, is a part that only the data of the drawing
    // names.
    std::unordered_set<const Part*> read; // each once, however often a file refers to it
    for (const Relationship& each : relationships_) {
        if (each.external || !each.type.ends_with("/diagramData") || !result.contains(each.id))
            continue;
        const auto target = resolveTarget(name, each.target);
        const Part* const data = target ? document.package.find(*target) : nullptr;
        if (data == nullptr || data->isDamaged || !read.insert(data).second)
            continue;
        const auto xml = OpcPackage::xmlOf(*data, Limits(), document.cancel);
        document.checkStop();
        if (xml)
            forEachElement(xml.value().root(), [&](const XmlElement& inside) {
                if (inside.localName() == "dataModelExt")
                    result.emplace(inside.attribute("", "relId").value_or(""));
                return true;
            });
    }
    return result;
}

// Those that the part named before and does not any more, and those of the kinds that we write ourselves.
void PartWriting::removeUnnamed(std::string_view written) {
    const std::array<std::string, 4> own{
        std::string(relationshipUri) + "/image", std::string(relationshipUri) + "/hyperlink",
        std::string(relationshipUri) + "/header", std::string(relationshipUri) + "/footer"};
    std::unordered_set<std::string> before;
    if (const Part* const original = document.isNew ? nullptr : document.document.original->find(name);
        original != nullptr && !original->isDamaged) {
        const auto old = OpcPackage::xmlOf(*original, Limits(), document.cancel);
        document.checkStop();
        if (old)
            before = idsIn(old.value().root());
    }
    const auto isUnused = [&](const Relationship& each) {
        return !used_.contains(each.id) &&
               (before.contains(each.id) || std::ranges::find(own, each.type) != own.end());
    };
    if (std::ranges::none_of(relationships_, isUnused))
        return;
    const auto now = XmlDocument::parse(std::as_bytes(std::span(written)), Limits(), document.cancel);
    document.checkStop();
    if (!now)
        return;
    std::unordered_set<std::string> after = idsIn(now.value().root());
    // Also what only looks like an ID: something that we do not know can name a part in its own way.
    forEachElement(now.value().root(), [&](const XmlElement& each) {
        for (const XmlAttribute& attribute : each.attributes())
            after.emplace(attribute.value);
        return true;
    });
    std::erase_if(relationships_,
                  [&](const Relationship& each) { return isUnused(each) && !after.contains(each.id); });
}

void PartWriting::finish(std::string contentType) {
    const std::string xml = out.finish();
    removeUnnamed(xml);
    document.setPart(name, std::move(contentType), xml);
    DocxWriting::check(document.package.setRelationships(name, std::move(relationships_)));
}

} // namespace de
