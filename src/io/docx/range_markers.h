#pragma once

#include "core/model/anchors.h"
#include "io/docx/docx_reading.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace de {

// Internal to the .docx importer: the ranges of one story whose start and end are elements of their own, such
// as w:permStart and w:permEnd, which belong together by their w:id. Each becomes an OpaqueRange: `xml` is
// the start, and the end is in `unknown`. One that lost its partner is a range without length that holds what
// there is.
class RangeMarkers {
public:
    static bool isMarker(const XmlElement& element);

    void add(const XmlElement& marker, PartReading& part, Position at);
    // For a marker between blocks, rows or cells: it goes to the start of the next paragraph.
    void addBetween(const XmlElement& marker, PartReading& part);
    void startParagraph(BlockId paragraph);
    // The end of the last paragraph is the place of all that are still waiting for the next one.
    void finish(Position end, DocxReading& document);

private:
    std::size_t open(const XmlElement& marker, PartReading& part); // the range that it starts or ends
    void place(std::size_t range, bool isEnd, Position at);

    struct Waiting {
        std::size_t range = 0;
        bool isEnd = false;
    };

    std::vector<Anchor> ranges_;
    std::vector<AnchorPayload> payloads_;
    std::vector<bool> hasEnd_;
    std::unordered_map<std::string, std::size_t> open_; // by kind and w:id
    std::vector<Waiting> waiting_;
};

} // namespace de
