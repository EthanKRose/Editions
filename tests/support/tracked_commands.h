#pragma once

#include "core/commands/resolve_revisions.h"
#include "core/commands/slice.h"
#include "support/commands.h"

#include <catch2/catch_test_macros.hpp>

#include <string_view>

// Helpers for tests of what a command does with tracking on, on top of support/commands.h.
namespace de::test {

inline Command paste(std::u16string_view source) {
    return [source = parse(source)](const EditContext& context) {
        return pasteSlice(context, copySlice(source.document, source.selection)).value();
    };
}

// With tracking on: that it gives `marked`, and that accepting this gives what
// the command does without.
inline void checkTracked(std::u16string_view before, const Command& command, std::u16string_view marked) {
    check(before, command, marked, StoryKind::Body, u"Ann");
    const Marked start = parse(before);
    const auto resultOf = [&](bool isTracking) {
        Editor editor(start.document);
        REQUIRE(editor.setSelection(start.selection).ok());
        editor.setTracking(isTracking);
        editor.setAuthor(u"Ann");
        REQUIRE(editor.run(command(editor.context())).ok());
        const Document edited = editor.document();
        REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Reject)).ok());
        if (isTracking) {
            CHECK(print(editor.document(), {}) == print(start.document, {}));
            REQUIRE(editor.undo());
            REQUIRE(editor.run(resolveRevisions(editor.context(), {}, Resolution::Accept)).ok());
            return print(editor.document(), {});
        }
        return print(edited, {});
    };
    CHECK(resultOf(true) == resultOf(false));
}

} // namespace de::test
