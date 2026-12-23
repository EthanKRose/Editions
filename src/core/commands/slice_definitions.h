#pragma once

#include "core/commands/slice.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/style/numbering.h"
#include "core/style/style_index.h"
#include "core/style/stylesheet.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

// Internal to prepare_slice.cpp: translates references to styles and lists from one document to another, and
// collects the definitions that the target needs for them (SPEC 5.5).
// - A style is the target's of the same kind and name, or else it is added with all that it refers to. One
//   without a name goes by its ID. Within one document the same ID is the same style.
// - A list is a new one, or within one document the same one.
// - What the source does not define either is left out of the properties. Within one document it stays, as a
//   style ID may be unknown (4.3, rule 6).
// Refers to both documents, which must outlive it. Copes with any definitions, however broken.
class SliceDefinitions {
public:
    // Counts in `dropped`, which must outlive this as well, what it leaves out.
    SliceDefinitions(const Document& source, const Document& target, IdSource& ids, DropReport& dropped);

    // The properties as the target needs them; the same pointer if nothing changes, equal pointers for equal
    // ones. Null stays null.
    Ref<RunProps> renewed(const Ref<RunProps>& props);
    Ref<ParagraphProps> renewed(const Ref<ParagraphProps>& props);
    Ref<TableProps> renewed(const Ref<TableProps>& props);
    template <class Props> Ref<Props> renewed(const Ref<Props>& props) { // of rows and cells: no references
        return props ? changed(props, [this](Props& copy) { return clean(copy.unknown); }) : props;
    }

    // Takes out what another document must not get: what depends on a part of the source's package, and what
    // may hold text or a name that nobody saw when copying. Returns whether there was any.
    bool clean(UnknownProps& unknown);

    // The steps that add what was asked for, and all that it refers to. Once, at the end.
    std::vector<Step> steps();

private:
    // A changed copy, or the same pointer if `change` returns false.
    template <class Props, class Change> static Ref<Props> changed(const Ref<Props>& props, Change change) {
        Props copy = *props;
        return change(copy) ? std::make_shared<const Props>(std::move(copy)) : props;
    }

    // Puts the target's ID in the place of a source's. Returns whether that changed anything.
    bool renew(std::optional<StyleId>& style, StyleKind kind);
    bool renewList(ParagraphProps& props);
    std::optional<StyleId> styleFor(const StyleId& id, StyleKind kind);
    std::optional<NumId> listFor(NumId id);
    AbstractNumId definitionFor(AbstractNumId id);
    StyleId freeId(const StyleId& wanted);

    void finish(Style& style);
    void finish(NumberingLevel& level);
    void finish(AbstractNumbering& definition);
    void finish(NumberingInstance& list);
    void clear(UnknownProps& unknown); // of a list
    void cutChains(std::vector<Style>& added);

    const Document& source_;
    const Document& target_;
    IdSource& ids_;
    DropReport& dropped_;
    bool isSame_; // both are versions of one document
    StyleIndex sourceStyles_, targetStyles_;
    std::map<std::pair<StyleKind, std::u16string>, const Style*> targetNames_;
    std::unordered_set<StyleId> takenIds_;

    std::unordered_map<Ref<RunProps>, Ref<RunProps>> runs_;
    std::unordered_map<Ref<ParagraphProps>, Ref<ParagraphProps>> paragraphs_;
    std::map<std::pair<StyleKind, StyleId>, std::optional<StyleId>> styles_;
    std::unordered_map<NumId, std::optional<NumId>> lists_;
    std::unordered_map<AbstractNumId, AbstractNumId> definitions_;

    // What is to be added, with its new ID. The references in it are translated by steps(), one after the
    // other, which may add more: so a chain is no recursion, and a cycle ends.
    std::vector<Style> addedStyles_;
    std::vector<AbstractNumbering> addedDefinitions_;
    std::vector<NumberingInstance> addedLists_;
};

} // namespace de
