# Progress

**Milestone:** M2, editing on a page, planned in `docs/plans/M2.md`. M1 is finished and tagged `m1`.
**Current task:** M2.14, benchmarks
**Last verified commit:** 9adc5c2 (M2.11; CI on three systems)
**Next action:** review of M2.12 and M2.13 (with the fixes to M2.10 and M2.11) runs beside M2.14, then close M2 (M2.15). M2.14 has to bring 400% zoom on a Retina screen within the budgets: a key takes 41 ms (p95), fast scrolling up to 85 ms a frame. There is a fourth preset, `tsan`, and a CI job for it, `linux-threads`. Ethan asked on 2026-12-22 to go on through M2 without check-ins.

## M2: editing on a page

- [x] M2.1 Text shaping on three systems
- [x] M2.2 Display text of a paragraph
- [x] M2.3 Lines, M2.4 pages
- [x] M2.5 Incremental layout, M2.7 geometry
- [x] M2.8 Painting, M2.9 layout controller and worker
- [ ] M2.10 to M2.15, see `docs/plans/M2.md`

## M1: document core

- [x] M1.1 Results, legal text, grapheme and word boundaries
- [x] M1.2 Document tree, block lists, equality, validation
- [x] M1.3 Styles, list labels, default document
- [x] M1.4 Text steps and position mapping
- [x] M1.5 Block and document-part steps
- [x] M1.6 Anchors through edits and undo
- [x] M1.7 Editor, history, saved state
- [x] M1.8 Text, formatting and paste commands, with the property-test generator
- [x] M1.9 Table commands
- [x] M1.10 Editing with tracking on
- [x] M1.11 Accept and reject
- [x] M1.12 Fields and comments
- [x] M1.13 Close M1

**What works now:** the document engine without a screen: text, styles, lists, tables, notes, fields, comments, bookmarks, tracked changes, copy and paste, undo. The app still opens an empty window; M2 puts the document on a page.

**How to try it:** only through the tests, `cmake --workflow --preset debug`.

| Exit criterion | How it was checked on 3da57fe | Result |
|---|---|---|
| Random edits, then undoing all, restore the exact original, anchors included; redoing all restores the final state | `ctest --preset release` (689 tests), `ctest --preset debug` (694), `ctest --preset asan` (696) | Passed |
| `validate` holds after every transaction | The same runs: the property tests check it after each step | Passed |
| Accept and reject laws hold | The same, and `DE_PROPERTY_SEEDS=<range> ctest --preset release -R '^property: (random\|rejecting\|accepting\|resolving)'` with 81000000-81099999 and 90000000-90099999 | 3 of 200,000 sequences fail, each through the known problem with accents below |
| CI | Run 51234410931: macOS, Windows, Linux, sanitizers, format and tidy | Passed |

The milestone review confirmed 11 findings, 4 of them important. All are fixed. Later random runs found two more errors, also fixed: two bookmarks with one name after a paste over part of a field, and a merged cell that went on in the wrong neighbour after a change was resolved.

## M0: foundation

**What works now:** the app builds on macOS, Windows and Linux and opens an empty window. It cannot edit, open or save yet.

**How to try it:** `cmake --workflow --preset debug`, then `open build/debug/Editions.app`.

**Check by hand:** press Cmd+Q in the app, and look at the menu bar (`docs/MANUAL_CHECKS.md`).

| Exit criterion | How it was checked | Result |
|---|---|---|
| Builds and tests pass in CI on three systems | CI run 50976095164: macOS, Windows and Linux in debug and release, Linux with sanitizers, format and tidy | Passed |
| Dependency rules are enforced | `ctest --preset debug -R build_rules`. Also CI run 50973973550, with a forbidden Qt include in core on purpose | Tests pass; the wrong include failed all five jobs with the right message |
| Graphify checked against C++ | `graphify explain "MainWindow"` | Works; limits are in `docs/DECISIONS.md` |

The milestone review confirmed 8 minor findings. All are fixed.

## Done before M0

- Tools, repository, settings, agents, Graphify hooks and living documents.
- Both experiments (`spikes/README.md`), the design review (`docs/reviews/design-review.md`), the spec and the plan. Approved on 2026-12-21.

## Known problems

- Installing Qt for Windows in CI needs an unreleased aqtinstall commit, pinned in `.github/workflows/ci.yml`. Return to a release when one supports Qt 6.12.
- The minimum Qt version, 6.8, is stated but not tested. CI and this Mac use 6.12.1.

## Notes for later milestones

- **M6:** Tracked paragraph marks and tracked changes of formatting are not painted yet.
- **M3:** Not drawn yet: borders and shading of paragraphs, shading of runs, leaders behind list labels. No visible control may offer them before they are.
- **M3:** Tables need `flowBlock`, `BreakState` and nested fragments (SPEC 7.3). Not shown yet: restarts of note numbering. A paragraph that is all hidden still takes an empty line; Word shows none.
- **M4, compare with Word:** the space between two paragraphs is the sum of both; rules of lines and pages that the spec did not give are listed in `docs/DECISIONS.md`, 2026-12-23.
- **M3, moved from M2.6 (SPEC 7.8):** page number fields, together with headers and footers. Tests: `Page`, `NumPages`, `PageRef` with number formats; a missing target; a reference that grows from 9 to 10 and moves its own target; at most 5 passes; the shown numbers match the final pages; the document and `isModified()` are untouched. `computeDerivedData` does not carry `pageValues` over.
- **M6:** In the `Final` view, a paragraph whose mark is deleted should be shown joined to the next one. Layout takes one paragraph at a time and does not do that; the view cannot be chosen before M6.
- **M3:** Capitals, small capitals, horizontal scaling and the kerning limit are resolved but not shown yet (`inline_content.h`). Capitals need an upper-case function in core. The commands that set them come with the font dialog.
- **M3:** The first command that changes properties of a table, row, cell or section must record them when tracking is on (SPEC 6.4). No such command exists yet; accepting and rejecting such records works.
- **M6:** SPEC 6.4 lets the status bar say when a tracked deletion leaves a content control or unknown block in place. `deleteSelection` does not report that yet.
- **M4:** `validate` does not check how deep blocks and fields nest; paste and new tables do. The importer must check both while it reads, before it builds the tree: only freeing 1,000 nested fields overflows the 1 MB stack of Windows. To test with such a stack here: `bash -c 'ulimit -s 1024; ctest --preset debug'` (it has no effect from zsh).
- **M7:** A command that puts a new contents list into a document; and the number of a numbered heading in its entry ("1.1 Title"), as Word shows it.
- **M7:** Check in Word what a `Ref` to the number of a paragraph without a number shows. We show `0`, from memory.
- **Known problem, rare:** with tracking on, text typed before a deleted field marker that has a combining accent or a zero-width joiner right behind it can come out in another order after accepting than without tracking (property seeds 720475, 798172, 30041045, 70008685, 81040018, 81051421 and 81094340 of the accept law, about 1 in 50,000). It needs a rule for the caret there.
- **M4:** `w14:paraId` and `w14:textId` on ordinary paragraphs have no place in the model. Decide whether the importer drops them, as it does `w:rsid*`, and say so in SPEC 8.2.
- **M4:** SPEC 6.3 lets the importer merge equal author and date into one pointer. Two separate actions can then become one after a save, and `==` sees the difference.
- **M4:** The importer checks `DocumentLimits::tableColumns` before it calls `repairTable`, which allocates the width a row claims.
- **M4:** The rich clipboard must not write out a `Slice` as it is: it shares the whole style sheet and numbering of its document.
- **M4:** The exporter separates adjacent tables with an empty paragraph, because Word merges them.
- **M4:** Write the current `gridSpan`, `vMerge` and widths into the old properties of tracked table changes, so that another program that rejects one does not bring back an outdated merge.
- **M4:** Word writes local time with a `Z` in `w:date`, and UTC in `w16du:dateUtc`. Decide what the exporter writes; the model holds UTC.
- **M4:** Return CI to a released aqtinstall when one supports Qt 6.12.
- **M5:** Decide the order of footnotes after a continuous section break.
- **M3:** Table style column bands count cells, not grid columns, so a merged cell shifts the bands in its row. Compare with Word before drawing them.
- **M4, compare with real Word files:** the number after a skipped list level (level 1, then 3, then 2); whether lists in footnotes continue from note to note; whether a conditional part of a parent table style beats the whole-table formatting of its child.
