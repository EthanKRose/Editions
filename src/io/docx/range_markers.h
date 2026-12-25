#pragma once

#include "core/model/anchors.h"
#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: the ranges of one story whose start and end are elements of their own, such
// as w:bookmarkStart and w:bookmarkEnd, which belong together by their w:id. They become
//
// - a Bookmark, if it has a name and an end,
// - a CommentRange, if there is such a comment and it is no reply. Without one the range is dropped,
// - otherwise an OpaqueRange: `xml` is the start, and the end is in `unknown`. One that lost its partner is a
//   range without length that holds what there is.
class RangeMarkers {
public:
    static bool isMarker(const XmlElement& element);

    void add(const XmlElement& marker, PartReading& part, Position at);
    // For a marker between blocks, rows or cells: it goes to the start of the next paragraph.
    void addBetween(const XmlElement& marker, PartReading& part);
    // A comment is mentioned here. That is its place, if it has no range.
    void addReference(std::size_t comment, Position at);
    void startParagraph(BlockId paragraph);
    // The end of the last paragraph is the place of all that are still waiting for the next one.
    void finish(Position end, DocxReading& document);

private:
    struct Range {
        Anchor anchor;
        AnchorPayload payload;
        bool hasStart = false, hasEnd = false;
        std::optional<std::size_t> comment = {};
        bool isMentioned = false; // by a reference to that comment behind the start, which is the end so far
    };
    struct Waiting {
        std::size_t range = 0;
        bool isEnd = false;
    };

    std::optional<std::size_t> open(const XmlElement& marker, PartReading& part); // what it starts or ends
    void place(std::size_t range, bool isEnd, Position at);
    static void finishComment(const Range& range, std::size_t comment, DocxReading& document);

    std::vector<Range> ranges_;
    std::multimap<std::string, std::size_t> open_; // by kind and w:id, the first one first
    std::vector<Waiting> waiting_;
    std::unordered_map<std::size_t, std::size_t> commentRanges_; // by comment: its last start
    std::unordered_map<std::size_t, Position> references_;       // by comment: the first one
};

} // namespace de
