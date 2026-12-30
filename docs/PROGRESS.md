# Progress

**Milestone:** M5, advanced layout, planned in `docs/plans/M5.md`. M4 is tagged `m4`.
**Current task:** M5.7, the close: review of the whole milestone, `docs/DOCX_SUPPORT.md`, one hour of fuzzing, CI, merge.
**Last verified commit:** 27ea24c (CI run 52651984819, all eight jobs)
**Next action:** fix what the review of the milestone finds, then merge and tag `m5`.

## M5: advanced layout

- [x] M5.1 Columns and sections, M5.2 footnotes, M5.4 merged cells
- [x] M5.5 Commands
- [x] M5.3 Wrapped pictures
- [x] M5.6 Controls, with moving pictures by mouse and keys
- [ ] M5.7 Combinations and close

**What works now:** merged cells, columns, sections, footnotes, pictures beside, behind and in front of the text, each with its controls, undo and in `.docx`.

## M4: files, version 0.1

- [x] M4.1 to M4.3 Safe ZIP and XML, the reader and the writer of `.docx`
- [x] M4.4 to M4.6 Checks before a save, opening and saving in the window, autosave and recovery
- [x] M4.7 PDF and printing, M4.8 text and Markdown, M4.9 RTF and the clipboard
- [x] M4.10 Installers, M4.11 Close M4

**What works now:** opening and saving `.docx`, RTF, Markdown and plain text, PDF, printing, copies for recovery, installers without a signature on three systems. What the support of `.docx` covers: `docs/DOCX_SUPPORT.md`.

**How to try it:** `cmake --workflow --preset release`, then `open build/release/Editions.app`.

**Check by hand:** the M4 rows of `docs/MANUAL_CHECKS.md`. No real Word has opened a file of ours yet.

| Exit criterion | How it was checked | Result |
|---|---|---|
| All M3 features survive a `.docx` round trip | `actions_test` makes each change, saves, checks, opens and compares; in `ctest --preset debug`, 1995 tests, on 041ef7b | Passed |
| Killing the app mid-edit loses under a minute | `crash_test` kills the app while it types and saves; with the usual delay of 15 s at most 15.0 s were lost | Passed |
| One hour of fuzzing per target finds no crash | Run 52642262977 on 041ef7b: no crash of the reader or writer; six targets clean. RTF found, after 59 minutes, one damaged file that comes out different after it is read and written again | Passed; the RTF difference is a known problem |
| Installers build on three systems | CI installs and starts each of them | Passed |
| CI | Run 52651984819 on 27ea24c, all eight jobs | Passed |

The milestone review confirmed 16 findings, 5 of them important. All are fixed. Checked by hand only: saving to a network share.

## M3: everyday formatting

- [x] M3.1 to M3.4 Commands of core, layout of tables, headers and page numbers
- [x] M3.5 Pictures, M3.6 toolbar, dialogs and styles, M3.7 find and replace
- [x] M3.8 Tables, M3.9 headers and page setup in the window
- [x] M3.10 Close M3

**What works now:** fonts, colours, styles, lists, borders and shading, pictures, tables, headers, footers, page numbers, page setup, find and replace, each with undo; opening and saving `.docx`, PDF, printing.

**How to try it:** `cmake --workflow --preset release`, then `open build/release/Editions.app`.

**Check by hand:** the M3 rows of `docs/MANUAL_CHECKS.md`.

| Exit criterion | How it was checked on 27f52a5 | Result |
|---|---|---|
| Every basic feature works by mouse and by keyboard, with undo, shown by UI tests over the action table | `actions_test`: each action in six places by its keys, by clicks in the menu bar and on its buttons, then one undo. In `ctest --preset debug` (1481 tests), `release` (1476), `asan` (1483); `tsan` (33) | Passed |
| CI | Run 51652744356 on 89acd4b: macOS, Windows, Linux, sanitizers, threads, format and tidy | Passed |

The milestone review confirmed 10 findings, 2 of them important. All are fixed.

Times: `editions_bench`, release, offscreen, pixel ratio 1, 110 pages with tables, lists and pictures, on an M4 MacBook Air, in ms (7f86888; the last two rows 27f52a5):

| | median | p95 | max |
|---|---|---|---|
| First page | 4.7 | 8.3 | 8.3 |
| 100%: key at the beginning / middle / end | 3.3 / 3.0 / 2.6 | 4.8 / 4.2 / 4.4 | 7.8 / 4.7 / 6.1 |
| 400%: key at the beginning / middle / end | 4.1 / 5.7 / 5.0 | 5.9 / 8.6 / 8.1 | 10.5 / 13.4 / 9.0 |
| Key in a cell, middle | 1.8 | 2.9 | 4.8 |
| Key in a header, end | 8.4 | 9.8 | 10.3 |
| 400%: scroll, 400 px a frame | 0.3 | 4.2 | 12.4 |
| Key in a paragraph of 100,000 letters (known problem) | 41.5 | 42.0 | 42.5 |
| 100,000 paragraphs, all bold | 733 | | |
| 100,000 paragraphs, undo of that | 678 | | |

## M2: editing on a page

- [x] M2.1 Text shaping on three systems
- [x] M2.2 Display text of a paragraph
- [x] M2.3 Lines, M2.4 pages
- [x] M2.5 Incremental layout, M2.7 geometry
- [x] M2.8 Painting, M2.9 layout controller and worker
- [x] M2.10 Canvas, M2.11 typing, caret, selection
- [x] M2.12 Input methods, M2.13 clipboard
- [x] M2.14 Benchmarks
- [x] M2.15 Close M2

Times from an event to the end of painting: `editions_bench`, Release, `cocoa`, pixel ratio 2, 103 pages, 2026-12-23, on an M4 MacBook Air, in ms. Budgets: key p95 16, scroll frame 33, first page 2000.

| | median | p95 | max |
|---|---|---|---|
| 100 pages, first page | 15.6 | 25.0 | 25.0 |
| 100%: key at the beginning / middle / end | 4.7 / 4.4 / 4.4 | 6.4 / 6.1 / 6.0 | 13.5 / 8.8 / 9.8 |
| 100%: Enter at the beginning | 9.7 | 13.1 | 13.3 |
| 100%: scroll, 400 px a frame | 2.2 | 2.8 | 16.2 |
| 200%: key at the beginning / middle / end | 5.2 / 4.9 / 4.8 | 6.7 / 7.9 / 6.9 | 17.2 / 10.2 / 8.6 |
| 200%: scroll, 400 px a frame | 1.3 | 5.0 | 13.1 |
| 400%: key at the beginning / middle / end | 5.3 / 6.3 / 7.3 | 7.2 / 8.1 / 9.1 | 17.8 / 11.1 / 10.7 |
| 400%: Enter at the beginning | 11.8 | 14.6 | 15.0 |
| 400%: scroll, 400 px a frame | 2.1 | 2.6 | 11.2 |

**What works now:** typing and editing on real pages: caret, selection by mouse and keyboard, bold, italic, underline, alignment, undo, copy and paste, input methods, zoom from 25% to 400%. The app cannot open or save.

**How to try it:** `cmake --workflow --preset release`, then `open build/release/Editions.app`.

**Check by hand:** the M2 rows of `docs/MANUAL_CHECKS.md`; the accent menu and text replacement first.

| Exit criterion | How it was checked | Result |
|---|---|---|
| A multi-page document can be typed and edited in the real app | `ctest --preset release -R '^ui'`, with real key and mouse events; pictures of the window on `cocoa` | Passed. The app on the screen was not watched: `screencapture` gave a black picture |
| Keystroke p95 < 16 ms | `editions_bench`, the table above | Passed; exceptions are in Known problems |
| Golden layout tests pass | `tests/golden`, in every test run | Passed |
| Incremental layout equals full layout on random edits, also before the worker finishes | `layout_job_random_test`, `layout_controller_test`; 36,582 more random jobs in a review | Passed |
| Shaping checks pass on three systems | `tests/platform` in CI, on Windows with FreeType and with DirectWrite | Passed, CI run 51338550660 |

The milestone review confirmed 12 findings, 4 of them important. All are fixed, except one of tracked changes that waits for M6.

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

**What works now:** the document engine without a screen: text, styles, lists, tables, notes, fields, comments, bookmarks, tracked changes, copy and paste, undo. The app still opened an empty window; M2 puts the document on a page.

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

The milestone review confirmed 8 minor findings. All are fixed.

## Done before M0

- Tools, repository, settings and living documents.
- Both experiments (`spikes/README.md`), the design review (`docs/reviews/design-review.md`), the spec and the plan. Approved on 2026-12-21.

## Known problems

- In a table of 1,600 rows with fitted columns, a key that makes the longest word of a column longer places all rows up to the caret again: 16 to 23 ms (p95, offscreen), about one key in ten. Faster only with rows placed on several threads, or an old page shown for a moment. Decide in M8, with the other work on speed.
- At 400% zoom on a sharp screen a key takes 12 to 18 ms (p95, offscreen), over 16 in some runs: the page is wider than the window, so most keys scroll sideways and all of the window is painted again. Keeping the picture in tiles would solve it. Decide in M8.
- WebP pictures show only where Qt has its `qtimageformats` plugin; the Homebrew Qt here has not. To decide with the installers (M8).
- Colour profiles of pictures are not converted: photos in Display P3 look slightly duller.
- Replace All of 29,000 matches takes 0.16 s.
- A key in a header of a 100-page document with page numbers takes 12 to 16 ms (p95, offscreen), and 32 ms in a header of 700 letters, because each page has a header of its own. Decide in M8.
- No date can be put into a header: the core has no date field.
- With tracking on, cells that are pasted over cells can bring a bookmark or opaque range that reaches over several of them. When the paste is rejected, it stays around the old text (reject law, seeds 7001582 and 8103163). Anchors need an insertion mark in the model for that. Tracking cannot be turned on before M6; decide it there.
- Formatting thousands of blocks that are two content controls deep, and deleting thousands of sections that each have their own header, takes time by the square of their number: 0.75 s for 20,000 blocks, 0.45 s to undo 5,000 sections.
- The status bar has no words and no language yet (SPEC 10): language comes with the spell check in M6, words with it.
- Copied cells pasted over themselves make an undo step that shows nothing.
- The font dialog has no hidden text or letter spacing, and borders have no field for their distance to the text.
- A section that starts on an even or odd page starts on the next page; no empty page is put in.
- A page number in a repeated header row of a table is that of the first page of the table.
- In the sanitizer build, the random test of incremental layout leaves out the last versions of its longest documents (13 of 224); all other builds check them.
- With tracking on, a section whose own break is marked as deleted can lose a header that only a tracked new break had brought, until the changes are accepted or rejected (SPEC 6.4). Replacing over an own tracked break by a new one can leave a section without its header after rejecting. Decide in M6.
- In exported PDFs, typed Arabic is not found by a search and some of its letters are missing when copied; emoji cannot be copied (Qt, SPEC 16). Tracked changes show as on the screen.
- A pasted section often loses a header of its own; the paste reports it (SPEC 5.5).
- One table row is one step of layout: in a cell of 10,000 paragraphs a key takes 0.1 s and opening it 0.7 s.
- Not supported in tables: space between cells, alignment of single rows, `widthBefore` and `widthAfter`, keep-with-next between rows, page breaks in cells. Vertical merges over a page break are finished in M5.
- With tracking on: Enter, formatting of the new paragraph mark, another author, Enter again, and reject all leaves the new formatting on the mark (property seed 117011196). Tracking cannot be turned on before M6; fix it there.
- With tracking on, text that an input method puts beside a selection, which it replaces as well, can be in another paragraph or look different once accepted than without tracking. Cause: `insertComposed` joins two edits, and the second does not see what the paragraphs will be. Tracking cannot be turned on before M6; fix it there. Until then the accept law leaves out the generator command "input method beside a selection" (seeds 20261612 and 20261415). The command "input method" can meet it too, rarely (seeds 106005154, 107017438, 112015381 and 122416165).
- Beyond about 500 pages, an edit that moves all lines shapes again, on the worker, what does not fit in the line store: 0.5 s on 902 pages.
- Over the key budget: a paragraph of 100,000 letters (44 ms a key; SPEC 7.10 allows it), and a document all in 28 points at 400% on a Retina screen (52 ms). High zoom on sharp screens under Windows and Linux is not measured.
- The slowest paste that is allowed, 2 million characters that change direction all the time, takes 6 s and 1 GB. A formatted paste between two windows of the app has no limit.
- Linux CI does not run 18 results of `input_method_test`, which need Qt's private headers; macOS and Windows do.
- Installing Qt for Windows in CI needs an unreleased aqtinstall commit, pinned in `.github/workflows/ci.yml`. Return to a release when one supports Qt 6.12.
- The minimum Qt version, 6.8, is stated but not tested. CI and this Mac use 6.12.1.

## Notes for later milestones

- **M6:** Tracked paragraph marks and tracked changes of formatting are not painted yet.
- **M5:** Not shown yet: restarts of note numbering.
- **M4, compare with Word:** borders of table cells that say "none" beside a neighbour with a border; whether hidden list items count in the numbering (ours do), the size of small capitals, and that a paragraph mark counts in the height of the last line; the space between two paragraphs is the sum of both; rules of lines and pages that the spec did not give are listed in `docs/DECISIONS.md`, 2026-12-23.
- **M6:** In the `Final` view, a paragraph whose mark is deleted should be shown joined to the next one. Layout takes one paragraph at a time and does not do that; the view cannot be chosen before M6.
- **M3:** The first command that changes properties of a table, row, cell or section must record them when tracking is on (SPEC 6.4). No such command exists yet; accepting and rejecting such records works.
- **M6:** SPEC 6.4 lets the status bar say when a tracked deletion leaves a content control or unknown block in place. `deleteSelection` does not report that yet.
- **M4:** `validate` does not check how deep blocks and fields nest; paste and new tables do. The importer must check both while it reads, before it builds the tree: only freeing 1,000 nested fields overflows the 1 MB stack of Windows. To test with such a stack here: `bash -c 'ulimit -s 1024; ctest --preset debug'` (it has no effect from zsh).
- **M7:** A command that puts a new contents list into a document; and the number of a numbered heading in its entry ("1.1 Title"), as Word shows it.
- **M7:** Check in Word what a `Ref` to the number of a paragraph without a number shows. We show `0`, from memory.
- **Known problem, rare:** with tracking on, text typed before a deleted field marker that has a combining accent or a zero-width joiner right behind it can come out in another order after accepting than without tracking (property seeds 720475, 798172, 30041045, 70008685, 81040018, 81051421, 81094340, 106000645, 112007010, 113007567, 122407850 and 122419415 of the accept law, about 1 in 50,000). It needs a rule for the caret there.
- **M4:** `w14:paraId` and `w14:textId` on ordinary paragraphs have no place in the model. Decide whether the importer drops them, as it does `w:rsid*`, and say so in SPEC 8.2.
- **M4:** The importer checks `DocumentLimits::tableColumns` before it calls `repairTable`, which allocates the width a row claims.
- **M4:** The rich clipboard must not write out a `Slice` as it is: it shares the whole style sheet and numbering of its document.
- **M4:** Word writes local time with a `Z` in `w:date`, and UTC in `w16du:dateUtc`. Decide what the exporter writes; the model holds UTC.
- **M4:** Return CI to a released aqtinstall when one supports Qt 6.12.
- **M5:** Decide the order of footnotes after a continuous section break.
- **M3:** Table style column bands count cells, not grid columns, so a merged cell shifts the bands in its row. Compare with Word before drawing them.
- **M4, compare with real Word files:** the number after a skipped list level (level 1, then 3, then 2); whether lists in footnotes continue from note to note; whether a conditional part of a parent table style beats the whole-table formatting of its child.
