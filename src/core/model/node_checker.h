#pragma once

#include "core/model/document.h"
#include "core/model/validate.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// The rules of SPEC 4.3 that need one node or one document part, plus the IDs that exist. Internal to
// validate.cpp. Refers to the document, which must outlive it. check() never visits child blocks.
class NodeChecker {
public:
    explicit NodeChecker(const Document& document);

    void check(const Paragraph& paragraph, bool sectionBreakAllowed);
    void check(const Table& table); // includes the grid, so it reads the properties of all rows and cells
    void check(const Row& row);
    void check(const Cell& cell);
    void check(const FieldBlock& block);
    void check(const Wrapper& wrapper);
    void check(const OpaqueBlock& block);
    void check(const Story& story);

    void checkStoryMap();
    void checkStyles();
    void checkNumbering();
    void checkComments();
    void checkSettings();
    void checkFinalSection();
    void checkAnchorTable();
    void checkPayload(const AnchorRecord& record); // the rest of the record needs other nodes

    // Whether the notes exist that the paragraph refers to, also in saved results of fields.
    void checkNotes(const std::vector<InlineObject>& objects, BlockId block);

    void report(int invariant, BlockId block, std::string message);
    std::vector<Violation> takeViolations() { return std::move(violations_); }

private:
    // The object; nullptr, after reporting it, if it is missing.
    template <class T> const T* required(const Ref<T>& pointer, BlockId block, std::string_view what);
    void checkLegal(std::u16string_view text, BlockId block, std::string_view what);

    void checkContent(const std::u16string& text, const std::vector<Run>& runs,
                      const std::vector<InlineObject>& objects, BlockId block);
    void checkObject(const Image& image, BlockId block);
    void checkObject(const Field& field, BlockId block);
    void checkObject(const NoteRef& note, BlockId block);
    void checkObject(const Break& /*always valid*/, BlockId /*block*/) {}
    void checkObject(const OpaqueInline& opaque, BlockId block);

    void checkXml(const Ref<OpaqueXml>& xml, BlockId block);
    void checkShells(const std::vector<Ref<OpaqueXml>>& shells, BlockId block);
    void checkSpec(const FieldSpec& spec, BlockId block);
    void checkRevision(const Ref<RevisionInfo>& info, BlockId block);
    void checkMarks(const Ref<RevisionMarks>& marks, BlockId block);
    // Checks the change, if there is one, and returns the old properties if there are any.
    template <class P> const P* checkChange(const Ref<PropsChange<P>>& propsChange, BlockId block);
    void checkFonts(const RunProps& props, BlockId block);
    void checkRunProps(const Ref<RunProps>& props, BlockId block, std::string_view what);
    void checkNumber(const ParagraphProps& props, BlockId block);
    void checkParagraphProps(const Ref<ParagraphProps>& props, BlockId block);
    void checkSection(const SectionProps& props, BlockId block);
    void checkLevel(const NumberingLevel& level);
    void checkGrid(const Table& table);
    void checkStoryId(StoryId id, StoryKind kind, BlockId block, std::string_view what);

    bool hasComment(CommentId id) const;

    const Document& document_;
    std::unordered_set<NumId> numbers_;
    std::vector<Violation> violations_;
};

} // namespace de
