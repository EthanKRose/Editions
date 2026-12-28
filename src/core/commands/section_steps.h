#pragma once

#include "core/commands/revisions.h"
#include "core/commands/sections.h"
#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/document.h"
#include "core/model/properties.h"

#include <cstddef>
#include <optional>
#include <utility>

// Internal to src/core/commands: what the commands for sections share.
namespace de {

// The section with the changed properties as the policy says. Which headers there are is no part of a record.
SectionProps recorded(Revisions& revisions, const SectionProps& old, SectionProps now);
// Gives the section these properties.
Step stepFor(const Document& document, const SectionEnd& section, SectionProps now);
// The numbers of the sections, from the first to behind the last. None if the one asked for is not there.
std::pair<std::size_t, std::size_t> touched(const EditContext& context, SectionScope scope,
                                            std::optional<std::size_t> section, std::size_t count);

} // namespace de
