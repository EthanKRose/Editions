#include "io/docx/docx_writing.h"

#include "core/model/walk.h"
#include "io/base/unicode.h"
#include "io/docx/docx_importer.h"
#include "io/docx/kept_places.h"
#include "io/docx/part_name.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>

namespace de {

namespace {

// What the parts with text use or may get from another part. Those that not every version of Word knows are
// to be ignored by the others.
struct OwnNamespace {
    std::string_view prefix, uri;
    bool isIgnorable = false;
};
constexpr std::array ownNamespaces{
    OwnNamespace{"w", wordUri},
    OwnNamespace{"r", relationshipUri},
    OwnNamespace{"mc", compatibilityNamespace},
    OwnNamespace{"wp", placeUri},
    OwnNamespace{"w14", word2010Uri, true},
    OwnNamespace{"w15", word2012Uri, true},
    OwnNamespace{"w16cid", commentIdsUri, true},
    OwnNamespace{"w16cex", commentsExtensibleUri, true},
    OwnNamespace{"w16du", dateUtcUri, true},
    OwnNamespace{"w16", "http://schemas.microsoft.com/office/word/2018/wordml", true},
    OwnNamespace{"w16se", "http://schemas.microsoft.com/office/word/2015/wordml/symex", true},
    OwnNamespace{"wp14", "http://schemas.microsoft.com/office/word/2010/wordprocessingDrawing", true}};

// The start tag of the root alone, closed, so that not the whole part must be parsed for it. Nothing for a
// part that is not in UTF-8.
std::optional<std::string> rootTagOf(std::string_view xml) {
    std::size_t at = 0;
    for (;; ++at) {
        at = xml.find('<', at);
        if (at == std::string_view::npos || at + 1 == xml.size() || xml[at + 1] == '\0')
            return {};
        if (xml.substr(at).starts_with("<!--"))
            at = std::min(xml.find("-->", at), xml.size());
        else if (xml[at + 1] == '?')
            at = std::min(xml.find("?>", at), xml.size());
        else
            break;
    }
    char quote = 0;
    std::size_t end = at;
    for (; end < xml.size() && (quote != 0 || xml[end] != '>'); ++end)
        if (quote != 0 ? xml[end] == quote : xml[end] == '"' || xml[end] == '\'')
            quote = quote != 0 ? '\0' : xml[end];
    if (end == xml.size())
        return {};
    std::string result(xml.substr(at, end - at));
    if (result.ends_with('/'))
        result.pop_back();
    return result + "/>";
}

// The highest w:id in XML, or 0. Those of content controls, which are other ones, are mostly far above.
std::uint64_t lastIdIn(std::string_view xml) {
    constexpr std::string_view start = ":id=\"";
    constexpr std::uint64_t most = 1U << 30U; // so that enough of the 31 bits are left
    std::uint64_t last = 0;
    for (std::size_t at = xml.find(start); at != std::string_view::npos; at = xml.find(start, at)) {
        at += start.size();
        std::uint64_t id = 0;
        const char* const end = xml.data() + xml.size();
        const auto [stop, problem] = std::from_chars(xml.data() + at, end, id);
        if (problem == std::errc() && stop != end && *stop == '"' && id < most)
            last = std::max(last, id);
    }
    return last;
}

std::optional<XmlDocument> rootOf(const Part& part, const CancelToken& cancel) {
    const auto bytes = OpcPackage::bytesOf(part, cancel);
    if (!bytes)
        return {};
    const auto* const text = reinterpret_cast<const char*>(bytes.value().data()); // NOLINT: bytes as text
    const auto tag = rootTagOf({text, bytes.value().size()});
    auto xml = tag ? XmlDocument::parseFragment(*tag, {}, Limits(), cancel)
                   : XmlDocument::parse(bytes.value(), Limits(), cancel);
    return xml ? std::optional(std::move(xml).value()) : std::nullopt;
}

} // namespace

DocxWriting::DocxWriting(const Document& written, const ExportContext& around, const CancelToken& stop)
    : document(written), context(around), cancel(stop),
      package(written.original ? *written.original : OpcPackage()), isNew(!written.original),
      props(written.original ? themeOf(*written.original, stop) : ThemeFonts(), !written.original, report),
      mainName_(isNew ? "word/document.xml" : package.mainPart()->entry.name),
      lastDrawing_(isNew ? 1 : 1'000'000) {
    checkStop();
    indexNamespaces();
    indexAnchors();
    indexMentions();
    indexMoves();
    indexComments();
    relationships = package.relationships("").size();
    for (const auto& [key, part] : package.parts()) {
        relationships += package.relationships(part.entry.name).size();
        if (!part.isDamaged && part.contentType.starts_with("image/"))
            media_[{part.entry.size, part.entry.crc}].push_back(part.entry.name);
    }
}

void DocxWriting::add(LossSeverity severity, LossCode code, std::string_view detail) {
    report.add(severity, code, toUtf16(detail.substr(0, 4 * LossReport::longestDetail)));
}

void DocxWriting::checkStop() const {
    if (cancel.stop_requested())
        throw ReadingStopped(cancelledError());
}

void DocxWriting::check(const Result<void>& result) {
    if (!result)
        throw ReadingStopped(result.error());
}

// ---- Namespaces ----

void DocxWriting::indexNamespaces() {
    constexpr std::size_t most = 200; // below Limits::xmlNamespaces, so that kept content can have its own
    for (const OwnNamespace& each : ownNamespaces) {
        namespaces_.push_back({std::string(each.prefix), std::string(each.uri)});
        if (each.isIgnorable)
            ignorable_.append(ignorable_.empty() ? "" : " ").append(each.prefix);
    }
    if (isNew)
        return;
    std::set<std::string, std::less<>> ignored;
    const auto addRoot = [&](const Part& part) {
        const auto xml = rootOf(part, cancel);
        if (!xml)
            return;
        const XmlElement root = xml->root();
        for (NamespaceBinding& each : root.declarations())
            if (!each.prefix.empty() && each.prefix != "xml" && namespaces_.size() < most &&
                std::ranges::find(namespaces_, each.prefix, &NamespaceBinding::prefix) == namespaces_.end())
                namespaces_.push_back(std::move(each));
        std::string_view list = root.attribute(compatibilityNamespace, "Ignorable").value_or("");
        while (!list.empty()) {
            const std::size_t end = std::min(list.find_first_of(" \t\r\n"), list.size());
            const std::string_view prefix = list.substr(0, end);
            const auto known = std::ranges::find(namespaces_, prefix, &NamespaceBinding::prefix);
            const auto declared = root.declarations();
            const bool isSame =
                known != namespaces_.end() && std::ranges::find(declared, *known) != declared.end();
            const bool isOwn = std::ranges::any_of(ownNamespaces, [&](const OwnNamespace& each) {
                return each.prefix == prefix && each.isIgnorable;
            });
            if (isSame && !isOwn && ignored.emplace(prefix).second)
                ignorable_.append(" ").append(prefix);
            list.remove_prefix(std::min(end + 1, list.size()));
        }
    };
    addRoot(*package.mainPart());
    for (const Relationship& each : package.relationships(mainName_)) {
        const bool hasText = each.type.ends_with("/header") || each.type.ends_with("/footer") ||
                             each.type.ends_with("/footnotes") || each.type.ends_with("/comments") ||
                             each.type.ends_with("/styles") || each.type.ends_with("/numbering");
        const auto name = hasText && !each.external ? resolveTarget(mainName_, each.target) : std::nullopt;
        const Part* const part = name ? package.find(*name) : nullptr;
        if (part != nullptr && !part->isDamaged)
            addRoot(*part);
    }
}

void DocxWriting::writeRoot(XmlWriter& out, std::string_view name) const {
    out.start(name);
    for (const NamespaceBinding& each : namespaces_)
        out.attribute("xmlns:" + each.prefix, each.uri);
    out.attribute("mc:Ignorable", ignorable_);
}

// ---- Anchors ----

void DocxWriting::indexAnchors() {
    const auto all = document.anchors->anchors();
    std::unordered_set<CommentId> ranges; // the first one of each comment counts
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Anchor& anchor = all[i];
        if (anchor.kind == AnchorKind::InlineWrapper) {
            anchors_[anchor.start.block].controls.push_back(i);
            continue;
        }
        if (anchor.kind == AnchorKind::CommentRange &&
            !ranges.insert(document.anchors->payload(i)->comment).second)
            continue;
        anchors_[anchor.start.block].ends.push_back({anchor.start.offset, true, i});
        anchors_[anchor.end.block].ends.push_back({anchor.end.offset, false, i});
    }
    for (auto& [block, here] : anchors_)
        std::ranges::stable_sort(here.ends, [&](const AnchorEnd& a, const AnchorEnd& b) {
            // The end of a range without length comes right behind its start.
            const auto isFirst = [&](const AnchorEnd& each) {
                return !each.isStart && all[each.anchor].start != all[each.anchor].end;
            };
            return a.offset != b.offset ? a.offset < b.offset : isFirst(a) && !isFirst(b);
        });
}

const DocxWriting::AnchorsHere& DocxWriting::anchorsIn(BlockId block) const {
    static const AnchorsHere none;
    const auto found = anchors_.find(block);
    return found == anchors_.end() ? none : found->second;
}

const std::string& DocxWriting::idOf(std::size_t anchor) {
    std::string& id = anchorIds_[anchor];
    if (id.empty())
        id = newId();
    return id;
}

// ---- Content of which only a part of the document knows ----

void DocxWriting::indexMentions() {
    forEachKept(document, [&](const OpaqueXml& kept) {
        nextId_ = std::max(nextId_, lastIdIn(kept.xml) + 1);
        // Most have none, and are not parsed for it.
        if (kept.xml.find("footnoteReference") == std::string::npos &&
            kept.xml.find("commentReference") == std::string::npos)
            return;
        const auto xml = XmlDocument::parseFragment(kept.xml, kept.namespaces, Limits(), cancel);
        if (!xml)
            return;
        forEachElement(xml.value().root(), [&](const XmlElement& each) {
            if (each.is(wordUri, "footnoteReference") || each.is(wordUri, "commentReference"))
                mentions_.insert(std::string(each.localName()) + " " +
                                 std::string(each.attribute(wordUri, "id").value_or("")));
            return true;
        });
    });
}

bool DocxWriting::isMentioned(std::string_view element, std::string_view id) const {
    return mentions_.contains(std::string(element) + " " + std::string(id));
}

void DocxWriting::indexMoves() {
    std::unordered_set<MoveId> from, to;
    const auto visit = [&](const Ref<RevisionMarks>& marks) {
        if (marks && marks->inserted && marks->inserted->move)
            to.insert(*marks->inserted->move);
        if (marks && marks->deleted && marks->deleted->move)
            from.insert(*marks->deleted->move);
    };
    for (const Ref<Story>& story : *document.stories)
        walk(story->blocks, [&](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph == nullptr)
                return;
            visit(paragraph->mark.marks);
            for (const Run& run : paragraph->runs)
                visit(run.marks);
        });
    std::ranges::copy_if(from, std::inserter(wholeMoves_, wholeMoves_.end()),
                         [&](MoveId each) { return to.contains(each); });
}

bool DocxWriting::isWhole(MoveId move) const { return wholeMoves_.contains(move); }

// ---- Comments and notes ----

namespace {

// Counts on from `last` to an ID that is not used, and uses it.
template <class IsUsed> std::string nextUnused(std::uint64_t& last, const IsUsed& isUsed) {
    std::string id;
    do
        id = std::to_string(last++);
    while (isUsed(id));
    return id;
}

} // namespace

void DocxWriting::indexComments() {
    std::set<std::string> used;
    for (const Comment& comment : document.comments->all()) {
        threads_[comment.parent.value_or(comment.id)].push_back(&comment);
        if (!comment.docxId.empty() && used.insert(comment.docxId).second)
            commentIds_[comment.id] = comment.docxId;
    }
    std::uint64_t last = 0;
    for (const Comment& comment : document.comments->all())
        if (!commentIds_.contains(comment.id))
            commentIds_[comment.id] = nextUnused(last, [&](const std::string& id) {
                return used.contains(id) || isMentioned("commentReference", id);
            });
    for (auto& [root, thread] : threads_)
        std::ranges::stable_partition(thread, [](const Comment* each) { return !each->parent; });
}

std::span<const Comment* const> DocxWriting::threadOf(CommentId root) const {
    const auto found = threads_.find(root);
    return found == threads_.end() ? std::span<const Comment* const>() : found->second;
}

void DocxWriting::useNoteIds(std::span<const std::string> ids) { usedNotes_.insert(ids.begin(), ids.end()); }

const std::string& DocxWriting::idOfNote(StoryId note) {
    if (const auto known = noteIds_.find(note); known != noteIds_.end())
        return known->second;
    if (!areNotesIndexed_) { // those of the file stay
        areNotesIndexed_ = true;
        std::set<std::string> taken;
        for (const Ref<Story>& story : *document.stories)
            if (story->kind == StoryKind::Footnote && !story->docxId.empty() &&
                taken.insert(story->docxId).second)
                keptNoteIds_.emplace(story->id, story->docxId);
        usedNotes_.merge(taken);
    }
    notes_.push_back(note);
    const auto kept = keptNoteIds_.find(note);
    std::string id =
        kept != keptNoteIds_.end() ? kept->second : nextUnused(lastNote_, [&](const std::string& each) {
            return usedNotes_.contains(each) || isMentioned("footnoteReference", each);
        });
    return noteIds_.emplace(note, std::move(id)).first->second;
}

// ---- Parts ----

std::string DocxWriting::newPartName(std::string_view start, std::string_view end) const {
    std::string name;
    for (std::uint64_t number = 1;
         name.empty() || package.find(name) != nullptr || takenParts_.contains(partKey(name).value_or(""));
         ++number)
        name = std::string(start) + std::to_string(number) + std::string(end);
    return name;
}

std::string DocxWriting::partOf(const Story& story) {
    std::string& name = storyParts_[story.id];
    if (!name.empty())
        return name;
    const std::string key = partKey(story.docxId).value_or("");
    if (!key.empty() && package.find(story.docxId) != nullptr && !takenParts_.contains(key))
        name = story.docxId;
    else
        name = newPartName(story.kind == StoryKind::Header ? "word/header" : "word/footer", ".xml");
    takenParts_.insert(partKey(name).value_or(""));
    return name;
}

void DocxWriting::setPart(const std::string& name, std::string contentType, std::string_view bytes) {
    const auto all = std::as_bytes(std::span(bytes));
    check(package.setPart(name, std::move(contentType), std::vector<std::byte>(all.begin(), all.end()),
                          cancel));
}

DocxWriting::Beside DocxWriting::besideMain(std::string_view type, std::string_view newName) const {
    for (const Relationship& each : package.relationships(mainName_)) {
        if (each.type != type || each.external)
            continue;
        const auto name = resolveTarget(mainName_, each.target);
        if (const Part* const part = name ? package.find(*name) : nullptr)
            return {part->entry.name, part};
    }
    std::string name(newName);
    if (package.find(name) != nullptr) // of something else
        name = newPartName(name.substr(0, name.rfind('.')), ".xml");
    return {std::move(name), nullptr};
}

std::string DocxWriting::mediaOf(const Blob& blob, std::string_view preferred) {
    const auto bytes = blob.bytes();
    if (bytes.empty())
        return {};
    std::string& known = knownMedia_[bytes.data()];
    std::vector<std::string>& same = media_[{bytes.size(), crcOf(bytes)}];
    if (std::ranges::find(same, preferred) != same.end())
        return std::string(preferred);
    if (!known.empty())
        return known;
    if (!same.empty())
        return known = same.front();
    const auto startsWith = [&](std::string_view start, std::size_t at = 0) {
        const auto first = std::as_bytes(std::span(start));
        return bytes.size() >= at + first.size() &&
               std::ranges::equal(bytes.subspan(at, first.size()), first);
    };
    struct Kind {
        std::string_view ending, type;
        bool isIt;
    };
    const std::array kinds{Kind{"png", "image/png", startsWith("\x89PNG")},
                           Kind{"jpeg", "image/jpeg", startsWith("\xFF\xD8\xFF")},
                           Kind{"gif", "image/gif", startsWith("GIF8")},
                           Kind{"bmp", "image/bmp", startsWith("BM")},
                           Kind{"webp", "image/webp", startsWith("RIFF") && startsWith("WEBP", 8)},
                           Kind{"tiff", "image/tiff", startsWith("II*") || startsWith("MM")},
                           Kind{"emf", "image/x-emf", startsWith(" EMF", 40)},
                           Kind{"bin", "application/octet-stream", true}};
    const Kind& kind = *std::ranges::find(kinds, true, &Kind::isIt);
    known = newPartName("word/media/image", "." + std::string(kind.ending));
    check(package.setPart(known, std::string(kind.type), {bytes.begin(), bytes.end()}, cancel));
    same.push_back(known);
    return known;
}

std::string DocxWriting::newDrawingId() {
    return nextUnused(lastDrawing_, [&](const std::string& id) { return !drawingIds_.insert(id).second; });
}

bool DocxWriting::makeIdsUnique(const XmlElement& kept) {
    std::map<std::pair<bool, std::string>, std::string> renamed; // of drawings or controls, by the old one
    bool isChanged = false;
    forEachElement(kept, [&](const XmlElement& each) {
        const bool isDrawing = each.is(placeUri, "docPr");
        const XmlElement controlId = each.is(wordUri, "sdtPr") ? each.child(wordUri, "id") : XmlElement();
        if (!isDrawing && !controlId)
            return true;
        const XmlElement& holder = isDrawing ? each : controlId;
        const std::string uri(isDrawing ? std::string_view() : wordUri);
        const std::string name = isDrawing ? "id" : "val";
        const std::string old(holder.attribute(uri, name).value_or(""));
        auto& used = isDrawing ? drawingIds_ : controlIds_;
        const auto [known, isFirst] = renamed.try_emplace({isDrawing, old}, old);
        // Within one object the same ID can stand in a Choice and in its Fallback.
        if (isFirst && !used.insert(old).second)
            known->second =
                nextUnused(lastDrawing_, [&](const std::string& id) { return !used.insert(id).second; });
        if (known->second == old)
            return true;
        for (const XmlAttribute& attribute : holder.attributes())
            if (attribute.localName == name && attribute.namespaceUri == uri) {
                holder.setAttribute(attribute.name, known->second);
                break;
            }
        isChanged = true;
        return true;
    });
    return isChanged;
}

} // namespace de
