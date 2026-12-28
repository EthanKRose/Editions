#pragma once

#include "core/base/result.h"
#include "core/model/anchors.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/model/revisions.h"
#include "core/style/stylesheet.h"
#include "io/base/cancel_token.h"
#include "io/base/limits.h"
#include "io/base/loss_report.h"
#include "io/docx/opc_package.h"
#include "io/docx/theme_fonts.h"
#include "io/docx/xml.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// Internal to the .docx importer: ends the reading. DocxImporter::read() catches it and returns the error.
struct ReadingStopped : std::exception {
    explicit ReadingStopped(Error why) : error(std::move(why)) {}
    Error error;
};

class NotesReader;
class CommentsReader;

// Internal to the .docx importer: one file while it is read, shared by the readers of its parts.
struct DocxReading {
    const OpcPackage& package;
    const Limits& limits;
    const CancelToken& cancel;

    LossReport report{};
    std::size_t kept = 0;                         // see countKept()
    std::size_t reported = 0;                     // how often something was added to the report
    std::set<std::string, std::less<>> damaged{}; // parts that would have been read; the import is partial

    std::set<std::string, std::less<>> keptNotes{};    // that content refers to which is only kept
    std::set<std::string, std::less<>> keptComments{}; // the same

    std::size_t inlines = 0;
    BlockId lastBlock{}; // IDs count up from 1 in reading order
    AnchorId lastAnchor{};
    StoryId lastStory{};
    std::vector<AnchorRecord> anchors{};
    std::vector<Ref<Story>> stories{};
    std::map<std::pair<std::string, StoryKind>, std::optional<StoryId>> headers{}; // by part; empty: damaged
    std::map<std::string, Blob, std::less<>> media{};                              // by part
    std::size_t gridColumns = 0; // of all tables: a few bytes can ask for a thousand

    std::unordered_map<std::string, Ref<RevisionInfo>> revisions{}; // one for each author and time
    std::unordered_map<std::string, MoveId> moves{};                // by the name of their ranges
    MoveId lastMove{};
    PairId lastPair{};

    // Null while their part is damaged: what refers to them is then kept as it is.
    NotesReader* notes = nullptr;
    CommentsReader* comments = nullptr;

    ThemeFonts theme{};
    std::unordered_map<std::string, StyleKind> styles{};
    bool areStylesKnown = false; // before that, no name of a style is called unknown
    std::unordered_set<NumId> lists{};

    void add(LossSeverity severity, LossCode code, std::string_view detail,
             std::optional<Position> first = {});
    // To be called with the size of what is kept, and before text is copied for something that can stand in
    // the file very often while the text is there once: kept content and all with the name of a namespace, a
    // relationship or a font of the theme. Ends the reading above Limits::keptBytes.
    void countKept(std::size_t bytes);
    // Throws ReadingStopped if the user cancelled. Called for each block.
    void checkStop() const;
    [[noreturn]] void refuse(const std::string& what, std::uint64_t most) const; // above a limit

    BlockId newBlock(); // before the block is made: it counts against the limit
    void countInline(); // before a run, an object in the text or the marks of a change are made
    AnchorId newAnchor() { return {++lastAnchor.value}; }
    StoryId newStory() { return {++lastStory.value}; }

    // The part as XML. Nothing if it is damaged or its root is not one of these elements of `uri`, which is
    // then reported. Above a limit, or cancelled, it throws.
    std::optional<XmlDocument> xmlOf(const Part& part, std::string_view uri,
                                     std::initializer_list<std::string_view> roots);
    void addDamaged(std::string_view part); // that would have been read
    // The other damaged parts, which nobody misses. At the end.
    void addUnreadDamage();
};

// What a w:rPr says: the properties, which are never null, and their tracked change, if there is one.
struct RunLook {
    Ref<RunProps> props = emptyOf<RunProps>();
    Ref<PropsChange<RunProps>> change{};
};

// What a paragraph says about itself. Only the change and the section can be null.
struct ParagraphLook {
    Ref<ParagraphProps> props = emptyOf<ParagraphProps>();
    Ref<PropsChange<ParagraphProps>> change{};
    Ref<RunProps> mark = emptyOf<RunProps>(); // its changes are read with the end of the paragraph
    Ref<SectionProps> section{};
};

// Internal to the .docx importer: one part while it is read.
struct PartReading {
    PartReading(DocxReading& document, const Part& part);

    DocxReading& document;
    std::string name;
    // By ID, which counts in this part only. The first one if there are several.
    std::unordered_map<std::string_view, const Relationship*> relationships;

    // By their XML, so that runs and paragraphs that look the same share an object. Only what was read
    // without a report, which would be missing the second time.
    std::unordered_map<std::string, RunLook> runs;
    std::unordered_map<std::string, ParagraphLook> paragraphs;
    // The look of signs, by that of their run and their font.
    std::map<std::pair<Ref<RunProps>, std::u16string>, Ref<RunProps>> signs;

    const Relationship* find(std::string_view id) const; // null if there is none
    // The part that an internal relationship leads to. Null if there is none.
    const Part* target(const Relationship& relationship) const;
};

// A part beside the main one that stays open while others are read.
struct OpenPart {
    XmlDocument xml;
    PartReading reading;
};

} // namespace de
