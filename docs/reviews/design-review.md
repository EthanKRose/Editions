# Design review, 2026-12-21

Run by `.claude/workflows/design-review.js` on the draft spec: three independent reviewers, then one that tried to disprove each finding. Nothing here was tested against real Word.

## Confirmed

### 1. Saved-state index says 'unmodified' for changed documents, so edits are lost on close (model + docx)

**critical**, section 5.3, 8.7

**Scenario:** 5.3 stores 'the index of the last saved state'. Make 5 edits and save (index 5). Undo twice, then make 2 different edits: the redo tail is replaced and the index is 5 again. Second path: type 'abc', save, type 'def' within 1 s. No listed coalescing stop mentions saving, so 'def' merges into the saved transaction and the index does not change. In both cases close gives no prompt, and 8.7 removes the recovery entry on 'a normal close'.

**Fix:** Give each history state a never-reused state ID. Capture it with the save snapshot, set savedStateId from it when the save succeeds, and define modified as current ID != savedStateId. Taking a save snapshot ends coalescing. After a successful save, remove the recovery entry only if it is not newer than the saved snapshot; a normal close still removes it. Add both sequences as unit tests.

### 2. Control characters produce a .docx that is not well-formed XML, and verification passes it (docx)

**critical**, section 4.1, 8.7

**Scenario:** 4.1 replaces only U+FFFC and unpaired surrogates. Paste text with a vertical tab into an opened .docx, or open a .txt with a form feed, then save as .docx. pugixml writes &#11; or &#12; by default and reads them back, so block count and text hash match and the target is replaced. Checked here: a conforming parser (expat) rejects the reference as an invalid character number; the pugixml 1.16 source has the opt-in skip flag. Word is expected to refuse the file, but this was not tested.

**Fix:** In 4.1, define legal text: C0 controls other than tab and newline, plus U+FFFE and U+FFFF, become U+FFFD (a form feed in a text import may become a page break). Apply it in steps and importers, and to strings outside paragraphs (authors, alt text, bookmark names, instructions). Verification also scans written XML for characters and references that XML 1.0 forbids.

### 3. FieldBlock cannot hold a contents field that starts or ends inside a paragraph, so 'Update contents' can delete user text (docx)

**critical**, section 4.2, 4.6, 8.3

**Scenario:** P1 = 'Contents: ' + begin/separate + entry 1; P2 = entry 2; P3 = field end + 'Introduction text'. 8.3 maps contents to FieldBlock, whose children are whole blocks, and no rule covers text outside the field in its first or last paragraph. If P1 to P3 become children, 4.6 'replaces the children' on update and removes 'Contents: ' and 'Introduction text' silently. If only P2 is a child, begin and end have no place.

**Fix:** In 4.6 and 8.3: import as FieldBlock only if the field's begin is the first content of its first paragraph and its end is the last content of its last paragraph. An end marker alone in the next paragraph is also allowed; that paragraph, with any section break, stays outside the block. Every other case uses the paired opaque markers and has no 'Update contents'. State where the exporter writes begin, separate and end.

### 4. Import invariants refuse common valid Word files (docx + model)

**critical**, section 4.3, 8.3, 11

**Scenario:** validate() runs after every import in all builds, section 11 gives a valid document or an error, and no repairs are listed. These valid or common files fail: (1) a cover-page w:sdt containing a paragraph with w:sectPr, or a contents list whose last paragraph has the w:sectPr (invariant 3); (2) a cell or body whose last block is a w:sdt (invariant 1); (3) a w:tblGrid with fewer columns than the cells use, or a vMerge continuation with no cell above (invariant 5); (4) w:numId=0 ('no numbering'), or a w:pStyle naming an undefined style (invariant 6). None of them can be opened.

**Fix:** Invariant 1: the last block is a paragraph, or a Wrapper or FieldBlock whose last descendant is one. Invariant 3: every ancestor of a section-break paragraph up to the body is a Wrapper or FieldBlock; the section cursor descends into them. Add an import repair table to 8.3: extend the grid, make an orphan vMerge a restart, treat numId 0 as none, resolve an unknown style as default while keeping its ID (and exempt it from invariant 6). Report repairs as Approximated. One fixture per case.

### 5. A second edit before background layout finishes makes stale pages final (layout)

**critical**, section 7.9, 7.10

**Scenario:** Replace all changes pages 3 and 50 (D0 to D1). The UI thread publishes LayoutState{doc=D1, cleanPages=4, complete=false}; pages 5 to 100 are still from D0. The user types on page 3 (D2) and the worker job is dropped. 7.9 compares D1 with D2, so only page 3 is dirty. At page 4 or 5 the checkpoint equals an old page and 'all old pages from there on are reused', including page 50 from D0. 7.9 never uses cleanPages. The layout is marked complete, and PDF export prints the unreplaced word.

**Fix:** In 7.9: dirty blocks are always computed against the last complete LayoutState (document and pages), and the stop rule may reuse only its pages. A partial state is for display, plus reuse of its clean prefix when its document still matches up to there. Add 'second edit before the worker finishes' to the M2 oracle test.

### 6. Recovery can destroy its only copy, hide an entry, or forget a loss warning (docx)

**important**, section 8.7, 8.2, 11

**Scenario:** (1) Atomic replacement is specified only for the user's file. Autosave writes <uuid>.docx again every 15 s; a kill, or a crash in the exporter itself, during that write leaves a truncated ZIP and the earlier good copy is gone. The loss is then all work since the last save, not under a minute. (2) Entries are offered when 'the process is gone', by process ID. After a restart another process can have that ID, so the entry is not offered. (3) A signed file is edited and the app crashes after an autosave. The recovery file was exported without the signature, so the recovered document's package has none, and the next save replaces the signed original with no Lost item. The partial-import warning of section 11 disappears the same way.

**Fix:** Write each autosave with QSaveFile, then the JSON the same way. Hold a QLockFile per entry instead of comparing process IDs. Store pending and accepted loss items and the partial-import flag in the JSON, and restore them into the session.

### 7. No rule for joins and deletions across a Wrapper or FieldBlock edge (model + docx)

**important**, section 5.2, 5.5, 6.5

**Scenario:** Body: contents list, then heading H. Caret at the start of H, Backspace. 5.5 asks for a join, but JoinParagraphs 'joins neighbours' and the two paragraphs have different parents. 5.5 excludes only tables. If the result goes into the FieldBlock, the next 'Update contents' deletes the heading text. The reverse case (P1, Wrapper[P2], P3; Backspace at the start of P2) can leave a Wrapper with no children. The edge rule in 6.5 does not name a Wrapper or FieldBlock as the next block either.

**Fix:** 5.2: JoinParagraphs requires the same parent. 5.5: treat container edges like table edges. A deletion across an edge removes contents without joining, Backspace or Delete at an edge only moves the caret, and a selection containing the whole container removes it. 6.5: add 'the start or end of a Wrapper or FieldBlock' to the cases where there is nothing to join.

### 8. Filling in a content control deletes it, and a removed data binding is never announced (docx)

**important**, section 6.1, 8.4

**Scenario:** Case B: the user selects the whole placeholder of an inline control and types. The ReplaceText covers the anchor's whole range, so 6.1 says 'Removed'. The control, its tag and its binding vanish without a message, although 8.4 says a wrapper is kept while any content remains. Case A: the user edits part of a bound control. The exporter removes w:dataBinding and reports Approximated, but 8.4 shows a save dialog only for Lost items.

**Fix:** 6.1: an InlineWrapper is removed only when its range is deleted without replacement text. Replacing the whole range keeps it around the new text, as its gravity (Before, After) already gives. 8.4: report a removed binding as Lost, so the existing once-per-document dialog appears.

### 9. Fields with a nested instruction or form data are damaged on save (model + docx)

**important**, section 4.6, 8.3

**Scenario:** { IF { PAGE } = 1 "First" "Other" } in a footer is a one-paragraph field, so it becomes Field with kind Unknown. FieldSpec.instruction is a plain string and cannot hold the inner field. The footer is rewritten from the model, so the condition stops working. A legacy checkbox (w:ffData in w:fldChar begin) loses its name, state and help, because Field has no UnknownProps. Nothing in the loss report covers either case.

**Fix:** 4.6 and 8.3: import as Field only when the instruction is plain text and there is no w:ffData. Otherwise, if the field has a result, use the existing paired opaque markers, also within one paragraph, with everything between begin and separate stored in the begin marker. If it has no visible result (FORMCHECKBOX), use one OpaqueInline so it is visible. The importer reports a Lost item for any element that no rule consumed.

### 10. Paste does not renew or check the references inside a slice (model + docx)

**important**, section 5.5, 4.6, 4.3

**Scenario:** 5.5 renews block IDs and covers only bookmarks, comments and opaque content. (a) Copy and paste a sentence with a footnote in one document: both NoteRefs name one story, so editing one note changes both. (b) Paste a paragraph with a custom style, list or note into another document: the ID does not exist, invariant 6 fails and Editor::run refuses the paste. (c) Copy one paragraph of a multi-paragraph field and paste it: a begin marker without an end, against 4.6. Copy the whole field: two copies share a pairId, so deleting one deletes the other's markers. (d) Paste a section break into a table cell: invariant 3 fails.

**Fix:** Add one 'prepare slice for target' step to 5.5. Copy note stories under new IDs. Add missing styles and numbering definitions, or map them to existing ones by name. Give complete marker groups a new pairId and drop incomplete ones. Remove section breaks outside the body, and note references where notes are not allowed.

### 11. Opaque content pasted into another story carries relationship IDs of the wrong part (docx)

**important**, section 5.5, 8.2, 8.4

**Scenario:** Copy a chart (OpaqueInline, r:id="rId8" from document.xml.rels) and paste it into the header of the same document, which 5.5 allows. The exporter writes rId8 into header1.xml, where it is missing or names another target. Relationship IDs are scoped to a part and 8.4 stores only the ID. Our importer has no rule that checks them, so verification passes. Hyperlink or SVG relationships inside an Image's original drawing XML have the same problem, because only the image's own relationship is patched.

**Fix:** 8.4: OpaqueXml and original drawing XML store, for each r:* attribute, the resolved relationship (type, target, mode). The writer reuses or adds a relationship in the part being written and rewrites the attribute. Verification checks that every r:* attribute in written parts resolves with the same type.

### 12. The temporary file of QSaveFile cannot be reopened for verification (docx)

**important**, section 8.1, 8.7

**Scenario:** 8.7 requires QSaveFile and also 'reopen the temporary file' before the rename. Rerun here on the installed Qt: open(ReadWrite) fails with 'Unsupported open mode', and fileName() returns the target. Reading that name before commit returned the OLD contents. commit() closes and renames in one call. An obvious implementation therefore verifies the old file and always passes.

**Fix:** 8.7: export to our own temporary file and verify that. Then stream its bytes into a QSaveFile, compare the hash with the verified one, check that the target has not changed on disk, and commit.

### 13. Section, settings and header changes start layout too late or not at all (layout)

**important**, section 7.9, 4.2

**Scenario:** Single-section document: changing the margins changes only Document.finalSection. Every block pointer is equal, so nothing is dirty. Section on pages 5 to 20: setting two columns changes only its last paragraph, which begins on page 20, so pages 5 to 19 stay in one column. DocSettings (odd and even headers) and edited header stories, which appear on many pages, have no start rule either. This is certain to occur in M3 page setup, but it is visible at once.

**Fix:** Add to 'What is dirty': compare the list of (section range, SectionProps, including finalSection). A changed, added or removed section makes its first block dirty, and the previous section's last page if the break type changed. A layout-relevant setting makes the whole document dirty. A changed header or footer story makes every page that uses it dirty.

### 14. IME commit ignores the replacement range (model)

**important**, section 10

**Scenario:** On macOS, hold 'e' and choose 'é'. The 'e' is already in the document, and the commit event carries a replacement start and length (QInputMethodEvent::setCommitString has replaceFrom and replaceLength). Section 10 runs one insertText on commit, so the text becomes 'eé'. Reconverting committed Japanese text would duplicate it the same way. The preview also does not say that it removes a selection. The exact event values on macOS were not tested.

**Fix:** Section 10: preview and commit use the same command, which replaces the event's replacement range, or else the selection, with the text in one transaction under the tracking rules. Add an IME test with a non-zero replacement length.

### 15. Typing in a table that spans pages is not shown in time, or leaves mixed column widths (layout)

**important**, section 7.7, 7.9, 7.10

**Scenario:** An autofit table covers pages 1 to 10; the user types on page 8. If the dirty block is the table (its pointer changed), layout starts on page 1. The 6 ms budget can end before page 8, and 7.10 shows 'pages not yet recomputed in their old form', so the letter is missing until the worker runs, 50 ms after typing stops. If the dirty block is the cell paragraph, layout starts on page 8 with new column widths while pages 1 to 7 keep the old ones. A document wrapped in one large content control has the first problem too. Requirement 5 names only a single long paragraph as an exception.

**Fix:** 7.9: the dirty test descends into tables and containers to the row or paragraph. Store the computed column widths with the table layout and recompute them after an edit. If they are equal, start at the page of the changed row. If they differ, the table is dirty from its first row, and the UI thread shows a provisional layout of the edited page that is not counted in cleanPages.

### 16. Resolving paragraph marks before rows leaves a paragraph split when a table goes away (model)

**important**, section 6.5

**Scenario:** 'abcd', tracking on, insert a table at offset 2: 'ab' with an inserted mark, inserted table T, 'cd'. Reject all: in step 3 the next block of 'ab' is still T, so the edge rule keeps the paragraph and makes its mark untracked. Step 4 removes T. Result: 'ab' / 'cd', so rejectAll == original fails. Accepting a tracked deletion from inside one paragraph, across a table, into the next fails the same way against the untracked delete.

**Fix:** Swap steps 3 and 4: resolve rows, cells and tables first, then paragraph marks from last to first. State in 5.5 that an untracked deletion containing a whole table joins the paragraphs on both sides if they have the same parent.

### 17. Removing or resizing rows and cells can break vertical merges, so the command fails (model)

**important**, section 4.3, 6.5, 5.1

**Scenario:** A merge starts in row 1 and continues in row 2; row 1 is a tracked deletion. Accept all removes row 1, and row 2 has a continuation with no cell above it (invariant 5). By 5.1 and 11, Editor::run returns an error, so Accept all does nothing for the whole document every time. A plain delete of row 1 fails the same way. Giving a removed cell's width to a neighbour that belongs to a merge breaks the equal-span rule. 4.3 also contradicts 5.1 and 11: it says validation after transactions runs only in debug and test builds.

**Fix:** Add one table repair function that every command removing or resizing rows or cells runs once at its end: a continuation with no matching cell above starts its own merge and keeps its content. The importer uses the same function. Change 4.3 to say that validation runs after every transaction in all builds, or name the cheap subset that release builds check.

### 18. Limits for hostile files are applied to our own output (docx)

**important**, section 8.6, 8.7

**Scenario:** Verification 'runs our importer' with its Limits, but no command enforces them while editing. Repetitive table XML exceeds the 200:1 limit after 16 MB: checked here, 18 MB of empty styled cells deflated 257:1. Such a document fails verification on every save, its recovery file cannot be opened, and the same file from Word is refused. A 33rd nested table or an inserted image over 256 MB also makes the document unsaveable. The user learns this only after the work is done.

**Fix:** Remove the ratio limit; the absolute limits (1 GB total, 128 MB per XML part, 256 MB per media part) already bound memory. Enforce nesting, column and media limits in the commands that insert such content, with a message at that moment.

### 19. A cantSplit row that does not fit below the repeated header has no valid result (layout)

**important**, section 7.7, 7.3

**Scenario:** The header row takes 40% of the body, so it repeats. The next row is cantSplit and takes 70%. It is not 'taller than a page', so it must move whole, but only 60% remains on each new page. If the repeated header counts as the 'one line, row part, or object' of the progress rule, pages holding only the header repeat without end. If it does not count, the row is forced on and its last 10% runs off the page. Tables ship in M3, but the termination tests start in M5.

**Fix:** 7.3: repeated header rows and carried notes do not count as progress for a table row. 7.7: on a new page, if a row does not fit in the height that is left, drop the repeated header for that page; if it still does not fit, split the row even if it is cantSplit. Test it in M3.

### 20. Content controls around table rows or cells have no place in the model (docx)

**important**, section 4.2, 8.3

**Scenario:** A repeating-section control is w:sdt around w:tr; a control can also wrap w:tc. 8.3 maps w:sdt only around blocks or inside a paragraph, Table.rows holds only Row, and Row.cells holds only Cell. The importer must drop the control or hide the rows. The spec names no mapping and no loss item.

**Fix:** Give Row and Cell an ordered list of Ref<OpaqueXml> shells. Neighbouring rows or cells with the same pointer are in one control, as Run.link already works. The writer regroups them.

### 21. The start rule misses content drawn on an earlier page than its dirty block (layout)

**important**, section 7.9, 7.5, 7.6

**Scenario:** (a) A float is pinned to page 3 while its paragraph P moved to page 4. The user deletes the image. P begins on page 4, so layout starts there and page 3 keeps the old image and its exclusion, unless P happens to be in page 4's first unbreakable group. (b) A line and its two-line note did not fit on page 3, so both are on page 4. The user shortens the note. The dirty block is in the note story on page 4, so page 3 is not tried again, although the line now fits there. Also, floatsAlreadyPlaced holds only BlockIds, so a second, unpinned float of the same paragraph is skipped.

**Fix:** 7.9: start at the earliest of the page where the dirty block begins, any page holding a float anchored in it, and, for a block in a note story, the start page found as if the paragraph with the reference were dirty. Key floatsAlreadyPlaced by (BlockId, object index).

### 22. SetAnchor and AnchorPatch cannot carry a bookmark name or an anchor's payload (model)

**important**, section 5.2, 5.4, 6.1

**Scenario:** Anchor is {id, kind, start, end}; names and payloads are in a second table inside AnchorTable. No step can give a new bookmark its name or rename it. Deleting a bookmark's text removes the anchor, and undo sets it to `before`, which has no name. Its cross-references then show the missing-target state and undo is not deeply equal. A content control loses its shell the same way.

**Fix:** SetAnchor and AnchorPatch hold an AnchorRecord{Anchor, Ref<AnchorPayload>}, with the name or XML in the payload. The flat vector of positions stays.

### 23. Splits and replacements give wrong or invalid anchors (model)

**important**, section 6.1

**Scenario:** Split: a paragraph is entirely one inline control. Press Home, then Enter. 'A split leaves it on the first half' puts the control on the empty first half and all its text outside. With tracking on, a split after 'Na' of 'Name', then reject, leaves the control covering only 'Na'. Replace: an OpaqueRange covers [3,5]; select it and type 'x' (one ReplaceText). With gravity After and Before the start maps to 4 and the end to 3, which invariant 4 forbids. The table says 'collapses to a point' but not to which one.

**Fix:** 6.1: a split at the start of an InlineWrapper moves it to the second half. A split strictly inside one, by Enter or by a multi-paragraph paste, becomes a line break. When a step replaces the whole range of an OpaqueRange, both ends map with gravity Before.

### 24. Renumbering a reused page can lose a line of body text (layout)

**important**, section 7.9, 7.8

**Scenario:** The header 'Long title ... Page N' fits one line for 99 and wraps to two for 100. A page inserted early makes old page 99 into page 100. The checkpoints matched, so later pages are reused and this page is laid out again. Its header is taller and pushes the body down (7.3), so the last body line does not fit. The next reused page starts after that line, so the line is on neither page. 'Page N of M' has the same risk.

**Fix:** 7.9: after laying out a reused page again, compare its end checkpoint with the start of the next reused page. If they differ, continue normal layout until the stop rule holds again.

### 25. Notes of a section that ends in a continuous break have no defined place (layout)

**important**, section 7.4, 7.5

**Scenario:** A one-column title section with footnote 1, a continuous break, then a two-column section with its own notes. Section 2 starts 'below the previous section on the same page'. If section 1's region reaches the page bottom, note 1 is there and nothing stops section 2's columns above it, so text overlaps the note. If the region shrinks to its content, which 7.4's balancing suggests, note 1 sits in the middle of the page. The spec does not choose, and both results are wrong.

**Fix:** 7.4: notes always sit at the page bottom. The column regions of a following continuous section end at the top of the notes already placed on the page. The balanced height limits body text only.

### 26. A float that reaches the note area has no usable result (layout)

**important**, section 7.5, 7.6

**Scenario:** A square-wrapped image as wide as column 1 sits at the page bottom, and a line in that column refers to a note. The exclusion applies to 'every region it touches', including NoteArea, so the note's line is 'moved below the exclusion', off the page. Rule 1 charged only the note's normal height, so the line was accepted. With a half-width image, a second note moves note 1 up beside the image, which changes its line breaks and its charged height. The one-pass argument in 7.5 then fails.

**Fix:** 7.5: notes never wrap. A note area uses the full column width and only the space below the lowest float in that region; if the minimum of rule 1 does not fit there, rules 2 and 5 apply. 7.6: a float that covers placed notes counts as covering placed lines, so the existing single restart handles it.

### 27. Rejecting Enter in a heading whose text was all inserted changes its style (model)

**important**, section 5.5, 6.4, 6.5

**Scenario:** The original is one empty Heading 1. With tracking on, type 'x' and press Enter. The new second paragraph takes the `next` style, Normal, and keeps the original mark. Reject all: step 2 removes 'x'. In step 3 the first paragraph is empty, so 5.5 takes the second one's properties. The result is an empty Normal paragraph, and rejectAll == original fails.

**Fix:** 6.4: when a tracked Enter gives the second half other properties, record propsChange{me, old = original properties} on the half that keeps the original mark. Rejecting the inserted mark also restores that record, even if the filter names only insertions, and accepting it drops the record.

### 28. BreakState has no stated value for a finished cell (layout)

**minor**, section 7.3, 7.7

**Scenario:** Cell A has 3 lines and cell B has 80. On page 1, A returns Done and B returns Split. TableBreak.cells needs a value for A, but the spec defines none. If it is monostate, which as `from` means 'start at the beginning', A's 3 lines are drawn again on every continuation page. Existing types can express the right value, and the first test would show the error.

**Fix:** 7.3: monostate means 'not started'; a finished cell is ContainerBreak{child = number of children, inner = null} and flows as empty. Add a golden test with one short and one page-long cell.

### 29. Page-number convergence can have two valid results, so the oracle test can fail without a bug (layout)

**minor**, section 7.8, 13

**Scenario:** A PageRef on page 9 points to a bookmark near the bottom of the same page. '9' keeps the bookmark on page 9; '10' wraps to one more line and pushes it to page 10. Both are stable. Insert a line above, then undo: the field starts from '10' and stays there, while a full layout from the cached '9' ends at '9'. The oracle ('equals a full layout from scratch') fails.

**Fix:** 7.8: state that either stable result is valid. 13: the oracle's full layout starts from the same field values as the incremental run.

## Rejected

- **No whole finding was rejected** Each of the 30 reviewer findings names a real gap or contradiction in the text of the spec. The entries below reject single claims or fixes inside confirmed findings.
- **Part of docx 'limits' finding: a 20 MB white BMP always fails verification** Not certain. 8.2 only says new parts are written for new images and does not say that they are deflated; a stored entry has ratio 1:1. The table XML case is enough to confirm the finding.
- **Part of docx 'limits' fix: offer to save anyway when verification fails on a limit** It would produce a file, and a recovery entry, that this app then refuses to open. Removing the ratio limit and checking the other limits in the commands covers the named cases.
- **Part of docx 'modified flag' fix: always keep a recovery entry that is newer than the saved snapshot** Applied to a normal close, it would offer recovery of changes the user chose to discard, against 8.7. It is right only after a successful save, and the merged fix is limited to that.
- **Part of layout 'float and notes' fix: move the float up, or to the next page** Not needed, and it contradicts 7.6, where a float is pinned to its page after one restart. Counting covered notes as covered lines uses the existing restart.
- **Severity 'critical' for the section-change and table-resolution findings** Both are certain or likely, but the wrong result is visible at once, can be repaired, and does not silently lose document content. Both are ranked important.

## Fixes that interact

- Joins at container edges: the model reviewer joins by document order and keeps the result in the first paragraph's container; the docx reviewer forbids joins across an edge. Choose no join. The other rule pulls a heading into the contents list, where the next update deletes it. The model reviewer offered no join as an alternative.
- Fields with nested instructions: the model reviewer wants one OpaqueInline for the whole field, the docx reviewer wants paired markers. The merged rule uses paired markers if the field has a result, so the text stays readable and editable, and OpaqueInline only if there is no visible result.
- Replacing an anchor's whole range: the model fix maps both ends with gravity Before for every anchor, which would put new text outside a content control. The docx fix keeps the control around the new text. Limit 'both ends Before' to OpaqueRange and keep Before/After for InlineWrapper.
- Provisional layout of the edited page (table finding) against cleanPages (stale pages finding): cleanPages is a count of clean pages from the start, so page 8 cannot be clean while pages 1 to 7 are not. The provisional page must be for display only, never a reuse source or part of cleanPages.
- Paired markers are now also used inside one paragraph, so copying part of a paragraph often cuts a marker group. The paste rule 'drop incomplete groups, renew complete ones' must be adopted together with the field rule.
- The line break for Enter inside an inline control must also apply to multi-paragraph paste. Otherwise the 'prepare slice' step still splits the control.
- Table repair appears in the importer fix (orphan vMerge) and in the row-deletion fix. Use one function. After steps 3 and 4 of 6.5 are swapped, run it at the end of the row and cell step, before paragraph marks are joined.
- Notes at the page bottom (continuous sections) and notes only below the lowest float both set the note area. State one rule: its bottom is the page bottom or the top of notes already placed by an earlier section, and its top may not go above the lowest float in that column.
- The propsChange record on a tracked Enter makes one user action look like two changes (an insertion and a formatting change), against the grouping in 6.3. Because both share one RevisionInfo, the Changes list should show them as one entry and resolve them together.
