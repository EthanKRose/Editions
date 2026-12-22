#pragma once

#include "core/commands/resolve_revisions.h"
#include "support/commands.h"

#include <string>
#include <utility>

// Accepting and rejecting as commands, for the tests of SPEC 6.5.
namespace de::test {

inline Command accept(RevisionFilter filter = {}) {
    return [filter = std::move(filter)](const EditContext& context) {
        return resolveRevisions(context, filter, Resolution::Accept);
    };
}
inline Command reject(RevisionFilter filter = {}) {
    return [filter = std::move(filter)](const EditContext& context) {
        return resolveRevisions(context, filter, Resolution::Reject);
    };
}

inline RevisionFilter by(std::u16string author) { return {{}, std::move(author), {}}; }
inline RevisionFilter only(RevisionKind kind) { return {{}, {}, kind}; }

// Only what is selected.
inline Command selected(Resolution resolution, RevisionFilter filter = {}) {
    return [resolution, filter = std::move(filter)](const EditContext& context) {
        RevisionFilter ranged = filter;
        ranged.range = TextRange{context.selection.anchor, context.selection.head};
        return resolveRevisions(context, ranged, resolution);
    };
}

} // namespace de::test
