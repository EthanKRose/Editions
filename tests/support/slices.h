#pragma once

#include "core/commands/slice.h"
#include "core/model/validate.h"
#include "support/commands.h"
#include "support/notation.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

// Helpers for tests of copying and pasting, on top of support/commands.h.
namespace de::test {

enum class Origin : std::uint8_t { Same, Other }; // the document that a slice comes from

// What is selected in the document written in `source`.
inline Slice copied(std::u16string_view source) {
    const Marked marked = parse(source);
    REQUIRE(validate(marked.document).empty());
    return copySlice(marked.document, marked.selection);
}

// The slice as if it came from this document.
inline Slice from(const Document& document, Slice slice) {
    slice.content.id = document.id;
    return slice;
}

// Pastes a slice, and checks what is reported as left out.
inline Command paste(Slice slice, Origin origin, DropReport expected = {}) {
    return [slice = std::move(slice), origin, expected = std::move(expected)](const EditContext& context) {
        DropReport dropped;
        const Slice source = origin == Origin::Same ? from(context.document, slice) : slice;
        Result<Transaction> result = pasteSlice(context, source, &dropped);
        INFO((result ? std::string() : result.error().message));
        REQUIRE(result.ok());
        CHECK(dropped == expected);
        CHECK((result.value().steps.empty() || result.value().label == UndoLabel::Paste));
        return std::move(result).value();
    };
}

// Copies the selection in `source` and pastes it at the selection in `target`: once within one document and
// once from another one, with the same result.
inline void checkPaste(std::u16string_view source, std::u16string_view target, std::u16string_view expected,
                       StoryKind kind = StoryKind::Body, const DropReport& dropped = {}) {
    INFO("source:   " << print(parse(source)));
    check(target, paste(copied(source), Origin::Same, dropped), expected, kind);
    check(target, paste(copied(source), Origin::Other, dropped), expected, kind);
}
inline void checkPaste(std::u16string_view source, std::u16string_view target, std::u16string_view expected,
                       const DropReport& dropped) {
    checkPaste(source, target, expected, StoryKind::Body, dropped);
}
// The same for one of the two.
inline void checkPaste(Origin origin, std::u16string_view source, std::u16string_view target,
                       std::u16string_view expected, const DropReport& dropped = {}) {
    INFO("source:   " << print(parse(source)));
    check(target, paste(copied(source), origin, dropped), expected);
}

// The document with one more anchor. The caller sees to it that the ID is free.
inline Document withAnchor(Document document, AnchorKind kind, std::uint64_t id, Position start, Position end,
                           AnchorPayload payload) {
    const Result<Applied> done =
        applyStep(document, SetAnchor{{id}, AnchorRecord{{{id}, kind, start, end}, ref(std::move(payload))}});
    REQUIRE(done.ok());
    return document;
}
inline Document withBookmark(Document document, std::uint64_t id, Position start, Position end,
                             std::u16string name) {
    return withAnchor(std::move(document), AnchorKind::Bookmark, id, start, end,
                      AnchorPayload{std::move(name), {}, {}});
}

} // namespace de::test
