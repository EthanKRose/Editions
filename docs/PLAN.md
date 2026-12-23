# Editions 1.0 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development to implement this plan task by task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a cross-platform word processor with its own document engine, released as 1.0 on macOS, Windows and Linux.

**Architecture:** An immutable, structurally shared document tree (`de_core`) changes only through reversible transactions. A Qt-free layout engine (`de_layout`) flows blocks through page regions, using a `TextShaper` interface that Qt implements. Formats, platform code and UI are separate CMake targets whose allowed dependencies are checked by the build.

**Tech Stack:** C++20, CMake presets, Ninja, Qt 6 Widgets, utf8proc, pugixml, miniz, md4c, Hunspell, Catch2.

**Spec:** `docs/SPEC.md`. Section numbers below refer to it. Executors read their task here and the sections it names.

**Status:** M0 and M1 are detailed here. Each later milestone gets `docs/plans/M<n>.md` when it begins, so that it reflects the code that exists.

## Global Constraints

- C++20 with warnings as errors for our code: `-Wall -Wextra -Wpedantic -Wconversion -Wshadow` on Clang and GCC, `/W4 /permissive- /utf-8` on MSVC.
- No Qt in `src/core`, `src/layout` or any `src/io` target except `de_io_pdf`. No `QTextDocument`, `QTextEdit` or `QTextCursor` anywhere in `src/`.
- Namespace `de`. Types `UpperCamel`, functions and variables `lowerCamel`, private members `trailing_`, files `snake_case.h/.cpp`. `.clang-format` decides layout: 4 spaces, 110 columns.
- Offsets are UTF-16 code units. Lengths are `Emu` (`int64_t`, 1 pt = 12700).
- Expected failures return `Result<T>`; no exceptions cross a module boundary.
- Every dependency is fetched at a pinned version with a SHA-256, linked `PRIVATE`, and listed in `THIRD_PARTY.md` after its current license is read. Nothing GPL-only.
- Tests are deterministic: fixed seeds, printed on failure. No test is weakened to pass.
- Each public class and function has a short comment on purpose and ownership.
- Commits: author Ethan Rose, small, clear message, no co-author or tool credit.

## Review Focus

Conditions the spec implies that are most likely to bite a person, and the task that pins each.

1. Undo back past a save, then edit again: the document must count as modified (M1 task 7).
2. Pasted or typed control characters and broken surrogates: replaced, never stored (M1 task 1).
3. Deleting a selection that starts in a paragraph and ends inside a table or container: structure stays valid, and nothing outside the selection is lost (M1 tasks 8 and 9).
4. Undoing the deletion of a commented, bookmarked passage: the comment and bookmark return exactly (M1 task 6).
5. Enter in the middle of an emoji family or before a combining mark: positions snap to grapheme boundaries in commands (M1 task 8).

---

## Milestones

Each ends with: every exit criterion run and recorded in `docs/PROGRESS.md`, the `milestone-review` workflow (plus `docx-audit` for M4 to M7), CI passing on three systems, merge to `main`, and a tag.

| # | Scope | Exit criteria | Depends on | Main risk, and the answer |
|---|---|---|---|---|
| **M0** Foundation | Targets, presets, dependency checks, empty window, test harness, format and lint rules, CI | Build and tests pass in CI on macOS, Windows and Linux. A forbidden include and a forbidden link each fail the build, shown by tests. Graphify answers a question about real C++ classes, or the decision not to use it is recorded | Permission to publish the repository | Qt versions differ between systems. CI pins one version and the code states a minimum |
| **M1** Document core | Model, styles, numbering, steps, undo, anchors, revisions, fields, core commands (SPEC 4 to 6) | Property tests: random edit sequences, then undoing all, restore the exact original, anchors included; redoing all restores the final state. `validate` holds after every transaction. Accept and reject laws hold | M0 | The step set proves too small. The generator covers every step from task 8 on, before the UI depends on it |
| **M2** Editing on a page | `QtTextShaper`, breaking, pagination, checkpoints, worker, canvas, caret, selection, IME, clipboard, zoom (SPEC 7.1 to 7.3, 7.8 to 7.10, 10) | A multi-page document can be typed and edited in the real app. Keystroke p95 < 16 ms. Golden layout tests pass. Incremental layout equals full layout on random edits, including an edit before the worker finishes. Shaping checks from the experiment pass on all three systems | M1 | Shaping differs on Windows or Linux. Shaper tests are the first task, HarfBuzz behind the same interface is the fallback |
| **M3** Everyday formatting | Toolbar, dialogs, styles, lists, find and replace, inline images, simple tables, headers, footers, page numbers, page setup | Every basic feature works by mouse and by keyboard, with undo, shown by UI tests over the action table | M2 | Table layout across pages. Row splitting and its progress rule are tested with generated bad cases |
| **M4** Files, 0.1 | `.docx` read and write for the whole model, PDF, Markdown, RTF, text, printing, atomic save, verification, autosave, recovery, installers (SPEC 8) | All M3 features survive a `.docx` round trip. Killing the app mid-edit loses under a minute of work. Fuzzing (1 h per target) finds no crash. Installers build on three systems | M3 | The largest milestone, and data loss. Preservation and safe saving come before breadth; real Word checks go to Ethan |
| **M5** Advanced layout | Merged cells, wrapped images, columns, sections, footnotes (SPEC 7.4 to 7.7) | Golden tests cover combinations, including a footnote inside a column next to a wrapped image. Generated bad cases terminate. Round trips pass | M4 | Rules that end alone may not end together. Hard limits plus termination tests. Also decide note order after a continuous section break: the current rule prints the later section's notes above the earlier ones (SPEC 7.5) |
| **M6** Review tools | Tracked changes, comments with replies, spell check | Accept and reject work across paragraph and table boundaries, with undo. Round trips keep authors and dates | M5 | Layered changes by several authors. The laws are extended to documents that already hold revisions |
| **M7** References | Contents, navigation pane, bookmarks, captions, cross-references, hyperlinks | Contents page numbers are right after edits that move pages. Round trips pass | M6 | Page numbers that never settle. The pass limit in SPEC 7.8 and tests at page boundaries |
| **M8** Hardening, 1.0 | Performance, accessibility, dark mode, packaging, documentation | All performance targets met. No known data-loss bug. Installers for three systems. README complete | M7 | Unsigned installers cause warnings. Signing needs Ethan's certificates, so the README explains the steps |

Order inside M4: safe ZIP and XML layer, `.docx` reader, writer, round trip, safe save, recovery, then PDF, text, Markdown, RTF, printing, installers.

---

## File structure for M0 and M1

```
CMakeLists.txt  CMakePresets.json  .clang-format  .clang-tidy  LICENSE  README.md  THIRD_PARTY.md
cmake/          AddLibrary.cmake  CheckIncludes.cmake  Dependencies.cmake  Warnings.cmake
src/core/base/  result.h  units.h
src/core/text/  legal_text.{h,cpp}  graphemes.{h,cpp}
src/core/model/ properties.h  nodes.h  block_list.{h,cpp}  document.{h,cpp}  equality.cpp  validate.{h,cpp}
src/core/style/ stylesheet.{h,cpp}  resolver.{h,cpp}  numbering.{h,cpp}  defaults.{h,cpp}
src/core/edit/  mapping.{h,cpp}  step.h  apply_text.cpp  apply_blocks.cpp  anchors.{h,cpp}  editor.{h,cpp}
src/core/commands/ text.{h,cpp}  format.{h,cpp}  tables.{h,cpp}  slice.{h,cpp}  revisions.{h,cpp}  fields.{h,cpp}  comments.{h,cpp}
src/core/derived/  list_labels, outline, field_values  (.h and .cpp each)
src/{layout,io,platform}/   one placeholder-free target each, created by the milestone that first needs it
src/app/        main_window.{h,cpp}  main.cpp
tests/unit/core/  tests/property/  tests/ui/  tests/build_rules/
```

`src/layout`, `src/io` and `src/platform` get their targets when they get their first real file. The rules for them exist in `cmake/` from M0.

---

## M0: Foundation

### Task M0.1: Build skeleton and test harness

**Owner:** release-engineer. **Spec:** 9.

**Files:** create `CMakeLists.txt`, `CMakePresets.json`, `cmake/{Dependencies,Warnings}.cmake`, `.clang-format`, `.clang-tidy`, `LICENSE` (MIT, Ethan Rose), `THIRD_PARTY.md`, `src/core/base/units.h`, `tests/unit/core/units_test.cpp`.

**Produces:** presets `debug`, `release`, `asan` (address and undefined behaviour) for configure, build and test. `using Emu = std::int64_t;` with `constexpr Emu fromPoints(double)`, `fromTwips(std::int64_t)`, `constexpr double toPoints(Emu)`.

- [ ] Write `units_test.cpp`:

```cpp
TEST_CASE("docx lengths convert exactly") {
    CHECK(de::fromPoints(1) == 12700);
    CHECK(de::fromTwips(1) == 635);
    CHECK(de::fromTwips(-1440) == -914400);          // one inch, negative indent
    CHECK(de::toPoints(de::fromPoints(10.5)) == 10.5);
}
```

- [ ] Add Catch2 through `FetchContent` with a pinned version and SHA-256. Run `cmake --preset debug && cmake --build --preset debug`. Expected: fails, `units.h` missing.
- [ ] Implement `units.h`. Run `ctest --preset debug`. Expected: 1 test passes. Repeat with `asan`.
- [ ] Add targets `format-check` (`clang-format --dry-run --Werror`) and `tidy`. The tools are found on `PATH` or in `/opt/homebrew/opt/llvm/bin`. Both pass.
- [ ] Record Catch2 (BSL-1.0, tests only) in `THIRD_PARTY.md`. Commit: `Add the build skeleton and test harness`.

### Task M0.2: Dependency rules that fail the build

**Owner:** release-engineer. **Spec:** 9.

**Files:** create `cmake/AddLibrary.cmake`, `cmake/CheckIncludes.cmake`, `tests/build_rules/{CMakeLists.txt,run.cmake}` and three small projects under `tests/build_rules/cases/`.

**Produces:** `de_add_library(<name> DIR <dir> ALLOWED <targets...> [QT_ALLOWED])`. It creates the target, checks the real link libraries at the end of configuration, and adds an include scan that the target depends on.

- [ ] Write CTest cases that build each small project and compare the result:

| Case | Content | Expected |
|---|---|---|
| `allowed` | core target, standard headers only | builds |
| `forbidden_include` | core file with `#include <QString>` | build fails, output contains `src/core` rule and the file name and line |
| `forbidden_link` | layout target linking `Qt6::Gui` | configure fails, output names the target and `Qt6::Gui` |
| `forbidden_class` | app file with `#include <QTextDocument>` | build fails, output contains `QTextDocument` |

- [ ] Run `ctest --preset debug -R build_rules`. Expected: 4 failures. Implement both scripts. Expected: 4 pass.
- [ ] Convert `de_core` to `de_add_library`. All tests pass. Commit: `Fail the build on forbidden dependencies`.

### Task M0.3: Empty application window

**Owner:** ui-engineer. **Spec:** 10.

**Files:** create `src/app/{main_window.h,main_window.cpp,main.cpp}`, `tests/ui/main_window_test.cpp`.

**Produces:** target `de_app`, executable `editions`, `class MainWindow : public QMainWindow` with a File menu holding only Quit.

- [ ] Write the test, run offscreen with Qt Test: the window becomes visible, its title contains `Editions`, the Quit action has the platform's quit shortcut, and triggering it closes the window.
- [ ] Run `ctest --preset debug -R ui`. Expected: fails to compile. Implement. Expected: passes.
- [ ] Launch the real app, take a screenshot, and look at it. Commit: `Add the application window`.

### Task M0.4: CI on three systems

**Owner:** release-engineer. **Needs:** permission to create and push the repository.

**Files:** create `.github/workflows/ci.yml`, `README.md` (what it is, status, build steps for each system).

**Produces:** jobs `macos`, `windows`, `linux`, `linux-sanitizers`, `format`. Runners are named by version, not `latest`. Actions are pinned by commit hash. One Qt version is pinned for all systems, and `find_package(Qt6 6.8 REQUIRED)` states the minimum.

- [ ] Write the workflow with read-only `permissions: contents: read`. Each job runs configure, build and `ctest --output-on-failure`; UI tests set `QT_QPA_PLATFORM=offscreen`.
- [ ] Push the branch and run `gh run watch --exit-status`. Expected: five jobs pass.
- [ ] Prove that CI can fail: on a throwaway branch add a forbidden include, see the jobs fail, then remove the branch. Commit: `Build and test on macOS, Windows and Linux`.

### Task M0.5: Close M0

**Owner:** orchestrator.

- [ ] Run `graphify update .`, then `graphify query "Which classes does the main window use?"` and `graphify explain "MainWindow"`. Record in `docs/DECISIONS.md` whether C++ classes and calls appear.
- [ ] Replace the build section of `CLAUDE.md` with the verified commands.
- [ ] Write and run `.claude/workflows/milestone-review.js`, fix confirmed problems, record the exit criteria, merge, tag `m0`.

---

## M1: Document core

All tasks: **owner** core-engineer unless stated. All code is in `src/core`, tests in `tests/unit/core` or `tests/property`. Type and function names come from the sketches in SPEC 4 to 6, which are binding.

### Task M1.1: Results, legal text and graphemes

**Spec:** 4.1, 11. **Files:** `base/result.h`, `text/legal_text.{h,cpp}`, `text/graphemes.{h,cpp}`, tests.

**Produces:** `Result<T>` with `Error{code, message, context}`; `std::u16string legalText(std::u16string_view)`; `nextGrapheme`, `prevGrapheme`, `wordAt` as in 4.1.

- [ ] Tests:

```cpp
CHECK(legalText(u"a\u000Bb\u000Cc") == u"a\uFFFDb\uFFFDc");         // control characters
CHECK(legalText(u"tab\tline\n") == u"tab\tline\n");
CHECK(legalText(std::u16string{u'x', char16_t(0xD83D)}) == u"x\uFFFD"); // lone surrogate
CHECK(legalText(u"\uFFFC\uFFFE") == u"\uFFFD\uFFFD");
const std::u16string family = u"\U0001F469\u200D\U0001F469\u200D\U0001F467";   // 8 units
CHECK(nextGrapheme(family, 0) == 8);
CHECK(prevGrapheme(u"e\u0301", 2) == 0);
CHECK(nextGrapheme(u"\r\n", 0) == 2);
```

- [ ] Add a test over every line of Unicode's `GraphemeBreakTest.txt`, at the version utf8proc implements, forwards and backwards.
- [ ] Fetch utf8proc, include it only in `graphemes.cpp`, record its license. Tests pass in `debug` and `asan`. Commit: `Add legal text and grapheme boundaries`.

### Task M1.2: Nodes, block lists and validation

**Spec:** 4.2, 4.3, 4.5. **Files:** `model/*`, `tests/unit/core/{block_list,equality,validate}_test.cpp`, `tests/support/build.h`.

**Produces:** the node types of 4.2, `BlockList` (chunks of at most 128, `replace`, `insert`, `erase`, `find`), deep `operator==`, `std::vector<Violation> validate(const Document&)`, `validateTouched` for release builds, and test builders `doc(p(u"text"), table(...))`.

- [ ] `BlockList` tests: replacing one of 10,000 blocks leaves every other chunk pointer unchanged; inserting and erasing at chunk edges keeps order and the size limit.
- [ ] `validate` tests: one valid document that uses every node type, and for each invariant in 4.3 at least one broken document that reports exactly that invariant. The valid set includes a section break inside a `Wrapper` and a cell that ends in a `Wrapper`.
- [ ] Implement. Commit: `Add the document tree and its invariants`.

### Task M1.3: Properties, styles and numbering

**Spec:** 4.4. **Files:** `model/properties.h`, `style/*`, `derived/list_labels.*`, tests.

**Produces:** property structs with `std::optional` fields and `UnknownProps`; `StyleSheet`; `StyleResolver::run(...)` and `::paragraph(...)`; `computeListLabels(const Document&)`; `Document defaultDocument(PageSize)`.

- [ ] Tests: bold in the paragraph style and in the character style cancel out; direct bold is absolute; a `basedOn` cycle ends; each level of the order in 4.4 overrides the one before; labels for `1.`, `1.1`, `a)`, `iv.`, restart after a higher level, and a level override; the default document passes `validate`.
- [ ] Implement. Commit: `Resolve styles and list labels`.

### Task M1.4: Text steps and mapping

**Spec:** 5.2. **Files:** `edit/{step.h,mapping.*,apply_text.cpp}`, tests.

**Produces:** `Mapping`, `Gravity`, `Position`, `applyStep` for `ReplaceText`, `SetRuns`, `ReplaceObject`, `SplitParagraph`, `JoinParagraphs`.

- [ ] For each step test: the result, `inverse` giving a deeply equal original, the mapping of positions before, at the start, inside, at the end and after, under both gravities, and rejection of a split surrogate pair, of an offset past the end, and of a join across different parents.
- [ ] Implement. Commit: `Add text steps with exact inverses`.

### Task M1.5: Block and part steps

**Spec:** 5.2. **Files:** `edit/apply_blocks.cpp`, tests.

**Produces:** `applyStep` for `SetBlockAttrs`, `ReplaceChildren`, `SetPart`.

- [ ] Tests as in M1.4, plus: undoing a removed table restores the **same** node pointers and IDs; positions in removed blocks map to the recorded fallback with `deleted == true`; replacing the only block of a story is rejected.
- [ ] Implement. Commit: `Add block and document-part steps`.

### Task M1.6: Anchors

**Spec:** 5.4, 6.1. **Files:** `edit/anchors.*`, `SetAnchor` in `apply_blocks.cpp`, tests.

**Produces:** `AnchorTable`, `AnchorRecord`, `AnchorPatch`, `SetAnchor`, anchor mapping inside `applyStep`.

- [ ] Tests, for every row of the table in 6.1: insert at each edge, split and join at each edge, delete a part, delete the whole range, replace the whole range. After undo, each anchor equals its old value, name and payload included. Two bookmarks and a comment that overlap one deleted range all return.
- [ ] Implement. Commit: `Keep anchors correct through edits and undo`.

### Task M1.7: Editor, history and saved state

**Spec:** 5.1, 5.3, 5.6. **Files:** `edit/editor.*`, tests.

**Produces:** `class Editor` as in 5.6, with `StateId`, `SaveSnapshot takeSaveSnapshot()`, `void markSaved(StateId)`, `bool isModified() const`, and the free function `applyToCopy`.

- [ ] Tests:

```cpp
// save, undo twice, make two other edits: the history has the same length, but the document differs
edit(5); editor.markSaved(editor.takeSaveSnapshot().state);
editor.undo(); editor.undo(); edit(2);
CHECK(editor.isModified());
// typing right after a save must not merge into the saved step
type(u"abc"); editor.markSaved(editor.takeSaveSnapshot().state); type(u"def");
CHECK(editor.isModified());
editor.undo(); CHECK_FALSE(editor.isModified());
```

- [ ] Also: edits made between `takeSaveSnapshot` and `markSaved` leave the document modified; a transaction whose second step fails leaves `document()` pointing at the same nodes; coalescing stops at each condition in 5.3, using the injected clock; the selection returns on undo and redo; an observer sees `before`, `after` and the mapping once per transaction.
- [ ] Implement. Commit: `Add the editor with unlimited undo`.

### Task M1.8: Text, formatting and paste commands, with the property generator

**Owner:** core-engineer for commands, then test-engineer for the generator. **Spec:** 5.5, 13.

**Files:** `commands/{text,format,slice}.*`, `tests/property/{generator.h,generator.cpp,undo_test.cpp}`, unit tests.

**Produces:** `insertText` (with an optional replacement range, for IME), `deleteSelection`, `splitParagraph`, `applyRunProps`, `applyParagraphProps`, `applyStyle`, `setList`, `copySlice`, `prepareSlice`, `pasteSlice`; `DocumentLimits`; `RandomEdits(seed).run(editor, count)` with shrinking.

- [x] Unit tests for every rule in 5.5: properties after a join, a section break kept or removed, every row of the paste table, container and table edges, new IDs and renewed references on paste. Positions inside a grapheme cluster snap to its start.
- [x] Property test, 2,000 sequences of 20 to 200 commands in `release`, 200 in `debug` and `asan`: `validate` is empty after each transaction, undoing all equals the original, redoing all equals the final state.
- [x] Prove the generator can fail: with a deliberately wrong inverse in a local build it reports a seed and a shrunk sequence. Commit: `Add editing commands and random-edit tests`.

### Task M1.9: Table commands and repair

**Spec:** 4.3, 5.5. **Files:** `commands/tables.*`, tests, generator entries.

**Produces:** `insertTable`, `insertRows`, `deleteRows`, `insertColumns`, `deleteColumns`. `repairTable` and `withoutRows` exist since M1.8; use them. Commands that merge and split cells come with their feature in M5; tests here build merged tables directly.

- [x] Tests: deleting the row that starts a vertical merge turns the next cell into a new start with its content kept; deleting a column inside a horizontal merge; deleting the last row removes the table; a selection from a paragraph into a table clears cell contents only.
- [x] Add these commands to the generator. All property tests pass. Commit: `Add table commands`.

### Task M1.10: Editing with tracking on

**Spec:** 6.3, 6.4. **Files:** tracking policy in `commands/revisions.*` and the existing commands, tests.

**Produces:** `Editor::setTracking(bool)`, `EditContext{tracking, author, clock}`, tracked behaviour in every command from tasks 8 and 9.

- [x] One test for each row of the table in 6.4, using authors `Ann` and `Bo`. The generator switches tracking on and off and changes author. (Table, row, cell and section properties wait for their first commands, in M3.)
- [x] Implement. All property tests pass. Commit: `Track insertions, deletions and formatting`.

### Task M1.11: Accept and reject

**Spec:** 6.5, 6.6. **Files:** `commands/revisions.*`, `tests/property/revision_laws_test.cpp`, tests.

**Produces:** `resolveRevisions(const EditContext&, const RevisionFilter&, Resolution)`.

- [x] Unit tests for each resolution rule and edge rule in 6.5: text with both marks, a deleted mark before a table, a deletion around a whole table, a removed cell inside a merge, both halves of a move at once, part of a run.
- [x] Laws on 2,000 random sequences, ignoring block IDs: `rejectAll(tracked(edit)) == original` and `acceptAll(tracked(edit)) == untracked(edit)`. Undoing the resolution restores the marked document exactly.
- [x] Implement. Commit: `Accept and reject tracked changes`.

### Task M1.12: Fields and comments

**Spec:** 4.6, 6.2. **Files:** `commands/{fields,comments}.*`, `derived/{outline,field_values}.*`, tests.

**Produces:** `insertField`, `updateContents`, `addComment`, `replyToComment`, `resolveComment`, `deleteComment`; `computeOutline(const Document&)`; `FieldValues` for `Seq` and `Ref`.

- [x] Tests: caption numbers follow document order after a move; a `Ref` to a deleted bookmark reports `missingTarget` and keeps its cached text; updating contents replaces only the children of its `FieldBlock` and is one undo step; derived values never change `isModified()`; deleting commented text removes the thread, and undo restores it with its replies; `applyRunProps` over a `Field` also formats its saved result.
- [x] Implement, and add both to the generator. Commit: `Add fields and comment threads`.

### Task M1.13: Close M1

**Owner:** orchestrator, with reviewer.

- [ ] Run each exit criterion in `release` and `asan` and record command and result in `docs/PROGRESS.md`.
- [ ] Run `milestone-review` on the M1 diff, fix confirmed problems, check CI, merge, tag `m1`, and write `docs/plans/M2.md`.

---

## Self-check of this plan against the spec

| Spec | Covered by |
|---|---|
| 4 Model, styles, fields | M1.1 to M1.3, M1.12 |
| 5 Steps, undo, commands | M1.4 to M1.9 |
| 6 Anchors, comments, revisions, moves | M1.6, M1.10 to M1.12. Revision views (6.7) are a layout input: M2 and M6 |
| 7 Layout | M2, M3 and M5 plans |
| 8 Files | M4 plan |
| 9 Targets and rules | M0.1, M0.2 |
| 10 UI | M0.3, then M2 to M8 plans |
| 13 Testing | Harness M0.1, property tests M1.8, the rest with its milestone |
