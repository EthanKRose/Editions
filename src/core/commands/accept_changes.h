#pragma once

#include "core/model/document.h"

namespace de {

// Internal to src/core/commands: accepts all tracked changes in the content of a slice, in all of its
// stories, as SPEC 6.5 says; anchors move with what is left. Nodes without a tracked change stay shared. The
// body may end with a table. A field of which this deletes a marker keeps the other ones.
void acceptChanges(Document& content);

} // namespace de
