#include "io/docx/side_parts.h"
#include "io/docx/story_writer.h"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>

namespace de {

namespace {

// The last paragraph that is directly in the comment, whose ID the other parts name.
BlockId lastDirectParagraph(const BlockList& blocks) {
    for (std::size_t i = blocks.size(); i-- > 0;) {
        const Block block = blocks.at(i);
        if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block))
            return (*paragraph)->id;
        if (const auto* contents = std::get_if<Ref<FieldBlock>>(&block))
            if (const BlockId last = lastDirectParagraph((*contents)->children); last != BlockId{})
                return last;
    }
    return {};
}

bool hasKept(const Comment& comment, std::string_view element) {
    return std::ranges::find(comment.unknown.attributes, element, &UnknownAttribute::element) !=
           comment.unknown.attributes.end();
}

// Whether the time is the one in UTC: see PartWriting::writeInfo().
bool isUtc(const Comment& comment) {
    return !comment.dateText.empty() &&
           std::ranges::none_of(comment.unknown.attributes, [&](const UnknownAttribute& each) {
               return each.element.empty() && each.name.ends_with(":date") && each.value == comment.dateText;
           });
}

class CommentsWriter {
public:
    explicit CommentsWriter(PartWriting& main) : main_(main), document_(main.document) {
        constexpr std::string_view digits = "0123456789ABCDEF";
        const auto all = document_.document.comments->all();
        std::set<std::string> used;
        for (const Comment& comment : all)
            used.insert(comment.docxParagraphId);
        std::set<std::string> given{""};
        std::uint32_t last = 0x5E000000; // below 2^31, as the format asks for
        for (const Comment& comment : all) {
            const bool isInThread = document_.threadOf(comment.parent.value_or(comment.id)).size() > 1;
            const bool isNamed = isInThread || comment.resolved || !comment.docxParagraphId.empty() ||
                                 !comment.docxDurableId.empty() || hasKept(comment, "w15:commentEx");
            if (!isNamed)
                continue;
            std::string id = comment.docxParagraphId;
            while (!given.insert(id).second || (id != comment.docxParagraphId && used.contains(id))) {
                id.clear();
                ++last;
                for (int shift = 28; shift >= 0; shift -= 4)
                    id += digits[(last >> static_cast<unsigned>(shift)) & 15U];
            }
            paragraphs_.emplace(comment.id, std::move(id));
        }
    }

    void write() {
        const auto all = document_.document.comments->all();
        writePart("comments", officeRelationship("comments"), "w:comments", !all.empty(),
                  [&](PartWriting& part) {
                      for (const Comment& comment : all)
                          writeComment(part, comment);
                  });
        const std::string types = "http://schemas.microsoft.com/office/";
        writePart("commentsExtended", types + "2011/relationships/commentsExtended", "w15:commentsEx",
                  !paragraphs_.empty(), [&](PartWriting& part) {
                      for (const Comment& comment : all)
                          writeExtended(part, comment);
                  });
        const bool hasIds =
            std::ranges::any_of(all, [](const Comment& each) { return !each.docxDurableId.empty(); });
        writePart("commentsIds", types + "2016/09/relationships/commentsIds", "w16cid:commentsIds", hasIds,
                  [&](PartWriting& part) {
                      std::set<std::string> known;
                      for (const Comment& comment : all)
                          if (!comment.docxDurableId.empty() && known.insert(comment.docxDurableId).second)
                              writeEntry(part, "w16cid:commentId", comment,
                                         {{"w16cid:paraId", paragraphs_.at(comment.id)},
                                          {"w16cid:durableId", comment.docxDurableId}});
                  });
        const bool hasTimes = std::ranges::any_of(all, [](const Comment& each) {
            return !each.docxDurableId.empty() && (isUtc(each) || hasKept(each, "w16cex:commentExtensible"));
        });
        writePart("commentsExtensible", types + "2018/08/relationships/commentsExtensible",
                  "w16cex:commentsExtensible", hasTimes, [&](PartWriting& part) {
                      std::set<std::string> known;
                      for (const Comment& comment : all) {
                          if (comment.docxDurableId.empty() || !known.insert(comment.docxDurableId).second)
                              continue;
                          if (isUtc(comment))
                              writeEntry(part, "w16cex:commentExtensible", comment,
                                         {{"w16cex:durableId", comment.docxDurableId},
                                          {"w16cex:dateUtc", comment.dateText}});
                          else
                              writeEntry(part, "w16cex:commentExtensible", comment,
                                         {{"w16cex:durableId", comment.docxDurableId}});
                      }
                  });
    }

private:
    using Attributes = std::initializer_list<std::pair<std::string_view, std::string>>;

    template <class Write>
    void writePart(const std::string& kind, const std::string& relationship, std::string_view root,
                   bool hasContent, const Write& write) {
        const DocxWriting::Beside beside = document_.besideMain(relationship, "word/" + kind + ".xml");
        const bool isDamaged = beside.original != nullptr && beside.original->isDamaged;
        if (!hasContent && (beside.original == nullptr || isDamaged))
            return;
        if (isDamaged)
            document_.add(LossSeverity::Lost, LossCode::DamagedPart, beside.name);
        PartWriting part(document_, beside.name);
        document_.writeRoot(part.out, root);
        write(part);
        part.out.end();
        part.finish(wordType(kind));
        main_.relationshipTo(relationship, beside.name, false);
    }

    void writeComment(PartWriting& part, const Comment& comment) {
        part.out.start("w:comment");
        UnknownProps own; // the others belong to the other parts
        std::ranges::copy_if(comment.unknown.attributes, std::back_inserter(own.attributes),
                             [](const UnknownAttribute& each) { return each.element.empty(); });
        part.writeInfo(document_.idOf(comment), comment.author, comment.dateText, own);
        if (!comment.initials.empty())
            part.out.attribute("w:initials", comment.initials);
        if (const Ref<Story> story = document_.document.stories->find(comment.story)) {
            StoryWriter writer(part);
            writer.setOwnMark("w:annotationRef");
            if (const auto id = paragraphs_.find(comment.id); id != paragraphs_.end())
                writer.setParagraphId(lastDirectParagraph(story->blocks), id->second);
            writer.write(story->blocks);
        }
        part.out.end();
    }

    void writeExtended(PartWriting& part, const Comment& comment) {
        const auto id = paragraphs_.find(comment.id);
        if (id == paragraphs_.end())
            return;
        const std::string done = comment.resolved ? "1" : "0";
        const auto parent = comment.parent ? paragraphs_.find(*comment.parent) : paragraphs_.end();
        if (parent != paragraphs_.end())
            writeEntry(
                part, "w15:commentEx", comment,
                {{"w15:paraId", id->second}, {"w15:paraIdParent", parent->second}, {"w15:done", done}});
        else
            writeEntry(part, "w15:commentEx", comment, {{"w15:paraId", id->second}, {"w15:done", done}});
    }

    static void writeEntry(PartWriting& part, std::string_view name, const Comment& comment,
                           Attributes attributes) {
        part.out.start(name);
        for (const auto& [attribute, value] : attributes)
            part.out.attribute(attribute, std::string_view(value));
        for (const UnknownAttribute& each : comment.unknown.attributes)
            if (each.element == name && std::ranges::none_of(attributes, [&](const auto& written) {
                    return written.first.substr(written.first.find(':')) ==
                           std::string_view(each.name).substr(
                               std::min(each.name.find(':'), each.name.size()));
                }))
                writeKeptAttribute(part.out, each.name, each.namespaceUri, each.value);
        part.out.end();
    }

    PartWriting& main_;
    DocxWriting& document_;
    std::unordered_map<CommentId, std::string> paragraphs_; // w14:paraId
};

} // namespace

void writeComments(PartWriting& main) { CommentsWriter(main).write(); }

} // namespace de
