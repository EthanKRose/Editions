#include "core/commands/accept_changes.h"

#include "core/commands/change_resolver.h"

namespace de {

void acceptChanges(Document& content) {
    const ChangeScope all(Resolution::Accept);
    IdSource ids;
    content = ChangeResolver(all, ids).resolved(content, false);
}

} // namespace de
