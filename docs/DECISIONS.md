# Decisions

Newest last. Each entry: what, and why. The settled decisions in the build brief are not repeated here.

| Date | Decision | Reason |
|---|---|---|
| 2026-12-21 | Qt from Homebrew `qtbase` and `qtsvg`, not the full `qt` package | Only Widgets, PrintSupport and Svg are needed |
| 2026-12-21 | `clang-format` and `clang-tidy` from Homebrew LLVM by full path; Apple clang stays the compiler | Avoids changing the system toolchain |
| 2026-12-21 | Agents use a tool allowlist without `Agent` | They cannot spawn more agents |
| 2026-12-21 | Text is UTF-16; positions are (block ID, UTF-16 offset); inline objects take one U+FFFC | Matches Qt shaping indexes, so no index translation |
| 2026-12-21 | utf8proc in core for grapheme clusters, case folding and categories (proposal) | Small, MIT, no Qt; ICU is far larger |
| 2026-12-21 | Lengths are 64-bit EMU everywhere | Every docx length in twips, half-points or EMU is exact |
| 2026-12-21 | The document is an immutable, structurally shared tree | Cheap snapshots; pointer equality gives the layout cache key and dirty test |
| 2026-12-21 | Undo applies inverse steps that hold the old nodes; anchors are restored from before/after records in each step, not by mapping | A mapping cannot restore positions inside deleted text |
| 2026-12-21 | Footnote references and cross-references are inline objects; only ranges (comments, bookmarks, wrappers) are anchors | They occupy a place in the text, so they move with it by construction |
| 2026-12-21 | Tracked changes are attributes on runs, paragraph marks, rows and cells; property changes keep the complete old properties | Matches docx and moves with content |
| 2026-12-21 | Imported tracked moves are kept and resolved as pairs; the app creates none (proposal) | The brief asks only for insertions, deletions and formatting changes |
| 2026-12-21 | Own line breaker over cluster data from `TextShaper`; Qt supplies shaping and break opportunities | Wrapping and footnote decisions belong in layout; depends on the shaping experiment |
| 2026-12-21 | Incremental layout restarts from page checkpoints and stops when a checkpoint matches an old page | Floats and notes make block heights depend on the page |
| 2026-12-21 | A line is charged with its footnotes and never retried; a float restarts a page at most once and is then pinned | Guarantees that layout terminates |
| 2026-12-21 | Displayed field values are derived data, never written to the model by layout | Refreshing page numbers creates no undo steps and no unsaved changes |
| 2026-12-21 | docx: known parts are rewritten from the model, unknown parts copied byte for byte, unknown elements and properties kept in the model | One write path; copying untouched paragraphs verbatim would add a second one |
| 2026-12-21 | The docx reader and writer cover all model features in M4, before their UI exists | Otherwise tracked or commented text would be hidden or lost until M5 to M7 |
| 2026-12-21 | Every docx save is verified by re-importing the temporary file before it replaces the target (proposal) | Catches writer bugs before they reach the user's file |
| 2026-12-21 | `.docm`, Strict Open XML and encrypted files are refused with a message (proposal) | Macros are out of scope; Strict uses other namespaces throughout |
| 2026-12-21 | Dependency rules are enforced by a link allow-list and an include scan, both tested | Homebrew's shared include folder contains Qt headers, so linking rules alone can be bypassed |
| 2026-12-21 | No HTML paste and no clickable PDF links in 1.0 (proposal, open question) | Each needs a large addition; `QPdfWriter` in Qt 6.12.1 has no public link function |
| 2026-12-21 | Keep Qt shaping behind `TextShaper`, with the usage rules in SPEC 7.2; no HarfBuzz stack | The shaping experiment passed: exact breaks, correct carets, 0 pixels different from Qt's own drawing |
| 2026-12-21 | `.docx` known parts are regenerated from the model with opaque nodes; other parts are copied without recompressing | The preservation experiment passed: one word was the only difference in canonical XML |
| 2026-12-21 | Never use LibreOffice's plain-text export in tests; use ODT or PDF, with time and file-size caps | On the experiment's fixture it wrote a 4 GB temporary file and did not finish, for the unedited input too |
| 2026-12-21 | Modified means the current state ID differs from the saved one; IDs are never reused | An index into the history can match a different document after undo |
| 2026-12-21 | No join crosses the edge of a cell, content control or contents list | A heading pulled into a contents list would vanish at the next update |
| 2026-12-21 | Fields are atomic only with a plain instruction and no form data; otherwise paired markers around an editable result | Nested instructions and form data survive a save |
| 2026-12-21 | Common rule-breaking `.docx` files are repaired on import and reported, not refused | Valid Word files must open |
| 2026-12-21 | Anchor changes carry the whole record, payload included; comment threads without an anchor stay in the table but are not shown or exported | Undo restores names and threads exactly |
| 2026-12-21 | Accept and reject resolve rows and tables before paragraph marks; one shared function repairs merged cells | Paragraphs around a removed table must join again |
| 2026-12-21 | Release builds validate the touched nodes after every transaction, not the whole document | Full validation on every keystroke is too slow for long documents |
| 2026-12-21 | Incremental layout compares against, and reuses pages of, the last complete layout only | Partial results would mix pages of two documents |
| 2026-12-21 | Footnotes never wrap; a later section's notes stand above an earlier section's on the same page | Keeps page filling to one pass |
| 2026-12-21 | Saves are exported to our own temporary file, verified, then streamed into `QSaveFile` | `QSaveFile` cannot be read back before it replaces the target |
| 2026-12-21 | No compression-ratio limit for opened files; nesting, column and image limits are also enforced while editing | Large real tables exceed any useful ratio, and a document must never become unsaveable unnoticed |
| 2026-12-21 | Relationships in opaque content are stored resolved and rewritten for the part being written | Relationship IDs are valid in one part only |
| 2026-12-21 | Rejected review claims and their reasons are in `docs/reviews/design-review.md` | One place for them |
| 2026-12-21 | The app is named Editions; the executable is `editions` | Ethan's choice |
| 2026-12-21 | Plan approved by Ethan for M0 to M8. Public repository `EthanKRose/Editions` approved, planning docs included | Approval gate |
| 2026-12-21 | In 1.0, text pasted from browsers loses its formatting, and links in exported PDFs are not clickable | Accepted by Ethan. No HTML reader; Qt's PDF writer has no link function |
| 2026-12-21 | Bundle US and UK English dictionaries only. Hunspell and the UK dictionary (LGPL) stay separate, replaceable files | Accepted by Ethan |
| 2026-12-21 | macOS bundle identifier `io.github.ethankrose.editions` | Matches the GitHub account, needs no domain. It must not change after release, because macOS keys user data on it |
| 2026-12-21 | CI installs Qt with aqtinstall at a fixed commit (release 3.3.0 cannot install Qt 6.12 for Windows), but its Python dependencies are not pinned by hash | CI has a read-only token, no secrets, and publishes nothing. Revisit in M4, before CI builds installers |
| 2026-12-21 | Quit uses `QApplication::quit`, not the window's `close()` | Closing one window would leave the app running once two documents are open. In Qt 6 every window still gets a close event and can refuse |
| 2026-12-21 | Text typed between two touching inline content controls goes into the first one; crossing controls are invalid | Both would otherwise grow over the same text, which XML cannot express |
| 2026-12-21 | Every struct that is written back from the model has `UnknownProps`, and `Story` keeps its docx note ID or part name | The exporter needs both to return a file with unknown content intact (SPEC 8.2, 8.4) |
| 2026-12-21 | Indents of a list level lose to the style that names the list, but win over styles when the paragraph names it | This is how Word is known to behave; the order in the docx standard's text gives other indents. Check with real files in M4 |
| 2026-12-22 | A position at the edge of a replaced range stays at that edge | Replacing the first word of a bookmark or a content control then keeps the new word inside it |
| 2026-12-22 | No parent map for blocks; finding a block walks the tree | Measured at under 0.1 ms in a very large document, and there is no second structure to keep in step or roll back |
| 2026-12-22 | Undo and redo have their own step functions that never map anchors | Mapping through an inverse could move an anchor that the original step had not touched (SPEC 5.4) |
| 2026-12-22 | Losing a whole range is decided by comparing an anchor before and after each step | A paragraph break is content too; the mapping's `deleted` does not report it |
| 2026-12-22 | "Accept all equals the untracked edit" does not cover anchor ranges after a replacement | New text goes after the deleted text when tracking is on, so a bookmark that ends there does not take it in. Text, structure and formatting must still be equal |
| 2026-12-22 | Enter and Backspace leave a list as Word and Google Docs do; a paragraph style resets direct paragraph formatting | Users expect both; the spec was silent |
| 2026-12-22 | Bold and other text formatting continue after Enter; the look of a link or note reference does not spread to text typed after it | Users expect both; taking the look of the character before would have made text after a footnote superscript |
| 2026-12-22 | Enter in an empty nested list item moves it up one level; Select All and Delete always empties the document; Backspace never removes a hidden field marker; typed text takes the look of the first replaced character | Review of M1.8a: the earlier rules would have surprised users or removed fields nobody could see |
| 2026-12-22 | A whole copied paragraph continues the line it is pasted into; fields become text in another document | Users expect the first from other editors; the raw XML of a field can hold deleted text and author names that nobody meant to copy |
| 2026-12-22 | Pasting thousands of bookmarks, notes or comments at once stays slow for now | 5,000 take about 0.4 to 1 s and 20,000 comments about 15 s, once per paste. A step that sets many at once is the known fix; look again with import (M4) and performance (M8) |
| 2026-12-22 | Table commands touch the smallest rectangle around the two end cells, each with its whole merge; "left" and "right" are as seen, also from right to left; new tables get direct 0.5 pt borders; more than 100,000 new cells at once are refused | The spec was silent. The default document has no table style with borders, and rows have no limit of their own |
| 2026-12-22 | Rejecting a tracked property change keeps the current table structure and widths | Review of M1.9: restoring an old merge after a row was deleted would hide the text of a cell under an unrelated one |
| 2026-12-22 | With the caret in one cell, one row or column is inserted, also in a merged cell; deleting there removes all rows or columns the cell covers | A caret in a title across four columns would otherwise add four |
| 2026-12-22 | With tracking on, Enter always records what it changed, and Backspace that takes it back restores the paragraph from before, with later formatting of the new paragraph going too | Working out from dates and equal properties what Enter had changed undid a style set by hand. The two are one change, so they go together; Undo gives the formatting back |
| 2026-12-22 | Tracked deletion of 9,000 paragraphs may take 0.3 s, and 8,000 paragraphs of my own text with a bookmark in each 0.8 s | Each needs steps of its own. Rare, and typing takes 0.04 ms. A step for many paragraphs at once is the known fix, to look at in M4 or M8 |
| 2026-12-22 | With tracking on, a paste leaves out content controls, contents lists and unknown blocks, pastes the text in the first two, and tells the user | docx has no mark that says who inserted them, so rejecting the paste could not remove them |
| 2026-12-22 | Unmarked text in a row or cell that I inserted goes with it for real, without a record | The row or cell is mine, and rejecting it would remove the text too. Undo restores it |
| 2026-12-22 | Rejecting a column deletion also frees wider cells that reach over that column | Such a cell may be marked because two people deleted one of its columns each. Accepting one deletion and rejecting the other would otherwise remove its text although a column of it stays |
| 2026-12-22 | Rejecting 10,000 insertions with 5,000 bookmarks behind them may take 0.25 s | Each bookmark is set in a step of its own, as with large pastes, and the same new step would fix both; look again in M4 and M8 |
| 2026-12-22 | Accepting two authors' changes one after the other may leave one empty paragraph that accepting all at once removes | A paragraph whose end cannot join stays if it still holds deleted text at that moment, as SPEC 6.5 says. No text differs, and removing it later would mean remembering why it stayed |
| 2026-12-22 | Formatting one paragraph with 8,000 fields may take 0.2 s | Each field gets a step of its own. Real paragraphs hold a few. The bulk steps to look at in M4 and M8 would help here too |
| 2026-12-22 | The app shapes all text with the default `QLocale` set to C, and ignores the language of the text | Qt takes the language from that locale, so one document broke lines differently for two users. Letter forms of single languages are on the roadmap |
| 2026-12-23 | Text is shaped with Qt, not with HarfBuzz directly | The shaping tests give the same glyphs, breaks and positions on macOS, Windows (FreeType and DirectWrite) and Linux in CI. The interface stays, so a change later touches one class |
| 2026-12-23 | Superscript and subscript are shaped at two thirds of the size; the font is chosen by script as in docx; text typed where hidden text is takes the look of what is visible before it | The spec was silent. To compare with Word in M4 |
| 2026-12-23 | Page number fields move from M2 to M3 | Nobody can insert or see one before headers and footers exist. No exit criterion of M2 needs them |
| 2026-12-23 | Lines: spaces at a line end hang; the hanging indent is a tab stop; justification acts behind the last tab; "at least" and "exactly" change the space above a line; the paragraph mark counts for the last line. Pages: space before is dropped at the top of a page, but not behind a page or section break; space after needs no room at the bottom; a section without a usable size is 612 x 792 pt | The spec was silent. To compare with Word in M4 |
| 2026-12-23 | No provisional page (SPEC 7.10) | A key takes 0.2 ms on 98 pages. Laying out up to the edited page is simpler and never shows a page that does not fit its neighbours |
| 2026-12-23 | Indents leave half an inch for text, or a quarter of a region narrower than two inches; the end indent gives way first | Text off the page cannot be read |
| 2026-12-23 | At a paragraph's end, left and right follow the direction of that paragraph | Left leads on in right-to-left text. Remembering the direction of travel would make a key depend on the one before it |
| 2026-12-23 | Tab types a tab, also with a selection; a format is shown as on only if all selected text has it, and pressing it on mixed text sets it everywhere | As in Word |
| 2026-12-23 | Align Left and Align Right mean the side of the page, also in right-to-left paragraphs | The names say so, and Word does it. The file stores start and end |
| 2026-12-23 | A pasted text has at most 2 million characters, 200,000 in one paragraph, and 200,000 paragraphs | 4 million Chinese characters in one paragraph froze the window for 6 s, and again at each key |
| 2026-12-23 | In pasted text, CR, LF, CRLF, NEL, FF and U+2029 end a paragraph; VT and U+2028 break a line; characters that are not allowed become U+FFFD | Nothing is dropped silently |
| 2026-12-23 | The app sets `QT_MAX_CACHED_GLYPH_SIZE=256` on macOS | Qt draws letters over 64 pixels as outlines, which is slow at high zoom on Retina. The variable is not documented: check it at each Qt update |
| 2026-12-23 | The official times come from the M4 MacBook Air on which Editions is built | The brief names an M3 Pro, which is not at hand. A slower Mac could miss the tightest row, Enter at 400% zoom (14.6 of 16 ms) |
| 2026-12-23 | Find ignores case by the full folding of Unicode, without rules for a language: `ß` finds `ss`, Turkish dotted and dotless i stay different | One result everywhere. With case ignored, a match that already reads like the new text is left alone |
| 2026-12-23 | A new section starts on a new page, with the same properties and headers, and its page numbers go on | As Word does for "Next page", its most common break |
| 2026-12-23 | Styles may follow each other in a circle through `next`; only `basedOn` may not | Word allows it, so its files can have it, and nothing walks along `next` |
| 2026-12-23 | Limits: 64 styles based on one another, 20,000,000 characters put in by one Replace All | Opened files and replacements must not take all memory |
| 2026-12-23 | New documents kern text from 1 point on | Current versions of Word name a kerning limit in their own defaults, and text looks better |
| 2026-12-23 | Small capitals are drawn at 80% of the size | LibreOffice does it so; Word's factor is not documented. Compare in M4 |
| 2026-12-23 | Some borders are drawn plainer: Thick is one line, Double and Triple have equal lines and gaps, corners of patterns are not aligned | Few cases in the painter; nobody has missed them yet |
| 2026-12-23 | A selection between two cells of a table acts on whole cells, and Delete empties them but leaves the table | What is changed must be what the screen shows as selected; Word does the same |
| 2026-12-23 | With changes pending, text in a section whose own break is marked as deleted may show no header | Which headers a section has is not tracked. Taking the header over at once would make rejecting inexact. Look at it again in M6 |
| 2026-12-23 | A reference to a page whose target is missing shows its saved text in the look of an error, or "Missing reference" | Nothing disappears without a sign |
| 2026-12-23 | These page fields show their saved text: a target in a header or note, a switch we do not support, a locked or deleted field | A saved number is better than a wrong one |
| 2026-12-23 | The space above the body counts as header and that below as footer, also where a page has none | So a double click there can start one (M3.9) |
| 2026-12-23 | The app sets `QT_NO_GUI_THREADPOOL` | Qt splits large pictures over threads of its own, which our thread check cannot follow and which take cores from typing; decoding took no longer without. The variable is not documented: check it at each Qt update |
| 2026-12-23 | If a program offers text and a picture, paste takes the text; copied files go before both | A spreadsheet offers both, and its text is what is wanted; Finder offers the names of files as text |
| 2026-12-24 | At most 100 scans of a JPEG are read | Programs write about ten; a small file with 10,000 took 6 s |
| 2026-12-24 | Typing in the find bar moves no selection; Enter goes to the next match. Replace without a selected match goes to the next one | Nothing is changed that the user has not seen |
| 2026-12-24 | Replace All also changes matches in footnotes, which are not shown before M5; the bar says how many are not shown | A partial replacement would be found out too late |
| 2026-12-24 | The icons are drawn by our own code | No license to keep track of, sharp at each scale, and right in light and dark mode |
| 2026-12-23 | Shift does nothing while a picture is resized | What Word does could not be checked |
| 2026-12-23 | Two times stay over the 16 ms for now: some keys in a fitted table of 1,600 rows, and keys at 400% zoom | They are rare and exceed it by a few ms; a real cure is a larger change to painting or threads. M8 decides, with measurements in a real window |
| 2026-12-24 | Copied cells fill the cells of a table one by one, and the target keeps its own properties | A table inside a cell is rarely what is wanted |
| 2026-12-24 | Table and page commands use F2, F4, F5, F8 and F9, with Shift and Ctrl for their relatives | The letters are taken; most Mac keyboards need fn for them, and all are in the menus |
| 2026-12-24 | A linked header is edited where it is; only switching off "same as before" makes a copy | An edit must not cut the link unnoticed |
| 2026-12-24 | "Whole document" in the page setup gives all sections only the fields that were touched | Sections keep their other differences |
| 2026-12-24 | The leak that Qt's PNG writer has when it is stopped is excused, only in the sanitizer build and only around that write | It is in Qt, about 8 KB, and only when a window closes during a paste |
| 2026-12-24 | Decrease Indent and Clear Formatting stay enabled when there is nothing to do | Whether a long selection has formatting is known only after reading all of it; other editors do the same |
| 2026-12-24 | In the page setup a touched direction turns each section by its own size, also for the whole document | All sections would otherwise get the size of one of them |
| 2026-12-24 | `findNode()` remembers for each thread where the last search in a long list ended, and looks there first | Without it, formatting 100,000 paragraphs took 8 s. As a parameter it would go through every step and command, and a new one could forget it. The ID is checked, so it changes no result |
| 2026-12-24 | An anchor mark for tracked pastes waits for M6 | It changes the model and SPEC 6, and tracking cannot be turned on before |
| 2026-12-24 | Each part of a package is unpacked once on opening, to check it, and again when it is used | One place for the limits; later reads are const and safe on any thread |
| 2026-12-24 | Our own ZIP writer, about 60 lines | The one of miniz goes back in the file, which a `ByteSink` cannot |
| 2026-12-24 | miniz reads a file through a function of ours | Its own reading from memory has undefined behaviour on damaged files |
| 2026-12-24 | An XML part holds at most 5 million nodes, attributes included, not 10 million elements | A tiny file could take 2.5 GB. Now about 0.5 GB by estimate, and real files reach the 128 MB of a part first |
| 2026-12-24 | With tracking off, and when changes are accepted, a section always keeps the header it showed. Narrows the decision of 2026-12-23 to tracked deletions | Files with tracked changes can be opened from M4 on, and an ordinary Backspace lost a header. Only a tracked deletion must stay exact for rejecting. Accepting some changes and rejecting the rest can therefore keep a header that rejecting all gives up |
| 2026-12-24 | The thread check leaves out what QtCore copies itself (`tests/tsan.supp`) | Qt is not built for it, so it reports Qt's locked event queue |
| 2026-12-24 | A written file is checked before the user is asked about losses | A question about a file that would be refused anyway helps nobody |
| 2026-12-24 | A target that is gone is written again without a question; if its folder is gone, saving fails and offers another place. A changed time with the same content is no change | Nothing is replaced in either case |
| 2026-12-24 | A file is open in one window only; saving another document or a PDF over it is refused | Two windows would overwrite each other |
| 2026-12-24 | Printing runs in the thread of the window, page by page with Cancel; the PDF export on the worker | Printer drivers behind `QPrinter` are not safe on other threads |
| 2026-12-24 | Another paper chosen in the print dialog takes all pages, made smaller to fit; else each page has its own | Mixed sizes on one chosen paper would be cut off |
| 2026-12-24 | A second start does not hand its files to the app that runs, except on macOS, where the system does it | It needs QtNetwork or code for each system |
| 2026-12-24 | A `.docx` above a limit is refused, not cut short | A document that is cut looks whole |
| 2026-12-24 | The .docx reader takes what it understands out of an element; what is left is kept or reported | So a gap in the reader cannot be silent |
| 2026-12-25 | Quit closes the changed windows one by one as they agree; Cancel at one keeps it and those not asked yet | Asking inside the close event let the app end around the question and lose text |
| 2026-12-25 | A file that changes while it is opened is read again, at most three times | What was read could be of two versions, and a later save would replace the other one without a question |
| 2026-12-24 | One budget for all that the reader makes for kept content | One long name in a file can belong to any number of things: a few KB took all memory |
| 2026-12-24 | The form of a field is decided before the story is read; one with changes inside becomes markers | It depends on how the field ends, and a `Field` has one mark |
| 2026-12-24 | Widow control is on if nothing sets it | So says the format, and Word writes nothing |
| 2026-12-25 | The time and the last author of a file come from the caller of the writer | The same input gives the same file |
| 2026-12-25 | Every object but a page or column break gets a run of its own | LibreOffice takes a note reference that shares a run with text for a custom mark |
| 2026-12-25 | A picture is matched with an original part by size and CRC; PNG and JPEG are not packed again | Unchanged pictures keep part, name and bytes. Packing 100 pages with photos took 2.1 s, now 0.33 s |
| 2026-12-25 | The recovery note holds the hash of its document; a document without a fitting note is opened all the same | A crash between the two files must not cost the text |
| 2026-12-25 | Autosave leaves the undo step of what is being typed open, and writes again at once after a save with later changes | A step every 15 s would cut words; the copy must know the new file |
| 2026-12-25 | Discard in the recovery dialog does not ask again and is never the default | One question is enough; Enter opens |
| 2026-12-25 | The shipped app has no switch that moves its folders; the kill test starts the same code with its own tools | Nobody can lose the recovery folder by accident |
| 2026-12-28 | Linux gets a Debian package, no AppImage | The program at the start of an AppImage has a patched libfuse (LGPL) linked in; we would owe its source. Costs: other distributions build from source |
| 2026-12-28 | The Windows installer installs for one user | No administrator needed. Microsoft's runtime DLLs lie beside the program for the same reason |
| 2026-12-28 | CI installs Qt with a script of its own | The action it used takes Python packages without a pin. Ours are pinned by SHA-256 and at least four weeks old |
| 2026-12-28 | Only `qtbase` of Qt is installed in CI | Nothing else is used, so nothing else gets into the packages |
| 2026-12-28 | Without a known format or ending, Save asks for a place | Nothing is ever written as `.docx` into a file with another ending |
| 2026-12-28 | Markdown gets one normal form at a save | Two forms of the same text need no memory of the file. Costs: `*a*` becomes `_a_`, reference links become inline |
| 2026-12-28 | What only Markdown can hold is kept with the form of the file, not in the document | The model stays that of `.docx`. It is dropped, and told, when another format is saved |
| 2026-12-28 | An empty paragraph stands between two neighbouring blocks of code of a Markdown file | They would become one at a save. Who deletes it joins them |
| 2026-12-28 | RTF on the clipboard is made when another program asks for it | Copying takes no longer than before |
| 2026-12-28 | RTF comes before a picture in a paste | Word offers a picture of its text as well |
| 2026-12-28 | No tables for East Asian code pages in the RTF reader | Large, and nearly all programs write `\u` too. Costs: such characters of old files are lost, which is told |
| 2026-12-28 | The parts of a deleted chart, SmartArt drawing or embedded object go from the saved `.docx` file | A person's deleted data must not stay in a file they pass on. Custom XML stays, since other content can be bound to it |
| 2026-12-29 | A footnote is removed with its last reference, not kept unseen | Nothing in the document is out of sight, and files do not grow; undo is a step like any other |
| 2026-12-29 | Merging refuses cells whose first one is tracked when others are not | Otherwise accepting or rejecting that cell later would take their text along |
| 2026-12-29 | Columns, merged cells and the layout of pictures are not tracked | `.docx` has no reliable record for them |
| 2026-12-29 | Deleting the first row of a merged cell moves its content to the next row of the cell | Text that the user has not selected must not go. The same when a tracked deletion is accepted |
| 2026-12-28 | A page of the earlier layout is reused with all its columns or not at all | One kind of checkpoint; balancing a page again costs little |
| 2026-12-28 | The empty page before an even or odd section has no header or footer | So does Word, as far as we know; not compared |
| 2026-12-28 | Side margins of a continuous section count at once, those above and below on its next page | As in Word, as far as we know; not compared |
| 2026-12-28 | The line between columns is a border line of the page | Painter, PDF and print need nothing new |
| 2026-12-29 | Footnotes of several sections on a page stand in reading order | As a reader expects. The earlier ones move up, which takes no room from columns that are filled |
| 2026-12-29 | A line with notes waits while notes before it are left | The notes that a page leaves are then of one line at most, so a checkpoint stays small. Costs some empty room when many long notes follow one another |
| 2026-12-29 | Editions draws its own line above the notes; another separator of the file is kept and told | Nearly all files have the plain line |
| 2026-12-29 | The number in front of a note is no text of it | It cannot be deleted or edited by mistake, and always fits its reference |
| 2026-12-29 | A merged cell that goes over a page break is not moved whole to the next page, even if it would fit there; only its rows move | As with long rows, no large gap at the end of a page. `cantSplit` still holds for each row |
| 2026-12-29 | A header row that is merged with the rows below it repeats alone, with all of its text | Else a header would stop repeating because of one merged cell |
| 2026-12-29 | The column break is Ctrl+Shift+Return, the section break of the next page Shift+F11 | Word's key for the column break; Ctrl+Alt+Return is AltGr+Return on Windows |
| 2026-12-29 | Merge Cells is Shift+F7 | Ctrl+F7 shows windows on KDE |
| 2026-12-29 | Insert Footnote is Ctrl+Alt+F; where AltGr+F types a character, the character wins | Word's key; the key event carries the text |
| 2026-12-29 | Merge and split are greyed by the selection's shape only | Asking the whole command at every move of the caret costs; the rest is told when tried |
| 2026-12-29 | Tight and through wrapping are offered only for a picture that has them | Without an outline of the picture they look like square |
| 2026-12-30 | Inside and outside place a picture left and right on every page | A page then does not depend on whether its number is odd, so pages can be reused after an edit |
| 2026-12-30 | Rows of a table go below a picture, not beside it | A narrower table would need other columns on each page. Word goes around with tables only if they float, which comes later |
| 2026-12-30 | A picture that leaves no room for text has its page alone | The text always goes on, whatever sizes a file has |
| 2026-12-30 | Text goes around 200 pictures of a page or a cell, and over more | Bounds the time for files made to be slow |
| 2026-12-30 | Balancing columns does not move pictures again | Each trial would need restarts of its own |
| 2026-12-30 | A picture that gets text around it stays where it was in its line | Else it would jump to the start of the paragraph |
| 2026-12-30 | A click on a line over a picture behind the text is one in the text, also beside its letters | Text is written there, and the caret must get to the end of each line. The picture is selected where no line is, or with Ctrl (Command); Word needs another tool for it |
| 2026-12-30 | Of merged rows whose first notes find no room, only the first line is placed | Before, all rows were, and their notes came pages later |
| 2026-12-30 | A picture dragged to another page moves in the text by cut and paste, untracked | No command gives a new place in the text; like its other changes it is not tracked, and one that a tracked change holds stays put, or the change would be accepted |
| 2026-12-30 | Presses of the arrow keys are joined by the editor: a transaction names the state it may join (`Transaction::joins`) | Undoing the last step and making it again from the canvas lost edits, as the canvas cannot know what the last step is |
| 2026-12-30 | While Shift and arrows are selecting, they do not move a picture; plain arrows do, as do all arrows after a click | The anchor of a picture at the start of a paragraph is in the way of selecting text, which is common in files from Word |
| 2026-12-30 | A moved picture is laid out on a copy before the change is made, and its offsets corrected | Beside other pictures the paragraph moves with it. Some places no offset reaches, where the paragraph jumps by a line |
