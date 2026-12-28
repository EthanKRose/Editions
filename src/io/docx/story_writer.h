#pragma once

#include "core/model/anchors.h"
#include "core/model/document.h"
#include "io/docx/part_writing.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace de {

// Internal to the .docx exporter: the blocks of one story, the other way round than StoryReader. Recursive,
// as deep as blocks are nested. The caller opens and closes the element around them.
class StoryWriter {
public:
    explicit StoryWriter(PartWriting& part) : part_(part), document_(part.document), out_(part.out) {}

    void write(const BlockList& blocks);
    // The mark of a note or comment itself, such as w:footnoteRef, in front of the text. Before write().
    void setOwnMark(std::string_view element, Ref<RunProps> look) {
        ownMark_ = element;
        ownLook_ = std::move(look);
    }
    // The w14:paraId of one paragraph, by which the parts beside the comments know them.
    void setParagraphId(BlockId paragraph, std::string id) { named_ = {paragraph, std::move(id)}; }
    void writeSection(const Ref<SectionProps>& section); // as the last thing in a body

private:
    // story_writer.cpp
    void writeFieldBlock(const FieldBlock& block);

    // table_writer.cpp
    void writeTable(const Table& table);
    void writeRow(const Row& row);
    void writeCell(const Cell& cell);
    void setShells(std::vector<Ref<OpaqueXml>>& open, const std::vector<Ref<OpaqueXml>>& wanted);

    // paragraph_writer.cpp
    void writeParagraph(const Paragraph& paragraph, const Block* next);
    void writeLook(const Paragraph& paragraph); // w:pPr
    struct Content {                            // of a paragraph, or the saved result of a field
        const std::u16string& text;
        const std::vector<Run>& runs;
        const std::vector<InlineObject>& objects;
        BlockId block = {};                        // none for a result
        const Ref<RevisionMarks>* marks = nullptr; // of the field around it, which count for all in it
    };
    void writeContent(const Content& content);
    struct Container { // a link or a control around some content
        std::uint32_t start = 0, end = 0;
        std::size_t order = 0; // of two around the same, the smaller one is outside
        const Link* link = nullptr;
        std::size_t anchor = 0;
    };
    std::vector<Container> containersOf(const Content& content) const;
    void openContainer(const Container& container);
    void closeContainer(const Container& container);
    std::u16string codeOf(const Link& link); // of the field that is written in the place of w:hyperlink
    void writeRangeEnd(const DocxWriting::AnchorEnd& end);
    void writePiece(const Content& content, const Run& run, std::uint32_t from, std::uint32_t to,
                    std::size_t object);
    void writeText(std::u16string_view text);
    void writeSigns(std::u16string_view text, const std::u16string& font); // as w:sym
    void writeObject(const Content& content, const Run& run, const InlineObject& object, std::uint32_t at);
    void writeField(const Content& content, const Run& run, const Field& field, std::uint32_t at);
    void writeCode(const FieldSpec& spec, const Run& run);
    void writeFieldChar(std::string_view type, const Run& run, const FieldSpec* spec = nullptr);
    void openRun(const Run& run);
    void closeRun();

    // change_writer.cpp
    void setMarks(const std::optional<ChangeMark>& inserted, const std::optional<ChangeMark>& deleted);
    void closeMarks();                                                // not the moves
    void setMove(bool isFrom, const std::optional<ChangeMark>& mark); // none closes the one that is open
    std::optional<MoveId> moveOf(const std::optional<ChangeMark>& mark) const;
    void endMoves(const Block* next);
    void writeMarks(const Ref<RevisionMarks>& marks, std::string_view inserted, std::string_view deleted);

    PartWriting& part_;
    DocxWriting& document_;
    XmlWriter& out_;
    std::string ownMark_;
    Ref<RunProps> ownLook_;
    std::pair<BlockId, std::string> named_;
    std::vector<const FieldSpec*> begins_;  // of contents lists, for the next paragraph
    std::unordered_map<BlockId, int> ends_; // of them, by the paragraph that has them behind its text
    std::vector<const Link*> linkFields_;   // those open now that are written as fields
    bool isRunOpen_ = false;
    std::optional<ChangeMark> inserted_, deleted_; // open around the runs
    struct OpenMove {
        MoveId move;
        std::string id;
    };
    std::array<std::optional<OpenMove>, 2> moves_; // to, from
};

// The last paragraph in a list of blocks, which ends with one. None if there are no blocks.
BlockId lastParagraphOf(const BlockList& blocks);

// Adds a picture to the run that is open. In drawing_writer.cpp.
void writePicture(PartWriting& part, const Image& image);

} // namespace de
