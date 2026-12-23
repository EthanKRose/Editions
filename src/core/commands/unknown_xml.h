#pragma once

#include "core/model/opaque.h"

#include <functional>
#include <string_view>

namespace de {

// Internal to src/core/commands: what unknown content says about whether it may be copied.

// The name without its prefix.
std::string_view localName(std::string_view name);

// The name of the element that the XML starts with.
std::string_view elementName(std::string_view xml);

// Whether an attribute names a person, such as w:author of a tracked change that we do not know.
bool namesPerson(std::string_view attribute);

// Whether some XML has text between its tags, or an attribute with a name that `isWanted` holds for. XML that
// is more than tags, such as a comment, counts as text.
bool holdsTextOr(std::string_view xml, const std::function<bool(std::string_view)>& isWanted);

// Takes out what belongs to its owner alone, so that a new thing may look like it: relationships, IDs, the
// IDs of editing sessions, text, and names of persons, as in tracked changes that we do not know.
void removeIdentity(UnknownProps& unknown);

} // namespace de
