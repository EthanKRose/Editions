#pragma once

#include "core/model/anchors.h"
#include "core/model/comments.h"
#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: the comments of a document. What they say is in one part, and what belongs
// together, is done or has a time in UTC is in three others, which name a comment by the w14:paraId of its
// last paragraph or by its durable ID.
class CommentsReader {
public:
    // Reads all but the text of the comments. Without a part there are none.
    CommentsReader(std::unique_ptr<OpenPart> part, DocxReading& document);
    void readExtended(const XmlElement& root, PartReading& part);   // replies, and whether a thread is done
    void readIds(const XmlElement& root, PartReading& part);        // durable IDs
    void readExtensible(const XmlElement& root, PartReading& part); // times; after the durable IDs
    // A reply belongs to the comment that the thread starts with, however deep the file nests it.
    void joinThreads();

    // The comment that w:commentRangeStart and its like name. Nothing if there is none, which is reported.
    std::optional<std::size_t> find(const XmlElement& mention, DocxReading& document) const;
    // The first range of a comment is its place. The replies have none of their own.
    void place(std::size_t comment, const Anchor& range, DocxReading& document);
    bool isPlaced(std::size_t comment) const { return entries_[comment].isPlaced; }

    CommentTable readStories(); // after all other stories

private:
    static constexpr std::size_t none = static_cast<std::size_t>(-1);
    struct Entry {
        Comment comment;
        XmlElement element;
        std::size_t answered = none; // the comment that this one is a reply to, as the file says
        bool isPlaced = false;
    };
    using Index = std::unordered_map<std::string, std::size_t>;

    Entry* named(const XmlElement& mention, const Index& index, std::string_view uri, std::string_view name);
    std::size_t rootOf(std::size_t comment);

    DocxReading& document_;
    std::unique_ptr<OpenPart> part_;
    std::vector<Entry> entries_;
    Index byId_, byParagraph_, byDurableId_;
};

} // namespace de
