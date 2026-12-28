#include "io/docx/docx_verifier.h"

#include "io/base/unicode.h"
#include "io/docx/docx_importer.h"
#include "io/docx/field_code.h"
#include "io/docx/opc_package.h"
#include "io/docx/part_name.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"
#include "io/docx/written_content.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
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
            if (each.namespaceUri != relationshipUri)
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

Result<void> checkParts(const OpcPackage& written, const OpcPackage* original, const CancelToken& cancel) {
    std::optional<std::set<std::string>> before;
    for (const auto& [key, part] : written.parts()) {
        const Part* const old = original == nullptr ? nullptr : original->find(part.entry.name);
        const bool isOld = old != nullptr && old->entry.crc == part.entry.crc &&
                           old->entry.size == part.entry.size && old->isDamaged == part.isDamaged;
        if (!isXml(part) || isOld)
            continue;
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
    }
    return {};
}

// ---- The content ----

template <class Visit> void forEachParagraph(const BlockList& blocks, const Visit& visit) {
    for (const Block& block : blocks) {
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block))
            visit(**paragraph);
        else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
            forEachParagraph((*wrapper)->children, visit);
        else if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block))
            forEachParagraph((*contents)->children, visit);
        else if (const auto* table = std::get_if<Ref<Table>>(&block))
            for (const Ref<Row>& row : (*table)->rows)
                for (const Ref<Cell>& cell : row->cells)
                    forEachParagraph(cell->children, visit);
    }
}

// The text and the tables of a story, without what is in fields: a field that goes over paragraphs in one
// document can be in one paragraph in the other. Empty paragraphs do not count for the same reason.
class Summary {
public:
    explicit Summary(const BlockList& blocks) {
        findFields(blocks);
        add(blocks);
    }
    std::u16string text;
    std::vector<StoryId> notes; // that it refers to

private:
    struct Pair {
        std::u16string code;
        bool isStarted = false, isWhole = false;
    };

    void findFields(const BlockList& blocks) {
        forEachParagraph(blocks, [this](const Paragraph& paragraph) {
            for (const InlineObject& object : paragraph.objects) {
                const auto* const marker = std::get_if<Ref<OpaqueInline>>(&object);
                if (marker == nullptr || (*marker)->role == MarkerRole::None)
                    continue;
                Pair& pair = pairs_[(*marker)->pair];
                pair.isStarted = pair.isStarted || (*marker)->role == MarkerRole::FieldBegin;
                pair.isWhole = pair.isStarted && (*marker)->role == MarkerRole::FieldEnd;
                if ((*marker)->role < MarkerRole::FieldSeparate)
                    pair.code += codeIn(*(*marker)->xml);
            }
        });
    }

    static std::u16string codeIn(const OpaqueXml& marker) {
        std::string code;
        if (const auto xml = XmlDocument::parseFragment(marker.xml, marker.namespaces, Limits(), {}))
            forEachElement(xml.value().root(), [&](const XmlElement& each) {
                if (each.is(wordUri, "instrText") || each.is(wordUri, "delInstrText"))
                    code += each.text();
                return true;
            });
        return legalUtf16(code);
    }

    void add(const BlockList& blocks) {
        for (const Block& block : blocks) {
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block)) {
                add(**paragraph);
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                add((*wrapper)->children);
            } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                for (const Ref<Row>& row : (*table)->rows) {
                    addSign(u'\u0001');
                    for (const Ref<Cell>& cell : row->cells) {
                        addSign(u'\u0002');
                        add(cell->children);
                    }
                }
            } else if (std::holds_alternative<Ref<OpaqueBlock>>(block)) {
                addSign(u'\u0003');
            }
        }
    }

    void addSign(char16_t sign) { // of something else than text, none of which is legal text
        if (open_.empty())
            text += sign;
    }

    void add(const Paragraph& paragraph) {
        const std::size_t before = text.size();
        std::size_t object = 0;
        for (const char16_t unit : paragraph.text) {
            if (unit != objectCharacter) {
                addSign(unit);
                continue;
            }
            const InlineObject& held = paragraph.objects[object++];
            if (const auto* note = std::get_if<Ref<NoteRef>>(&held); note != nullptr && open_.empty()) {
                addSign(u'\u0004');
                notes.push_back((*note)->story);
            }
            const auto* const marker = std::get_if<Ref<OpaqueInline>>(&held);
            if (marker == nullptr || (*marker)->role == MarkerRole::None)
                continue;
            // The text of a link stays when the field is read as one.
            const Pair& pair = pairs_.at((*marker)->pair);
            if (!pair.isWhole || linkOf(pair.code))
                continue;
            if ((*marker)->role == MarkerRole::FieldBegin)
                open_.insert((*marker)->pair);
            else if ((*marker)->role == MarkerRole::FieldEnd)
                open_.erase((*marker)->pair);
        }
        if (text.size() != before)
            text += u'\u0005';
    }

    std::map<PairId, Pair> pairs_;
    std::set<PairId> open_;
};

// Of the body and of what is always written with it. The order of the others can be another one.
std::vector<std::u16string> summariesOf(const Document& document, const CancelToken& cancel) {
    std::set<StoryId> others;
    for (const Comment* const comment : writtenContentOf(document, cancel).comments)
        others.insert(comment->story);
    const auto addSection = [&](const SectionProps& section) {
        for (const auto& each : {section.headerDefault, section.headerFirst, section.headerEven,
                                 section.footerDefault, section.footerFirst, section.footerEven})
            if (each)
                others.insert(*each);
    };
    addSection(*document.finalSection);
    const BlockList& body = document.stories->body()->blocks;
    forEachParagraph(body, [&](const Paragraph& paragraph) {
        if (paragraph.mark.sectionBreak)
            addSection(*paragraph.mark.sectionBreak);
    });
    const Summary main(body);
    others.insert(main.notes.begin(), main.notes.end());
    std::vector<std::u16string> all{main.text};
    for (const StoryId id : others)
        if (const Ref<Story> story = document.stories->find(id))
            all.push_back(Summary(story->blocks).text);
    std::ranges::sort(all.begin() + 1, all.end());
    return all;
}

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
        if (summariesOf(document, cancel) != summariesOf(again.value().document, cancel))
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
