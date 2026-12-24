#pragma once

#include "core/model/nodes.h"
#include "io/docx/docx_reading.h"
#include "io/docx/inline_builder.h"
#include "io/docx/range_markers.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <vector>

namespace de {

// Internal to the .docx importer: the blocks of one story and all that is in them, with the repairs of
// SPEC 8.3. Recursive, but never deeper than DocumentLimits::blockNesting for blocks, and the same again for
// wrappers in a paragraph.
class StoryReader {
public:
    StoryReader(PartReading& part, StoryKind kind) : part_(part), document_(part.document), kind_(kind) {}

    // Of an element such as w:body or w:hdr, without the w:sectPr at the end of a body. Once.
    BlockList read(const XmlElement& story);

private:
    // Where a list of blocks is.
    struct Place {
        std::size_t depth = 0;      // in how many tables and wrappers
        bool maySectionEnd = false; // only in the body and in wrappers there
    };

    // story_reader.cpp
    std::vector<Block> readBlocks(const std::vector<XmlElement>& elements, Place place,
                                  const XmlElement& owner);
    Block readWrapper(const XmlElement& element, Place place);
    Block opaqueBlock(const XmlElement& element);
    Ref<Paragraph> emptyParagraph();
    void checkDepth(std::size_t depth) const; // before something is put at this depth

    // paragraph_reader.cpp
    Ref<Paragraph> readParagraph(const XmlElement& element, Place place);
    ParagraphLook readLook(const XmlElement& element, Place place);
    void readInline(const XmlElement& element, std::size_t depth);
    void readInlineWrapper(const XmlElement& element, std::size_t depth);
    void readRun(const XmlElement& element);
    void readBreak(const XmlElement& element, const Ref<RunProps>& props);
    void addOpaque(const XmlElement& element, const Ref<RunProps>& props);
    Position here() const { return {paragraph_, content_.size()}; }

    PartReading& part_;
    DocxReading& document_;
    StoryKind kind_;
    RangeMarkers markers_;
    BlockId paragraph_; // the one that is read, or was read last
    InlineBuilder content_;
    std::uint32_t lastSize_ = 0; // of the paragraph read last
};

} // namespace de
