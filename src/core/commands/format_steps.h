#pragma once

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/edit/editor.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "core/style/resolver.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// Internal to src/core/commands: what the formatting commands share.

// Changes each property object once, so that runs that share theirs share the result as well.
class SharedPatch {
public:
    using Change = std::function<RunProps(const RunProps&)>;
    explicit SharedPatch(Change change) : change_(std::move(change)) {}

    // The same object if nothing changes. It keeps none of the old ones alive: the document does.
    const Ref<RunProps>& operator()(const Ref<RunProps>& old);

private:
    Change change_;
    std::unordered_map<const RunProps*, Ref<RunProps>> known_;
};

// Gives equal paragraph properties one object, by which StyleResolver knows them.
// shortcut: looks only at the last few different ones; look them up by a hash if documents turn up whose
// paragraphs alternate between more.
class SharedProps {
public:
    const Ref<ParagraphProps>& operator()(ParagraphProps props);

private:
    std::array<Ref<ParagraphProps>, 16> recent_;
    std::size_t next_ = 0;
};

struct Selected {
    const Paragraph* paragraph = nullptr; // held by the document, as the table is
    const Ref<Table>* table = nullptr;    // the outermost one around it, or null
    TablePlace place;                     // in the innermost one
    std::uint32_t begin = 0;              // the selected text
    std::uint32_t end = 0;
    bool hasEnd = false;  // whether the end of the paragraph is selected
    bool hasMark = false; // whether that end is formatted
    bool isTouched =
        false; // whether the paragraph itself is formatted: not if the selection only reaches its start
};

// As paragraphsIn(), with the tables, or the paragraphs in the selected cells. Recurses with the nesting of
// blocks, which importers and commands cap (SPEC 5.5, 8.6).
class SelectedParagraphs {
public:
    SelectedParagraphs(const Document& document, const Selection& selection, const Range& range);
    const std::vector<Selected>& all() const { return result_; }

private:
    void add(const BlockList& blocks, const Ref<Table>* table, const TablePlace& place);
    void add(const Ref<Paragraph>& paragraph, const Ref<Table>* table, const TablePlace& place);
    void add(const Ref<Table>& node, const Ref<Table>* table, const TablePlace& outer);
    void add(const Ref<Wrapper>& node, const Ref<Table>* table, const TablePlace& place);
    void add(const Ref<FieldBlock>& node, const Ref<Table>* table, const TablePlace& place);
    void add(const Ref<OpaqueBlock>& /*node*/, const Ref<Table>* /*table*/, const TablePlace& /*place*/) {}

    Range range_;
    bool isEndIncluded_;
    bool isEndLeftOut_;
    std::optional<std::unordered_set<BlockId>> inCells_;
    std::vector<Selected> result_;
    bool isPast_ = false;
};

// Adds the steps that format the selected text of a paragraph, and the saved result of each field in it.
void formatText(std::vector<Step>& steps, const Selected& selected, SharedPatch& patched,
                Revisions& revisions);

// The steps for paragraphs in reading order. Those in a table become one step for the outermost table, since
// each step in it copies its row list.
class FormatSteps {
public:
    void add(const Selected& selected, std::vector<Step> steps);
    std::vector<Step> all() &&;

private:
    void finishTable();

    std::vector<Step> steps_;
    const Ref<Table>* table_ = nullptr; // whose paragraphs come now
    std::map<BlockId, Ref<Paragraph>> changed_;
};

// The same selection as before; nothing at all without steps.
Transaction withSelection(const EditContext& context, std::vector<Step> steps, UndoLabel label);

// Calls visit(paragraph, direct properties) for the selected text, or for what is typed next at a caret,
// until it returns false.
template <class Visit>
void eachLook(const EditContext& context, const Range& range, const SelectedParagraphs& selection,
              const Visit& visit) {
    if (range.isEmpty()) {
        const Position from = range.from;
        const Selected& only = selection.all().front();
        visit(only, context.typingProps
                        ? context.typingProps
                        : newRunAt(*only.paragraph, from.offset, from.offset, context.tracking).props);
        return;
    }
    for (const Selected& selected : selection.all()) {
        const Paragraph& paragraph = *selected.paragraph;
        std::uint32_t start = 0;
        for (const Run& run : paragraph.runs) {
            if (start < selected.end && run.end > selected.begin && !visit(selected, run.props))
                return;
            start = run.end;
        }
        if (paragraph.text.empty() && selected.hasEnd && // only its end is selected
            !visit(selected, paragraph.mark.props))
            return;
    }
}
} // namespace de
