#pragma once

#include "core/edit/step.h"
#include "core/model/validate.h"
#include "support/build.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

// Helpers for tests of single steps.
namespace de::test {

inline const Paragraph& paragraph(const Document& document, std::uint64_t id) {
    return *paragraphsOf(document).at({id});
}

// Applies a valid step, and checks that the result is valid and that the inverse gives the original back.
inline Applied apply(Document& document, const Step& step) {
    const Document before = document;
    const Result<Applied> applied = applyStep(document, step);
    REQUIRE(applied.ok());
    CHECK(validate(document).empty());
    CHECK(applied.value().anchors.empty());

    Document undone = document;
    const Result<Applied> undo = applyStep(undone, applied.value().inverse);
    REQUIRE(undo.ok());
    CHECK(undone == before);

    Document redone = undone;
    REQUIRE(applyStep(redone, applied.value().step).ok());
    CHECK(redone == document);
    return applied.value();
}

// Whether the step fails and leaves the very same document.
inline bool rejects(const Document& document, const Step& step) {
    Document working = document;
    const Result<Applied> applied = applyStep(working, step);
    return !applied.ok() && !applied.error().message.empty() && working.stories == document.stories &&
           working.anchors == document.anchors && working.styles == document.styles &&
           working.numbering == document.numbering && working.settings == document.settings &&
           working.finalSection == document.finalSection && working.comments == document.comments;
}

// Checks where one position goes, under both gravities.
inline void checkMap(const Applied& applied, Position from, Position before, Position after,
                     bool deleted = false) {
    INFO("block " << from.block.value << ", offset " << from.offset);
    CHECK(applied.mapping.map(from, Gravity::Before) == Mapped{before, deleted});
    CHECK(applied.mapping.map(from, Gravity::After) == Mapped{after, deleted});
}
inline void checkMap(const Applied& applied, Position from, Position to) { checkMap(applied, from, to, to); }

inline void checkIdentity(const Applied& applied, BlockId block, std::uint32_t length) {
    for (std::uint32_t offset = 0; offset <= length; ++offset)
        checkMap(applied, {block, offset}, {block, offset});
}

} // namespace de::test
