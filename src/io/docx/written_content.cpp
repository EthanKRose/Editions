#include "io/docx/written_content.h"

#include "core/model/walk.h"
#include "io/docx/kept_places.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <array>
#include <unordered_set>

namespace de {

namespace {

void addNotes(const std::vector<InlineObject>& objects, std::set<StoryId>& stories) {
    for (const InlineObject& object : objects) {
        if (const auto* note = std::get_if<Ref<NoteRef>>(&object))
            stories.insert((*note)->story);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            addNotes((*field)->cached.objects, stories);
    }
}

void addHeaders(const SectionProps& section, std::set<StoryId>& stories) {
    for (const auto& each : {section.headerDefault, section.headerFirst, section.headerEven,
                             section.footerDefault, section.footerFirst, section.footerEven})
        if (each)
            stories.insert(*each);
}

void addMentions(const OpaqueXml& kept, const CancelToken& cancel, std::set<std::string>& mentions) {
    constexpr std::array<std::string_view, 3> names{"footnoteReference", "endnoteReference",
                                                    "commentReference"};
    // Most have none, and are not parsed for it.
    if (std::ranges::none_of(names, [&](auto name) { return kept.xml.find(name) != std::string::npos; }))
        return;
    const auto xml = XmlDocument::parseFragment(kept.xml, kept.namespaces, Limits(), cancel);
    if (!xml)
        return;
    forEachElement(xml.value().root(), [&](const XmlElement& each) {
        if (each.namespaceUri() == wordUri && std::ranges::find(names, each.localName()) != names.end())
            mentions.insert(std::string(each.localName()) + " " +
                            std::string(each.attribute(wordUri, "id").value_or("")));
        return true;
    });
}

} // namespace

WrittenContent writtenContentOf(const Document& document, const CancelToken& cancel) {
    WrittenContent result;
    const Ref<Story> body = document.stories->body();
    result.stories.insert(body->id);
    addHeaders(*document.finalSection, result.stories);
    walk(body->blocks, [&](BlockId /*id*/, const Paragraph* paragraph) {
        if (paragraph == nullptr)
            return;
        addNotes(paragraph->objects, result.stories);
        if (paragraph->mark.sectionBreak)
            addHeaders(*paragraph->mark.sectionBreak, result.stories);
    });

    std::unordered_set<BlockId> blocks;
    for (const Ref<Story>& story : *document.stories) {
        if (!result.stories.contains(story->id))
            continue;
        forEachKept(story->blocks,
                    [&](const OpaqueXml& kept) { addMentions(kept, cancel, result.mentions); });
        if (document.comments->all().empty())
            continue;
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            if (paragraph != nullptr)
                blocks.insert(id);
        });
    }
    std::unordered_set<CommentId> threads;
    for (std::size_t i = 0; i < document.anchors->size(); ++i)
        if (document.anchors->anchors()[i].kind == AnchorKind::CommentRange &&
            blocks.contains(document.anchors->anchors()[i].start.block))
            threads.insert(document.anchors->payload(i)->comment);
    for (const Comment& comment : document.comments->all())
        if (comment.hadNoPlace || result.isMentioned("commentReference", comment.docxId))
            threads.insert(comment.parent.value_or(comment.id));
    for (const Comment& comment : document.comments->all())
        if (threads.contains(comment.parent.value_or(comment.id)))
            result.comments.push_back(&comment);
    return result;
}

} // namespace de
