#pragma once

#include "core/model/revisions.h"
#include "io/docx/docx_reading.h"
#include "io/docx/property_readers.h"
#include "io/docx/xml.h"

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace de {

// Internal to the .docx importer: tracked changes (SPEC 6.3).

// Whether it is w:ins, w:del, w:moveFrom or w:moveTo.
bool isChange(const XmlElement& element);

// Who made the change that the element is, and when. Its w:id says nothing. Changes with the same author and
// time share an object. The element's children are not looked at.
Ref<RevisionInfo> readRevision(const XmlElement& element, PartReading& part);
// The same for an element that should have no children, or one of this name. Others are reported.
Ref<RevisionInfo> readRevisionLeaf(const XmlElement& element, PartReading& part,
                                   std::string_view allowed = {});

// The change of the properties in an element such as w:rPr: its child of this name, such as w:rPrChange,
// which holds the old properties in one that is named like the element. Null if there is none.
template <class P>
Ref<PropsChange<P>> readChange(const XmlElement& owner, std::string_view name, PartReading& part,
                               std::span<const ChildRule<P>> rules) {
    const XmlElement change = owner ? owner.child(wordUri, name) : XmlElement();
    if (!change)
        return nullptr;
    part.document.countInline();
    PropsChange<P> result;
    result.info = readRevisionLeaf(change, part, owner.localName());
    result.old = readProps(change.child(wordUri, owner.localName()), part, rules);
    return std::make_shared<const PropsChange<P>>(std::move(result));
}

// The ranges that name the moves of one story: w:moveFromRangeStart and its like. The two halves of a move
// have the same name, and can be in different stories.
class MoveRanges {
public:
    static bool isMarker(const XmlElement& element);

    void add(const XmlElement& marker, PartReading& part);
    void startParagraph() { closed_ = {}; }
    // The move that content here belongs to. Nothing if it is in no range.
    std::optional<MoveId> current(bool isFrom) const;
    // That of the end of a paragraph whose content was read: its range may have ended before that.
    std::optional<MoveId> atParagraphEnd(bool isFrom) const;

private:
    struct Half {
        std::map<std::size_t, MoveId> open;                // the last one that was opened counts
        std::unordered_map<std::string, std::size_t> byId; // w:id to the key in `open`
        std::size_t last = 0;
    };

    std::array<Half, 2> halves_; // to, from
    std::array<std::optional<MoveId>, 2> closed_;
};

} // namespace de
