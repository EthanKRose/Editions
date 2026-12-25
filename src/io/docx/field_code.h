#pragma once

#include "core/model/inline.h"

#include <optional>
#include <string_view>

namespace de {

// Internal to the .docx importer: what the legal text of a field's instruction says (SPEC 4.6).

// With the kind and the target. The caller sets the rest.
FieldSpec specOf(std::u16string_view instruction);

// The link that a HYPERLINK field is. Nothing for any other field, and for one with a switch that a link has
// no place for.
std::optional<Link> linkOf(std::u16string_view instruction);

// A target such as "#place" is a place in this document.
void enterDocument(Link& link);

} // namespace de
