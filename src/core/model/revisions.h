#pragma once

#include "core/model/ids.h"
#include "core/model/opaque.h"
#include "core/model/properties.h"

#include <optional>
#include <string>

namespace de {

// Tracked changes as attributes of the content they describe (SPEC 6.3). Equality is deep.

// Who and when. One user action shares one pointer to it.
struct RevisionInfo {
    std::u16string author;
    std::string dateText;      // as in the file
    UnknownProps unknown = {}; // such as w16du:dateUtc

    friend bool operator==(const RevisionInfo&, const RevisionInfo&) = default;
};

struct ChangeMark {
    Ref<RevisionInfo> info = emptyOf<RevisionInfo>(); // never null
    std::optional<MoveId> move;                       // set: half of a move
};
bool operator==(const ChangeMark&, const ChangeMark&);

// A tracked change of formatting. Neither pointer is null.
template <class P> struct PropsChange {
    Ref<RevisionInfo> info = emptyOf<RevisionInfo>();
    Ref<P> old; // the complete old properties
};
// Defined for the six property structs only.
template <class P> bool operator==(const PropsChange<P>&, const PropsChange<P>&);

struct RevisionMarks {
    std::optional<ChangeMark> inserted;   // or "moved to here"
    std::optional<ChangeMark> deleted;    // or "moved from here"
    Ref<PropsChange<RunProps>> formatted; // null: no tracked change
};
bool operator==(const RevisionMarks&, const RevisionMarks&);

} // namespace de
