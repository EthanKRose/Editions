#pragma once

#include "core/edit/editor.h"
#include "core/model/validate.h"
#include "support/notation.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

// Helpers for tests of commands, on top of support/notation.h.
namespace de::test {

using Command = std::function<Transaction(const EditContext&)>;

// Whether every list ends, and every FieldBlock starts, with a paragraph after each single step (SPEC 4.3,
// rule 1).
inline bool obeysRule1(Document document, const std::vector<Step>& steps) {
    for (const Step& step : steps) {
        if (!applyStep(document, step))
            return false;
        for (const Violation& each : validate(document))
            if (each.invariant == 1)
                return false;
    }
    return true;
}

// Runs the command on the document written in `before`, and checks that it gives `after`, by valid steps that
// can be undone and redone exactly. If only the selection differs, there must be no step.
inline void check(std::u16string_view before, const Command& command, std::u16string_view after) {
    const Marked start = parse(before);
    const std::string expected = print(parse(after));
    INFO("before:   " << print(start));
    INFO("expected: " << expected);
    REQUIRE(validate(start.document).empty());
    Editor editor(start.document);
    REQUIRE(editor.setSelection(start.selection).ok());

    const Transaction transaction = command(editor.context());
    CHECK(obeysRule1(start.document, transaction.steps));
    const Result<void> done = editor.run(transaction);
    INFO((done ? std::string() : done.error().message));
    REQUIRE(done.ok());
    CHECK(print(editor.document(), editor.selection()) == expected);

    const Document changed = editor.document();
    if (changed == start.document) {
        CHECK(transaction.steps.empty());
        return;
    }
    CHECK(transaction.selectionAfter.has_value());
    REQUIRE(editor.undo());
    CHECK(editor.document() == start.document);
    CHECK(editor.selection() == start.selection);
    REQUIRE(editor.redo());
    CHECK(editor.document() == changed);
}

} // namespace de::test
