#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace de {

// The name of a part in the one form that all spellings of it share: without regard to case and to
// characters written as %20. Empty if the name is absolute or has `..`, `.`, an empty segment, a backslash,
// a drive letter or a control character, also behind a %, or is not UTF-8. Nothing is ever written to disk
// under these names; a file that has such a one was made to do harm.
std::optional<std::string> partKey(std::string_view name);

// The part that an internal relationship of `source` leads to, as a name without a slash in front. The
// source is empty for the package itself. Empty if the target leads out of the package or to no part, such as
// "#place".
std::optional<std::string> resolveTarget(std::string_view source, std::string_view target);

// Where the relationships of a part are, such as word/_rels/document.xml.rels. For both kinds of names.
std::string relationshipsNameOf(std::string_view source);
// Whether a partKey() is that of such a list.
bool isRelationshipsKey(std::string_view key);

} // namespace de
