#include "io/docx/written_content.h"

#include "core/model/walk.h"
#include "io/docx/kept_places.h"
#include "io/docx/unknown_content.h"
#include "io/docx/word_names.h"

#include <algorithm>
#include <array>
#include <unordered_map>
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

// Not in the function: MSVC gives a lambda there another copy, whose iterators are other ones.
constexpr std::array<std::string_view, 3> mentionNames{"footnoteReference", "endnoteReference",
                                                       "commentReference"};

void addMentions(const OpaqueXml& kept, const CancelToken& cancel, std::set<std::string>& mentions) {
    // Most have none, and are not parsed for it.
    if (std::ranges::none_of(mentionNames,
                             [&](auto name) { return kept.xml.find(name) != std::string::npos; }))
        return;
    const auto xml = XmlDocument::parseFragment(kept.xml, kept.namespaces, Limits(), cancel);
    if (!xml)
        return;
    forEachElement(xml.value().root(), [&](const XmlElement& each) {
        if (each.namespaceUri() == wordUri &&
            std::ranges::find(mentionNames, each.localName()) != mentionNames.end())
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

    std::unordered_map<BlockId, std::vector<CommentId>> ranges;
    for (std::size_t i = 0; i < document.anchors->size(); ++i)
        if (document.anchors->anchors()[i].kind == AnchorKind::CommentRange)
            ranges[document.anchors->anchors()[i].start.block].push_back(
                document.anchors->payload(i)->comment);
    std::unordered_map<CommentId, std::vector<const Comment*>> replies; // with the first one, by its ID
    std::unordered_map<std::string, std::vector<CommentId>> byMention;
    for (const Comment& comment : document.comments->all()) {
        const CommentId root = comment.parent.value_or(comment.id);
        replies[root].push_back(&comment);
        byMention["commentReference " + comment.docxId].push_back(root);
    }

    // A comment can be on the text of another one, so each that is found is looked through, too.
    std::unordered_set<CommentId> threads;
    std::vector<StoryId> waiting(result.stories.begin(), result.stories.end());
    const auto addThread = [&](CommentId root) {
        if (threads.insert(root).second)
            for (const Comment* const each : replies[root])
                waiting.push_back(each->story);
    };
    for (const Comment& comment : document.comments->all())
        if (comment.hadNoPlace)
            addThread(comment.parent.value_or(comment.id));
    while (!waiting.empty()) {
        const Ref<Story> story = document.stories->find(waiting.back());
        waiting.pop_back();
        if (!story)
            continue;
        std::set<std::string> mentions;
        forEachKept(story->blocks, [&](const OpaqueXml& kept) { addMentions(kept, cancel, mentions); });
        for (const std::string& each : mentions)
            if (const auto found = byMention.find(each); found != byMention.end())
                std::ranges::for_each(found->second, addThread);
        result.mentions.merge(mentions);
        if (!ranges.empty())
            walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
                if (const auto found = ranges.find(id); paragraph != nullptr && found != ranges.end())
                    std::ranges::for_each(found->second, addThread);
            });
    }
    for (const Comment& comment : document.comments->all())
        if (threads.contains(comment.parent.value_or(comment.id)))
            result.comments.push_back(&comment);
    return result;
}

} // namespace de
