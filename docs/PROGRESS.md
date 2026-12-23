# Progress

**Milestone:** M1, document core, on the branch `m1-document-core`. M0 is finished and tagged `m0`.
**Current task:** M1.13 in `docs/PLAN.md`: close M1
**Last verified commit:** a7091e9 (M1.12; debug, asan and release locally)
**Next action:** milestone review of M1 (running), fix what it confirms, merge to `main` when CI passes, tag `m1`, write `docs/plans/M2.md`, start M2. Ethan asked on 2026-12-22 to go on into M2 without check-ins.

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
- [ ] M1.13 Close M1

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
