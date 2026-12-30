# Editions: design specification

Status: draft, for approval by the owner. The authority above this file is the owner's build brief.

**Reading guide.** Text marked **(P)** is a proposal: a choice the owner did not make, with its reason. Everything else follows from the brief or from facts about the formats and libraries. M0 to M8 are the milestones in section 2. C++ blocks are interface sketches: names and ownership are binding, details may grow.

## 1. Goals and non-goals

Goals, in priority order:

1. Never lose or damage a user's document.
2. A code base that reads well: small modules, enforced dependencies, one mechanism per problem.
3. The 1.0 feature list in section 2, on macOS, Windows and Linux.
4. Performance targets: keystroke to painted frame p95 < 16 ms, first page < 2 s, no scroll frame > 33 ms (Release, Ethan's Mac, generated 100-page document with images and tables). The brief names an M3 Pro; the Mac that is there, and gives the official numbers, is an M4 MacBook Air.

Non-goals for 1.0:

- Everything in `docs/ROADMAP.md`: collaboration, macros, mail merge, equation editing, bibliographies, `.doc`, cloud, mobile.
- Matching Word's line and page breaks exactly. We follow Word's documented rules, not its undocumented ones.
- Editing text boxes, shapes, charts, SmartArt, equations, endnotes. They are preserved and shown as placeholders (section 8.4).
- Creating tracked moves (6.6). Hyphenation, vertical text, line numbering, page borders: preserved in the file, not rendered.

## 2. Features and milestones

| Feature | Milestone | Must exist in the M1 model |
|---|---|---|
| Build, CI, dependency rules, empty window, test harness | M0 | |
| Document tree, styles, numbering, transactions, undo, anchors, revision attributes | M1 | all of it |
| Shaping, line breaking, pagination, canvas, caret, selection, IME, zoom, in-app and plain-text clipboard | M2 | positions, graphemes |
| Character and paragraph formatting, named styles, lists, tab stops, find and replace, images (inline), simple tables, headers, footers, page numbers, page setup | M3 | properties, stories, `Field`, table nodes, section properties |
| `.docx`, PDF, Markdown, RTF, text, rich clipboard with other apps, printing, atomic save, autosave, recovery | M4 | opaque nodes, unknown properties, original package pointer |
| Merged cells, wrapped images, columns, sections, footnotes | M5 | `gridSpan`/`vMerge`, `ImageLayout`, section columns, note stories |
| Tracked changes UI, comments with replies, spell check | M6 | revision attributes and semantics, comment threads |
| Contents, navigation pane, bookmarks, captions, cross-references, hyperlinks | M7 | `FieldBlock`, bookmarks as anchors, links as run attribute |
| Performance, accessibility, dark mode, packaging, documentation | M8 | |

Before M4 the app cannot save. M2 and M3 builds say so in the window title and are not released. **(P)** The reason is that a temporary format would be work we throw away.

**docx coverage in M4.** The importer and exporter map everything in 8.3 to the model in M4, including revisions, comments, notes, bookmarks, merged cells and floats. Treating them as unknown until their milestone would hide text and be thrown away later. Until the feature's own milestone they are shown in a simple form (revisions underlined or struck through, floats inline, notes as reference marks only) and have no editing UI. The opening message says so. This makes M4 the largest milestone.

Parts of the **layout** design that must exist from M2 although their features come later: regions, resumable break state, exclusions, note demand, and the page checkpoint (section 7). In M2 a page has one body region, no exclusions and zero note demand.

## 3. Approaches considered

| Choice | Options | Chosen, and why |
|---|---|---|
| Text encoding | UTF-8; UTF-16; code points | **UTF-16.** Qt shaping reports UTF-16 indexes, so no index translation. Cost: conversion at file boundaries, which happens once per load |
| Text storage | One piece table for the document; rope; one string per paragraph | **One string per paragraph.** Paragraphs are short, layout works per paragraph, and tables need a tree anyway. Cost: very long paragraphs are slow (Known weak points) |
| Document structure | Mutable tree; immutable shared tree | **Immutable.** Snapshots for autosave and background layout are a pointer copy. An unchanged node pointer means unchanged content, which gives layout its cache key and its dirty test |
| Undo | Keep old document roots; steps with inverses | **Steps with inverses, where an inverse holds the replaced nodes** (5.3). Old roots alone would be simpler, but selection, anchors, comments and future collaboration need position mapping, which only steps give |
| Anchors | Marker characters in text; markers in paragraph nodes; a side table | **Side table** (`AnchorTable`), so anchors add no offsets. Notes and fields are inline objects instead, because they occupy a place in the text |
| Tracked changes | Separate change log over the text; attributes | **Attributes.** Matches docx, moves with content, needs no second mapping |
| Line breaking | Qt breaks lines (`QTextLine`); own HarfBuzz stack; own breaker over Qt cluster data | **Own breaker over data from `TextShaper`.** Wrapping around floats and note demand must be decided inside layout. HarfBuzz directly would add font discovery and fallback on three systems |
| Layout restart | Whole document; per block heights; page checkpoints | **Page checkpoints** with early stop. Floats and footnotes make block heights depend on the page |
| Unknown docx content | Keep the original XML text of untouched paragraphs; keep unknown pieces in the model | **Unknown pieces in the model.** Verbatim paragraphs would create a second write path, and comments, bookmarks and moves cross paragraph boundaries |
| Merged cells | Row and column spans; docx form (`gridSpan`, `vMerge`) | **docx form** in the model, with a `TableGrid` view that computes rectangles. Hidden content in continuation cells survives |

## 4. Document model (`src/core`, M1)

### 4.1 Units, text and positions

- Lengths are `Emu` (`int64_t`; 1 pt = 12700, 1 twip = 635). Every docx length in twips, half-points or EMU is exact. Border widths stay in eighths of a point and percentages in fiftieths, because those are not whole EMU.
- Paragraph text is `std::u16string`. An offset is a UTF-16 code unit index in `0..length`. No step may split a surrogate pair; steps reject it.
- An inline object (image, field, note reference, break, opaque item) is one U+FFFC in the text plus an entry in the paragraph's object list.
- Tab is `\t`, a line break is `\n`. Page and column breaks are inline objects. `w:noBreakHyphen` is U+2011 and `w:softHyphen` is U+00AD.
- **Legal text.** `legalText()` replaces, one for one, with U+FFFD: unpaired surrogates, a literal U+FFFC, U+FFFE, U+FFFF, and every C0 control except tab and newline. XML 1.0 cannot hold most of these, not even escaped. Steps apply it to text and importers to everything they read, including authors, alternative text, bookmark names, field instructions and the text and attribute values of opaque XML. Importers first turn CR and CRLF into line or paragraph ends; the text importer turns a form feed into a page break.
- A position is `(BlockId, offset)`. `BlockId` is a 64-bit counter value, unique in the open document, never reused, never saved to a file. Only undo brings an old ID back.

**Graphemes without Qt.** Core uses **utf8proc (P)**: small, MIT, provides `utf8proc_grapheme_break_stateful` on code points, plus case folding and categories for find and word selection. Core decodes UTF-16 as it walks. ICU was rejected for size; a hand-generated table for upkeep. `core/text/graphemes.cpp` is the only file that includes it:

```cpp
std::size_t nextGrapheme(std::u16string_view text, std::size_t offset);  // offset may be mid-cluster
std::size_t prevGrapheme(std::u16string_view text, std::size_t offset);  // starts from a safe earlier point
WordRange   wordAt(std::u16string_view text, std::size_t offset);        // category based, not dictionary based
```

Rules: arrows and forward delete move over one grapheme cluster. Backspace deletes one grapheme cluster **(P)**: the brief requires clusters for deletion, although some editors remove one combining mark at a time. An inline object is one cluster. Word selection in Thai, Chinese and Japanese is approximate in 1.0.

### 4.2 Nodes

All nodes are immutable after construction and held by `std::shared_ptr<const T>`. Equality is deep; pointer equality implies it.

```cpp
template <class T> using Ref = std::shared_ptr<const T>;

struct Run {                       // covers [previous end, end) of the paragraph text
  std::uint32_t   end;
  Ref<RunProps>   props;           // direct formatting only; equal results of one command share one object
  Ref<RevisionMarks> marks;        // null for untracked text
  Ref<Link>       link;            // hyperlink target; contiguous runs with one pointer are one link
};

struct ParagraphMark {             // the paragraph's end, a real thing that can be tracked
  Ref<RunProps> props;
  Ref<RevisionMarks> marks;        // inserted / deleted mark
  Ref<SectionProps> sectionBreak;  // set: this paragraph ends a section
};

struct Paragraph  { BlockId id; std::u16string text; std::vector<Run> runs;
                    std::vector<InlineObject> objects;   // ordered, one per U+FFFC
                    Ref<ParagraphProps> props; Ref<PropsChange<ParagraphProps>> propsChange;
                    ParagraphMark mark; };
struct Table      { BlockId id; Ref<TableProps> props; std::vector<Emu> grid;
                    std::vector<Ref<Row>> rows; Ref<PropsChange<TableProps>> propsChange; };
struct Row        { BlockId id; Ref<RowProps> props; std::vector<Ref<Cell>> cells;
                    Ref<RevisionMarks> marks; Ref<PropsChange<RowProps>> propsChange;
                    std::vector<Ref<OpaqueXml>> shells; };   // content controls around rows, outermost first
struct Cell       { BlockId id; Ref<CellProps> props;    // gridSpan, vMerge, width, borders, shading
                    BlockList children; Ref<RevisionMarks> marks; Ref<PropsChange<CellProps>> propsChange;
                    std::vector<Ref<OpaqueXml>> shells; };   // the same, around cells
struct FieldBlock { BlockId id; Ref<FieldSpec> field; BlockList children; };  // table of contents
struct Wrapper    { BlockId id; Ref<OpaqueXml> shell; BlockList children; };  // block content control
struct OpaqueBlock{ BlockId id; Ref<OpaqueXml> xml; };

enum class MarkerRole { None, FieldBegin, FieldSeparate, FieldEnd };
struct OpaqueInline { Ref<OpaqueXml> xml; MarkerRole role; PairId pair; };  // pair: only for field markers (4.6)

using Block = std::variant<Ref<Paragraph>, Ref<Table>, Ref<FieldBlock>, Ref<Wrapper>, Ref<OpaqueBlock>>;
using InlineObject = std::variant<Ref<Image>, Ref<Field>, Ref<NoteRef>, Ref<Break>, Ref<OpaqueInline>>;

struct Story { StoryId id; StoryKind kind; BlockList blocks;    // Body, Header, Footer, Footnote, Comment
               std::string docxId; };                           // note ID or part name in the file; empty if new

struct Document {                  // cheap to copy: a handful of shared pointers
  Ref<StoryMap> stories;  Ref<StyleSheet> styles;  Ref<Numbering> numbering;
  Ref<AnchorTable> anchors;  Ref<CommentTable> comments;  Ref<DocSettings> settings;
  Ref<SectionProps> finalSection;  Ref<OpcPackage> original;     // null unless opened from .docx
};
```

`BlockList` is a two-level list: a spine of chunks of at most 128 `{BlockId, Block}` entries. Replacing one paragraph in a 10,000-block body copies one chunk and the spine, not 10,000 reference counts. It is one small class; nothing else knows about the chunks.

Finding a block by ID walks the tree; in a list it is a linear scan of contiguous IDs. In a list of more than three chunks it looks first near the place where the last search of the thread ended, so that steps and commands that go through a document in order take no time by the square of its length. Measured in M1.4: 0.009 ms in the last of 10,000 paragraphs, 0.084 ms in the last cell of 1,000 tables. A parent map is added only if a measurement asks for it.

Neighbouring rows (or cells) that hold the same shell pointer are inside one content control, as runs with the same `Link` pointer are one link. A row inserted between two rows gets the shells both have.

### 4.3 Invariants

`validate(const Document&)` checks these for the whole document. It runs after every import in all builds, and after every transaction in debug and test builds. In release builds a transaction runs `validateTouched`, which checks the same rules for the nodes the transaction created, the tables that contain them, and the anchors and references in them.

1. A story, a cell, a `Wrapper` and a `FieldBlock` contain at least one paragraph. Their last block is a paragraph, or a `Wrapper` or `FieldBlock` whose last descendant is one. The first block of a `FieldBlock` obeys the same rule.
2. Runs cover the text exactly, none is empty, equal neighbours are merged, and none ends inside a surrogate pair. Objects match U+FFFC characters in number and order.
3. Block IDs are unique. A section break appears only on a paragraph whose ancestors up to the body are all `Wrapper` or `FieldBlock`; in a `FieldBlock`, only on its last paragraph.
4. Anchor positions exist, are not inside a surrogate pair, and start is not after end. Two `InlineWrapper` ranges are nested or apart, never crossing: XML cannot express that.
5. Row spans fit the grid: `gridBefore` + sum of `gridSpan` + `gridAfter` ≤ number of grid columns. A `vMerge` continuation has a cell of the same span above it.
6. Every numbering, comment and note ID that is used exists. A style ID may be unknown: it resolves as the default style and is kept.

Files that break these rules but are valid or common are repaired on import, not refused (8.3).

`repairTable(Table)` in core restores rule 5. A `vMerge` continuation with no matching cell above starts its own merge and keeps its content; a grid that is too narrow is extended. Every command that removes or resizes rows or cells runs it once at its end, and the importer uses the same function.

### 4.4 Properties and styles

- `RunProps`, `ParagraphProps`, `TableProps`, `RowProps`, `CellProps` and `SectionProps` are structs of `std::optional` fields plus `UnknownProps unknown` (section 8.4). An empty optional means "inherit".
- `RunProps::symbolFont` is the font of signs whose codes mean something in that font only (`w:sym`). It beats the other fonts, stays with the signs when formatting is copied or cleared, and typed text never takes it.
- Effective value order: document defaults, table style (with its conditional parts), paragraph style chain, numbering level, character style chain, direct formatting.
- The paragraph properties of a numbering level sit directly below the place that names the list. If the paragraph names it, they override every style. If a style names it, that style's own properties override them. The level's run properties format only the label. `NumId` 0 means "no list" and overrides a style's list.
- Bold, italic, caps and the other docx toggle properties combine by exclusive-or across the table, paragraph and character style levels; direct formatting is absolute. This follows the docx rule and is easy to miss.
- `StyleSheet` keeps docx style IDs and names. `basedOn` chains stop at depth 64 and cycles are cut on import. `StyleResolver` caches effective properties by (style sheet pointer, property pointers).
- `Numbering` mirrors docx: abstract definitions, instances, level overrides. List labels are **derived data**, never stored: `computeListLabels(doc)` walks list paragraphs in order. The same module derives the heading outline and caption numbers.
- A default document has Normal, Title, Heading 1 to 6, List Paragraph, Caption, TOC 1 to 3, Header, Footer, Footnote Text, Footnote Reference, Comment Text and Hyperlink. **(P)** Font Arial 11 pt; page size A4 or US Letter by system locale. Arial exists or has a metric-compatible substitute on all three systems.

### 4.5 Resources

Image bytes live in a `Blob` (`shared_ptr<const std::vector<std::byte>>` with a content hash). Undo steps and snapshots share it. Core never decodes images; it stores size in pixels, given by the importer or the UI. `Image` holds blob, displayed size, crop, alternative text, `ImageLayout` (inline, or floating with wrap, position and anchor flags), and the original drawing as `OpaqueXml` if any.

### 4.6 Fields

One model for contents, cross-references, page numbers and captions:

```cpp
enum class FieldKind { Page, NumPages, PageRef, Ref, Seq, Toc, Unknown };
struct FieldSpec { FieldKind kind; std::u16string instruction;       // full text, including unknown switches
                   std::u16string target;  bool locked; };           // target: bookmark name or sequence name
                   // also UnknownProps unknown, as in every struct the exporter writes (8.4)
struct Field     { FieldSpec spec; InlineSlice cached; Ref<RunProps> props; };  // inline, one offset unit
struct FieldValue { std::u16string text; bool missingTarget; };
class FieldValues {                       // derived, immutable, replaced as a whole
 public: const FieldValue* find(BlockId, uint32_t offset) const; };   // by place: equal fields may share one object
```

| Kind | Value comes from | When it refreshes |
|---|---|---|
| Page, NumPages, PageRef | pagination | after every layout, through the convergence loop (7.8) |
| Seq (captions), Ref (text or number of a bookmark) | core, document order | after every transaction |
| Toc | headings or TC-style switches | **entries** on "Update contents", and offered before save, print and PDF export when stale; **page numbers** always live, because each entry contains a `PageRef` |
| Unknown | the cached result | never |

- Tracked deleted text does not count for outline, contents, `Seq` and `Ref`. A `Ref` whose bookmark holds the `Ref` itself, directly or through others, shows its cached text. Values that depend on the page are added by layout (M2).
- **Supported switches.** `Seq`: `\n \c \r \h` and the number formats of `\*`. `Ref`: `\h \n \r \w`; a paragraph without a number gives `0`. Contents: `\o \t \u \h \n`; a list that asks for something else than headings (`\a \b \c \f \l`) or is locked is not updated, and the user is told. A field with any other switch that changes its value shows its saved text.
- Each story counts its captions on its own. All `Ref`s together show at most 2^20 characters; past that they keep their saved text.
- A value is drawn with the look of the saved result (its first run), and with the run properties at the field if there is none. `Field::props` only keeps what the file said, for the exporter; formatting does not change it.
- "Update contents" is not tracked, since a `FieldBlock` has no marks (6.4).
- If only some markers of a group in a saved result go, the rest of that group goes and the outer field stays, with its text.
- Displayed values are never written into the model by layout, so refreshing creates no undo step and no dirty flag. The exporter writes the current value as the cached result. For values that depend on the page it takes them from the layout if that is finished for the saved version (`ExportContext::pageValues`), and otherwise leaves the stored result; no save waits for layout. `Page` in a header or footer keeps its stored result, since it has one value for each page.
- Updating a contents list is one ordinary transaction that replaces the children of its `FieldBlock`. A section break on the last paragraph moves to the new last paragraph. Headings get hidden `_Toc` bookmarks when missing, as docx does. A new name is never one that a bookmark, field or link in the document already uses, and the numbers start from the wall clock, so that two documents rarely share names.
- A `Ref` or `PageRef` with no target shows its last cached text with an error style and a tooltip, or "Missing reference" if nothing of that is visible. It never shows blank. Refs, the outline and contents lists leave out hidden text; a Ref whose target is there but all hidden shows "Missing reference", not its cached text, which may be from before the text was hidden.
- An inline field is atomic for the caret. A contents list is a block container, so its text can be selected, copied and edited; edits last until the next update.
- A docx `HYPERLINK` field becomes a run link.

**Which form a docx field takes.** The first matching row applies:

| Field in the file | Model |
|---|---|
| Not a contents field, plain-text instruction, no form data (`w:ffData`), within one paragraph | `Field` |
| Contents field with a plain-text instruction whose begin is the first content of its first paragraph and whose end is the last content of its last paragraph, all under one parent, and that satisfies 4.3 | `FieldBlock` |
| The same, but the end marker stands alone in the next paragraph | `FieldBlock` without that paragraph, which stays after the block as an empty paragraph with any section break it has |
| No visible result (for example `FORMCHECKBOX`) | One `OpaqueInline` holding the whole field, its runs in `<w:kept>`, an element of ours that is never written |
| Everything else: nested fields in the instruction, form data, other fields across paragraphs, contents fields that share a paragraph with other text | Paired `OpaqueInline` markers: begin, separate, end |

- The begin marker stores everything from begin up to separate, nested fields included. The result between the markers is ordinary editable content. Such a field is never updated by us, and "Update contents" is not offered for it.
- Markers have zero width and the caret skips them. Backspace and Delete at a caret step over markers to the next visible content and leave them alone; only a selection deletes them. Deleting any marker deletes its partners in the same transaction, or marks them deleted when tracking is on, so the file never contains an unbalanced field.
- For a `FieldBlock` the exporter writes begin, instruction and separate at the start of its first paragraph and end at the end of its last paragraph.

## 5. Commands, transactions and undo (M1)

### 5.1 Structure

- `Editor` (core, no Qt) owns the current `Document`, selection, history, ID counters, tracking state and current author. The UI holds an `Editor` and reads `const Document&`. No mutable access exists.
- A **command** is a function from (document, selection, arguments) to a `Transaction`. Commands contain the policy (tracking, list behaviour, which paragraph wins on a join). Steps contain no policy.
- `Editor::run` applies all steps to a new `Document`, validates (4.3), then swaps. If a step fails or an exception such as `std::bad_alloc` is thrown, the new document is dropped and the old one is untouched. This is a benefit of immutability.
- Observers get `Change{before, after, mapping}` after the swap. `Editor` lives on the UI thread. Snapshots may be read on any thread.

### 5.2 Steps

| Step | Effect | Positions |
|---|---|---|
| `ReplaceText{block, from, to, slice}` | Replaces text, runs and objects in one paragraph | shift, or collapse inside the range |
| `SetRuns{block, from, to, runs}` | New attributes for the same text (format, tracking marks, links) | identity |
| `ReplaceObject{block, offset, object}` | Swaps one inline object (resize an image) | identity |
| `SplitParagraph{block, offset, firstHalf, secondHalf, newId}` | Splits; the first half keeps the ID. Both halves' properties and marks are given | after the offset, moves to `newId` |
| `JoinParagraphs{first, second, result}` | Joins neighbours **with the same parent**, otherwise the step fails; `first` keeps its ID. The resulting properties, property change and mark are given | `(second, n)` becomes `(first, len + n)` |
| `SetBlockAttrs{block, attrs}` | Paragraph, mark, table, grid, row, cell or container properties, property changes and shells | identity |
| `ReplaceChildren{parent, index, count, newChildren}` | Inserts or removes blocks, rows or cells | removed blocks collapse to the recorded fallback |
| `SetAnchor{id, record or none}` | Adds, changes, renames or removes an anchor explicitly, payload included | identity |
| `SetPart{part, value}` | Replaces styles, numbering, settings, final section, comments table, or one story | identity; for a story, as for removed blocks |

`SplitParagraph` and `JoinParagraphs` take the attributes as `ParagraphAttrs` (properties, property change, mark). Their inverses also carry the old nodes, which are put back themselves when they equal the result, so that the layout cache still knows them. `ReplaceChildren` names its parent as a story or a block, because a story has no `BlockId`; its children are blocks, rows or cells. `SetBlockAttrs` has one attribute struct per node type. `SetPart` is a variant whose type names the part, with `SetStory` and `RemoveStory` for stories. Without a fallback named by its creator, a step sends the positions of each removed paragraph to the end of the nearest surviving paragraph before it in the old reading order, else to the start of the nearest one after it. It looks first in the innermost cell, `Wrapper` or `FieldBlock` that keeps one of its old paragraphs, then in the one around it, up to the story; a command that replaces all paragraphs of a cell by new ones must name a fallback. Accepting and rejecting changes use the same rule (`NearestLeft`). So positions keep their order as long as the surviving blocks do; the one exception is that accepting only deletions moves no anchor into an inserted table, so it can pass an anchor that is in there. When none of the old paragraphs survives, such positions go to the start of the story's first paragraph; when the story itself is gone, they map to no block, with `deleted` set.

Nine steps are enough for the 1.0 commands. Typing uses only the first. A new step type needs an entry in `DECISIONS.md` and in the property-test generator.

A replaced range keeps its edges: a position at `from` stays there and one at `to` moves to the end of the new text, whatever the gravity. Gravity decides only for a pure insertion and for positions strictly inside the range, which are reported as deleted.

```cpp
enum class Gravity { Before, After };          // which side to stay on when text is inserted at the position
struct Position { BlockId block; std::uint32_t offset; };
struct Mapped   { Position pos; bool deleted; };   // deleted: the content around the position was removed

class Mapping { public: Mapped map(Position, Gravity) const; Mapping inverted() const;
                        void append(const Mapping&); };

using Step = std::variant<ReplaceText, SetRuns, ReplaceObject, SplitParagraph, JoinParagraphs,
                          SetBlockAttrs, ReplaceChildren, SetAnchor, SetPart>;

struct AnchorPatch { AnchorId id; std::optional<AnchorRecord> before, after; };  // 6.1
struct Applied { Step step; Step inverse; Mapping mapping; std::vector<AnchorPatch> anchors; };
Result<Applied> applyStep(Document& working, const Step&);     // `working` is a private copy of the root
Result<void>    undoStep(Document& working, const Applied&);   // the inverse on the tree, then anchors `before`
Result<void>    redoStep(Document& working, const Applied&);   // the step on the tree, then anchors `after`

struct Transaction { std::vector<Step> steps; std::optional<Selection> selectionAfter;
                     UndoLabel label; CoalesceKey coalesce;
                     Ref<RunProps> typingProps; };  // formatting chosen at the caret
```

### 5.3 Undo

- The history is a list of transactions, each a list of `Applied`. Undo applies the inverses in reverse order; redo applies the steps again. No count limit. Steps hold shared pointers, so memory grows with what changed.
- An inverse holds the **old nodes themselves**, not a recomputation. Undo of `ReplaceChildren` puts back the same pointers, IDs included. For `ReplaceText` the inverse holds the old slice. Undoing everything therefore gives a deeply equal document, and the layout cache still knows the old nodes.
- ID counters are never rolled back.
- Typing coalesces while it is contiguous, in the same paragraph, with the same attributes, with pauses under 1 s, and stops at a word boundary after whitespace. **(P)** This matches common editors.
- The selection before and after is stored with each transaction and restored.
- Both ends of a selection are in one story, at valid positions. If a transaction would leave them in different stories, the selection collapses to its head.
- Not in history: selection, zoom, view mode, the tracking switch, displayed field values. Everything else that changes `Document` is in history.
- **Modified flag.** Every document state in the history has a `StateId` that is never reused; each `run`, also one that coalesces, creates a new one, and undo and redo return to the old ones. `takeSaveSnapshot()` returns the document with its `StateId` and ends coalescing. When that save succeeds, `markSaved(id)` records it. Modified means current ID ≠ saved ID. A counter or list index would be wrong: after undo and new edits it can have the saved value for another document.

### 5.4 How anchors survive undo

A mapping alone cannot restore an anchor whose surroundings were deleted: all positions in the range collapse to one point. So:

1. When a step is applied, every anchor that has an end in a touched block is mapped. The rules per anchor kind (6.1), including removal, are part of `applyStep`, so no invalid anchor exists between steps. If the anchor changed in any way, `{id, before, after}` is recorded in that step's `anchors`. A record includes the payload, so a removed bookmark returns with its name.
2. Undo of the step applies the inverse to the tree, then sets each recorded anchor to `before`. It does not map document anchors through the inverse at all, so undo and redo have their own functions: `applyStep(inverse)` would map them, and could move an anchor that the step had left alone.
3. Redo applies the step, then sets each recorded anchor to `after`.

This is exact because undo is strictly linear: the document before undoing a step is precisely the one the step produced. Selective undo or collaboration would need a different rule; nothing is built for them.

Mapping is still used for positions outside the document: other views' selections, scroll position, find results, running spell-check results.

### 5.5 Edit policies

- **Join** (Backspace at a paragraph start, Delete at an end, deleting across paragraphs): if the first paragraph is empty, the result takes the second one's properties, otherwise the first one's. The result always has the second one's mark, so a section break on the second survives and one on the first is removed. **(P)** Users expect the text they join onto to keep its look. Field markers that go with a deletion do not count: they are removed before the paragraphs join, so a paragraph with nothing else is empty.
- **Typing or pasting over a selection:** first delete the whole selection and join, then insert. In any other order a bookmark or comment over the selection would survive around the new text, or not, depending on whether the selection crosses a paragraph. A replacement inside one paragraph is one `ReplaceText`.
- **Enter:** both halves copy the paragraph properties. The second half keeps the original mark, including its section break and its revision marks. At the end of a paragraph the new one uses the style's `next` style; if that is another style, the new paragraph has no direct formatting. Otherwise its mark takes the formatting that typing would have had there, so that bold continues after Enter, also when Enter replaces a selection. Field markers after the caret do not count: it is still the end.
- **Lists (P).** Enter in an empty list item adds no item: it moves the item up one level, and at the top level ends the list there. Backspace at the start of a list item first removes its list formatting, and joins only when pressed again. Both match common editors.
- **Text typed over a selection** looks like the first selected character that is neither in a link nor a note reference; if there is none, the rule for new text applies. Text typed inside a link, with the selection strictly inside it, stays in the link.
- **New text** looks like the character before it, or at the start of a paragraph like the one after it; in an empty paragraph it takes the mark's properties. It continues a link only strictly inside the link, and never inherits revision marks. Directly after a link or a note reference it looks like the nearest text before it in the paragraph that is neither, or like the paragraph's style if there is none. Field markers never give their look to text. Formatting chosen with no selection is kept by the `Editor` for the next typed text and dropped when the caret moves; it is not in history.
- **Paragraph style (P).** Applying one replaces the direct paragraph formatting, list included, and keeps the formatting of the text.
- **Edges.** Cells, `Wrapper` and `FieldBlock` have edges that no join crosses. A deletion across an edge removes the selected contents and leaves the structure, with one empty paragraph if nothing is left. Backspace or Delete with the caret at an edge otherwise only moves the caret. Otherwise a heading could be pulled into the contents list above it and vanish at the next update.
- A selection from the first to the last position of a story covers everything in it, also when a table is first or last: deleting leaves one empty paragraph. If both ends are in the same paragraph this rule does not apply, so that typing over the text of a content control that is all of a header keeps the control.
- Backspace or Delete in an empty paragraph next to a table, `Wrapper` or `FieldBlock` removes the paragraph if the edge rules in 6.5 allow it and it is not the only thing between two tables; the caret moves into the neighbour. The key counts: Backspace needs the neighbour before the paragraph, Delete the one after it.
- **Input methods** may replace a range inside a grapheme cluster: such a range snaps only out of surrogate pairs. Everything else snaps to whole clusters.
- A selection that contains a whole table, `Wrapper` or `FieldBlock` removes it. The paragraphs on both sides are then joined if they have the same parent.
- When a deleted paragraph mark has nothing to join with, the edge rules in 6.5 apply. Tracked and untracked deletion call the same function for this.
- **A selection between two cells of one table** means the whole cells of the rectangle that the screen shows. Deleting empties them, typing puts the new content in the first one, and pasting does too unless the content is cells (see Paste); copying takes them as a table, formatting and the looks for the toolbar cover them only. Page and section breaks are refused there, as in any cell. Comments take the text from start to end. A selection that begins or ends outside the table means text.
- **Table commands (P)** work on the innermost table that holds both ends of the selection, and on the rows and columns the selection touches; without such a table they do nothing. As many rows or columns are inserted as are touched, but only one if both ends of the selection are in the same cell, also when that cell is merged. New rows and columns copy the properties of the touched row or column they are next to, without content or tracking. A row inserted above a header row is a header row too, so that the header still starts at the top; any other new row is not; an insertion inside a merge extends the merge. Inserting columns keeps the width of the table by scaling the columns; deleting them makes it narrower. Deleting all rows or all columns removes the table. When the rows go in which a merged cell starts, but not all of its rows, what the cell shows stays: it moves, with its anchors, to the first row left of the cell, and text that was hidden there comes behind it. A field that this would turn around loses its markers, and no text. `mergeCells` widens the selection until it cuts no cell. The merged cell gets the content of all cells in reading order, but of an empty one only if all are empty. `splitCell` works on one cell, whose content stays in the first new one. Setting the width of a column makes all columns of the table fixed, or their content would overrule the user. Borders chosen for an area go around it and between its cells. The commands work on what shows: a line is read stretch by stretch, a stretch being where the same two cells meet; where the borders of both meet, the one that shows is reported and changed, and both cells get the result. A cell has one border for all of a side, so a neighbour that goes on beside the selection is written only if its own border would win, and then the line changes there too. A new table goes in place of an empty paragraph's position or between the two halves of a split one, has columns of equal width that fill the space available there, and is refused inside an inline content control.
- **Inside an inline content control,** Enter and the paragraph ends of a paste become line breaks, and pasted tables become text, because such a control cannot span paragraphs.
- **Size limits.** Commands that nest tables, add columns or insert images enforce `DocumentLimits` (block nesting, table columns, image size; same values as in 8.6) and refuse with a message at that moment, not at the next save.

**Paste.** Text of one paragraph goes into the target paragraph and leaves its properties alone. If a slice holds all the text of one paragraph and the target paragraph is empty, in the default style and without direct paragraph formatting (so in no list), it brings the paragraph's properties too. Of a longer slice the first paragraph always continues the text before the caret, whose paragraph keeps its properties; if there is no text before the caret, the pasted paragraph brings its own. The text after the caret continues the last pasted paragraph if that was selected without its mark, and otherwise starts a paragraph of its own. The paragraphs between keep their properties. Copying takes the text as if its tracked changes were accepted, without revision marks. A partly selected table is copied with all cells of the touched rows, unselected cells empty; a partly selected content control or contents list only gives its content. A paste that exceeds `DocumentLimits` is refused as a whole. Copied cells pasted into a table fill its cells one by one from the first selected cell on; the target cells keep their own properties, rows and columns that are missing are added (at most 100,000 new cells, counted over old and new rows), and merged cells that do not match are refused. A slice knows its document by `Document::id`, a number unique in the process that is neither saved nor compared; a new document made from a copy gets a new one. **(P)**

A `Slice` holds blocks, open ends, its own anchors, and the styles, numbering definitions, note stories and comment threads it refers to. `prepareSlice(slice, target, position)` runs before every paste and drop, and returns the slice plus the steps for the definitions it needs:

| Content | Result |
|---|---|
| Block IDs | Always new |
| Note references | The note story is copied under a new ID. Where notes are not allowed (headers, notes, comments), the reference is removed |
| Styles, numbering | From another document: an existing one with the same name is used, otherwise the definition is added with what it is based on |
| Field markers | Within one document, complete groups get a new `PairId`; incomplete groups lose their markers and keep their text. In another document all markers go and the text stays, because their XML can hold deleted text and names; this is reported |
| Section breaks | Removed where rule 3 of 4.3 forbids them. The text before and behind the caret keeps its headers. The first pasted section shows those of the text before; a pasted section keeps one of its own only for the kinds that the section behind names itself, or where it is the same one. Others are dropped and reported |
| Bookmarks; comments | Kept only if the name is not in the document, ignoring case, and a dropped one is reported. A hidden one (name starts with `_`) whose name is taken gets a new name instead, together with the pasted fields and links that refer to it. A field or link from another document that refers to a hidden bookmark which is not pasted along gets an unused name too, so it shows the missing target instead of a wrong one; `_top`, the start of the document in Word, stays. From another document, a name that something in the target only refers to counts as taken as well; within one document it does not, so that cut and paste keeps references. Comments are copied as new threads, and dropped and reported where none may be (6.2) |
| Opaque content | Pasted within the same document, in any story (8.4). Elsewhere dropped with a status message, because it depends on parts of its package |
| Tables without rows | Dropped with a status message |
| A block that is left out between two tables | An empty paragraph takes its place, so that the tables do not touch |

### 5.6 Editor interface

```cpp
class Editor {                              // owns one open document; UI thread only
 public:
  explicit Editor(Document initial, Clock = steadyClock, WallClock = systemClock);   // pauses in typing; dates of changes
  const Document& document() const;         // copy it to take a snapshot
  const Selection& selection() const;  Result<void> setSelection(Selection);
  SaveSnapshot takeSaveSnapshot();          // {Document, StateId}; ends coalescing
  void markSaved(StateId);  bool isModified() const;
  Result<void> run(const Transaction&);     // on error nothing changed
  bool undo();  bool redo();  std::optional<UndoLabel> undoLabel() const, redoLabel() const;
  bool tracking() const;  void setTracking(bool);  const std::u16string& author() const;  void setAuthor(std::u16string_view);
  EditContext context();                    // what commands read
  Subscription onChange(std::function<void(const Change&)>);
};
// core/commands/*.h, for example:
// Replaces `replace` if given, otherwise the selection, under the tracking rules.
Transaction insertText(const EditContext&, std::u16string_view, std::optional<TextRange> replace = {});
Transaction deleteSelection(const EditContext&, DeleteUnit);
Transaction applyRunProps(const EditContext&, const RunPropsPatch&);
Transaction resolveRevisions(const EditContext&, const RevisionFilter&, Resolution);
Result<Transaction> pasteSlice(const EditContext&, const Slice&, DropReport* = nullptr);
Result<PreparedSlice> prepareSlice(const Slice&, const Document& target, Position, IdSource&, WallClock = systemClock);   // fails beyond DocumentLimits
Result<Document> applyToCopy(const Document&, const Transaction&);   // previews; no history, no editor
```

`EditContext` is a read-only view: document, selection, tracking on or off, author, both clocks, the formatting chosen at the caret (`typingProps`), and the source of new IDs. A command with nothing to do returns a transaction without steps, which leaves the modified flag and redo alone. An observer must not destroy the `Editor` from inside its callback; a window that closes itself does so afterwards. The clock is injected so that tests are deterministic.

## 6. Anchors and revisions (M1; UI in M6 and M7)

### 6.1 Anchors

```cpp
enum class AnchorKind { Bookmark, CommentRange, InlineWrapper, OpaqueRange };
struct Anchor { AnchorId id; AnchorKind kind; Position start, end; };   // trivially copyable
struct AnchorPayload { std::u16string name; Ref<OpaqueXml> xml; CommentId comment; UnknownProps unknown; };  // what the kind needs
struct AnchorRecord  { Anchor anchor; Ref<AnchorPayload> payload; };
class AnchorTable;    // immutable: a flat sorted vector of Anchor, and the payloads behind a second pointer
```

A flat vector copied when an anchor moves costs about 240 KB for 5,000 anchors, tens of microseconds. If the performance test shows a problem, chunk it by block.

| Kind | Gravity (start, end) | When its whole non-empty range is deleted or replaced |
|---|---|---|
| Bookmark | After, Before | Removed. References to it show the missing-target state |
| CommentRange | After, Before | Removed, and its thread with it. Undo restores both **(P)**, as Word does |
| InlineWrapper (inline content control) | Before, After | Deleted: removed. Replaced: kept around the new text, so a control can be filled in |
| OpaqueRange (permission ranges, unknown range markers) | After, Before | Collapses to a point before any new text (both ends map with `Before`) and is kept |

- **Whole range.** An anchor that covered something before a step and nothing after it has lost its whole range. This is decided per step by comparing its range before and after, not from `deleted`: a paragraph break counts as content, so the join that ends a deletion across paragraphs can be the step that removes a bookmark.
- One `ReplaceText` with new text that covers the whole range counts as "replaced". An `InlineWrapper` is kept only if exactly its range is replaced; if more is replaced, it is removed. An `OpaqueRange` moves to `from`, before the new text, although 5.2 keeps edges.
- Meeting ends always mean a lost range, also when a named fallback or a reordering brings them together while blocks from the middle survive elsewhere.
- `SetAnchor` refuses to remove an anchor that does not exist, and to create an `InlineWrapper` over more than one paragraph.
- An anchor whose end maps to no block is removed, whatever its kind: its story is gone. If the ends are reversed after a step, whatever the cause, they are swapped. Resolving tracked changes avoids that: a start that would come behind its end goes to the first remaining place after its old one, so the anchor covers what is left of its range and nothing new.
- When merging cells or deleting rows puts the content of cells into another order, an anchor whose ends have changed places runs from the start of the first to the end of the last of the paragraphs left that it touched. The same holds when such a deletion is accepted. An end in an empty cell that adds nothing to a merged one goes to the start of the next text in that, or to its end.
- An end that a rebuilt paragraph leaves inside a surrogate pair moves to the start of the pair. `validate` reports anchors inside a pair (rule 4).
- A collapsed anchor uses `Before` for both ends, so that inserting text at it cannot reverse the ends.
- Two `InlineWrapper` ranges that were apart stay apart: if the later one's start would come before the earlier one's end, it moves to that end. So text inserted between touching ones, or typed over the end of one and the start of the next, belongs to the first.
- An `InlineWrapper` lies in one paragraph. A split at its start moves it to the second half; a split at its end leaves it on the first. This goes before gravity. An empty control at the very start of another stays on the first half. A split strictly inside is refused by the step, and commands insert a line break instead (5.5).
- When a deletion removes a whole paragraph or table without joining it to what follows, ends of anchors in it that are kept move to the end of the paragraph before it if the deletion reaches back into that one, otherwise to the start of the next block. They do not leave a table cell or container that stays and keeps one of its old paragraphs, even if the deletion began before it. This is the same when a tracked deletion is accepted.
- With tracking on, deleted text is still in the document, so anchors do not move until the deletion is accepted.
- **Footnote references** and **cross-references** are inline objects. They move with the text by construction and need no mapping. A cross-reference finds its target by bookmark name.
- A footnote goes with its last reference, in the same step, also when a deletion is accepted or an insertion rejected. Undo brings both back with the same IDs.
- A comment thread stays in `CommentTable` when its anchor is removed. It is neither shown nor exported, in saves and autosave copies alike, and nor is a note that a file has without a reference, unless content that is only kept refers to it, or a comment had no place in the text when it was read (`Comment::hadNoPlace`). A place in a deletion that is only tracked still counts.

### 6.2 Comments

`CommentTable` maps a comment ID to `{author, initials, date, parent, resolved, StoryId, preserved docx IDs}`. A thread is a root and its replies; replies have one level, as in docx. The root owns the `CommentRange` anchor. All changes go through `SetPart` and `SetAnchor`. Deleting the root deletes its thread and its anchor; deleting a reply deletes only that. A reply to a reply joins the thread of the root. `resolved` belongs to the root. Comments are not tracked, and they can be added over deleted text too. A comment needs a selection; with only a caret it takes the word at it, and in an empty place it is refused with a message. Headers, footers and comments cannot have comments.

### 6.3 Revision attributes

```cpp
struct RevisionInfo { std::u16string author; std::string dateText; UnknownProps unknown; };  // imported text kept as is
struct ChangeMark   { Ref<RevisionInfo> info; std::optional<MoveId> move; };  // move set: half of a move
template <class P> struct PropsChange { Ref<RevisionInfo> info; Ref<P> old; }; // old: complete old properties

struct RevisionMarks {
  std::optional<ChangeMark> inserted;       // or "moved to here"
  std::optional<ChangeMark> deleted;        // or "moved from here"
  Ref<PropsChange<RunProps>> formatted;
};
```

*Me* is the author name set in the editor, compared as text. Dates are UTC in the form `2026-12-22T14:05:09Z`. New text directly next to text that I inserted in the same minute takes over its `RevisionInfo`, so that typing makes one run and not one per second. One user action shares one `RevisionInfo` pointer; the importer gives equal author and date the same pointer. The UI lists neighbouring marks of the same kind and author as one change. Text can be inserted by one author **and** deleted by another; docx allows this one nesting and no deeper.

### 6.4 Editing while tracking is on (author *me*)

| Action | Target | Result |
|---|---|---|
| Insert | anywhere | New run with `inserted = me`. Inside someone's insertion or deletion it splits that run; the new run has no `deleted` |
| Delete | untracked text | `deleted = me` |
| Delete | text inserted by me | Removed for real |
| Delete | text inserted by another author | `deleted = me`, `inserted` kept |
| Delete | text already deleted | No change; with a caret, a key press moves past one character or word of it |
| Format | text inserted by me | Formatting changes directly, no record |
| Format | other text, first time | `formatted = {me, old properties}` |
| Format | text with a formatting change | Properties change; the **first** old properties stay; author and date become mine. If the result equals the old properties, the record is dropped **(P)**: docx holds only one record per run |
| Paragraph format | paragraph | `propsChange`, by the same rules |
| Enter | paragraph | The first half's **new** mark gets `inserted = me`; the second half keeps the original mark. If the second half gets other properties (the `next` style), it also gets `propsChange = {me, original properties}` with the **same** `RevisionInfo`: the two are one change, shown and resolved together. Later formatting by me keeps that `RevisionInfo`. If the `next` style only gives back the old properties of an older record, the record of Enter stays although nothing differs from its old properties; so a missing record always means that Enter changed nothing here. The same holds for the look of the paragraph end (`formatted` on the mark). When Backspace takes back such an Enter, the paragraph is as it was before it, and formatting given to the new paragraph since then goes with it |
| Delete across paragraphs | range | Text marked; every paragraph mark inside the range gets `deleted = me`. No join. A mark inserted by me is handled as if its insertion were rejected (6.5), which joins |
| Insert or delete rows | table | `marks` on rows, and on the cell contents, but not on that of a merged cell that goes on below deleted rows: it moves there when the deletion is accepted (5.5). Rows that I inserted are removed for real |
| Insert or delete a column | table | `marks` on cells (`w:cellIns`, `w:cellDel`). A cell that only widens gets no mark. A deletion marks the cells that lie wholly in the deleted columns, or in these and columns deleted before, and leaves wider ones alone. Cells that I inserted are removed for real if that empties their columns in every row and nothing in them is marked as somebody else's (text, paragraph ends, rows, cells), and are marked otherwise |
| Merge or split cells, resize an image, change styles or numbering definitions, headers' existence | | Not tracked. The status bar says so. docx has no reliable record for these |
| Table, row, cell, section properties | | `propsChange` on the owner |
| Delete | whole `Wrapper`, `FieldBlock` or opaque block | These have no marks: the structure and opaque blocks stay, the text inside is marked. The status bar says so |
| Paste | | Pasted content enters as if its own changes were accepted, then is marked `inserted = me`. A `Wrapper`, `FieldBlock` or opaque block has no mark, so it could not be rejected: it is left out, what is in a `Wrapper` or `FieldBlock` is pasted, and the status bar says so |
| Replace a selection | | Delete rules, then insertion after the deleted text |

The author name is a setting. **(P)** It is asked for when tracking or commenting is first used, prefilled from the system account, since it is personal data that ends up in files.

**Not tracked:** widths of tables and columns, which headers and footers a section has, whether even pages have their own, styles, the size, alternative text, wrapping, position and order of pictures, merging and splitting cells, and the columns of a section. Section breaks, column breaks and footnotes are tracked insertions. Rejecting the changes of a section keeps its headers and footers.

**When two sections become one,** by deletion, accepting or rejecting, the one that stays names the headers and footers it showed before, its own or inherited. One exception: if only a tracked inserted break named a header and that break goes, the header is kept only if no other section names it; this holds when rejecting, and, when a tracked deletion takes back an insertion of its own author, for a section whose own end is marked as deleted. A story that no section names goes. Commands for a caret in a header that several sections show need the number of the section on that page.

### 6.5 Accept and reject

`resolveRevisions(range or all, filter by author and kind, Accept or Reject)` builds one transaction. The order is fixed:

1. **Property changes.** Accept drops the record; reject restores the old properties. The structure of a table is not among them: `gridSpan`, `vMerge`, `gridBefore`, `gridAfter` and all widths of rows, cells and the table stay as they are now, because table commands may have changed them since. Otherwise rejecting a new cell colour could hide text in a merge.
2. **Content.** Accept inserted: clear the mark. Accept deleted: remove. Reject inserted: remove. Reject deleted: clear the mark. Text with both marks: rejecting the insertion removes it whatever happens to the deletion; accepting the insertion leaves an ordinary tracked deletion; accepting the deletion removes it.
3. **Rows, cells, tables.** Rows go; a table with no rows goes. What a merged cell shows that starts in such a row moves to its first row left (5.5), and is then resolved like all other text. The grid columns covered by removed cells go, except those that a remaining cell lying wholly within them also covers; cells that reach across them narrow. After an accepted deletion the table becomes narrower, as with `deleteColumns`; after a rejected insertion the other columns are scaled back to the table's width. A cell can be marked because several deletions together took its columns (6.4), so resolving one of them must not take its text: rejecting the deletion of a cell also clears the deletion of every wider cell that reaches over its columns, before anything is removed; and if an accepted deletion takes only some columns of a marked cell, because the deletion of the others is still open, the cell narrows and stays marked. A removed cell whose columns stay gives its width to its left neighbour, or to the right one if it is first; a `vMerge` that goes on below it starts again there, so it never goes on in that neighbour. Then `repairTable` runs once per changed table.
4. **Paragraph marks,** from the last to the first. When a mark goes away (accepted deletion or rejected insertion), the paragraph joins the next one by the join policy in 5.5. This comes after step 3, so that paragraphs around a removed table are neighbours again.

Edge rules:

- If a mark goes away but what follows is not a paragraph under the same parent (a table, an opaque block, the start or end of a `Wrapper` or `FieldBlock`, the end of the cell or story), there is nothing to join. If the paragraph is now empty and is not the last block of its container, it is removed. Otherwise it stays and its mark becomes untracked.
- Rejecting an inserted mark also restores the `propsChange` of the next paragraph if it has the same `RevisionInfo`; accepting it drops that record. This holds even if the filter names only insertions.
- Rejecting an inserted table row that contains text someone else inserted removes that text too, except that of a merged cell that goes on in rows that stay.
- A row or cell whose text is all in the range is covered with its last paragraph end too, so nothing in it stays marked.
- Resolving part of a run splits the run.
- Resolving a paragraph-crossing deletion by selection affects only what is selected.

Two properties are tested on random edits: `rejectAll(tracked(edit)) == original` and `acceptAll(tracked(edit)) == untracked(edit)`, starting from documents without revisions, for text, paragraph, row and formatting commands. The second one leaves out deletions that cover a whole `Wrapper`, `FieldBlock` or opaque block (6.4). Comparison ignores block IDs. For a replacement, the second property also ignores the ranges of anchors: tracked, the new text comes after the deleted text and so after an anchor that ends there; untracked, it takes the place of the old text inside the anchor. For a replacement, an old anchor may also be left only in one of the two results. The first property includes the anchors that were there before. Anchors and comments that a paste brings are not tracked: rejecting it can leave an anchor that covers no text, which is not visible. Its notes go with their references. A comment that was added stays, with its range.

### 6.6 Moves

Imported moves are kept: `move` links the `deleted` and `inserted` halves. They are shown as moves, and accept or reject acts on both halves at once, in one transaction, even if only one half is selected. If an edit leaves only one half, it is exported as a plain insertion or deletion. **(P)** We do not create moves: moving text with tracking on gives a deletion and an insertion. The brief asks for insertions, deletions and formatting changes only.

### 6.7 Views

`RevisionView` is `AllMarkup` or `Final` (deleted text hidden, inserted text plain). It is a layout input, not document state. **(P)** "Original" view is left out.

## 7. Layout (`src/layout`)

### 7.1 Pipeline

```
Document snapshot + derived data (labels, field values) + RevisionView
  -> InlineContent per paragraph: display text + offset map            (cached by paragraph pointer)
  -> ShapedText per paragraph: clusters, break opportunities           (cached)
  -> flow through regions: lines, rows, notes, floats -> PageLayout    (reused through checkpoints)
  -> LayoutState: immutable list of shared pages
```

Everything is in EMU and independent of zoom. Zoom only scales painting, so zooming never moves a line break. Font hinting is off for this reason.

**Display text.** Fields are expanded to their value, list labels are separate, and hidden text (and deleted text in `Final` view) is left out. A field value takes the look of the first run of its saved result that is neither hidden nor deleted. `inlineContent(document, paragraph, derived, view, resolver, place)` builds it. `OffsetMap` converts between display and model offsets; where several caret stops share a display place, `Side::Before` (the default) gives the first and `Side::After` the last. Caret stops exist only at model grapheme boundaries. When one glyph covers several graphemes (a ligature), caret positions divide its width evenly.

### 7.2 TextShaper

```cpp
struct FontRequest { std::u16string family; Emu size; int weight; bool italic; };
struct StyledSpan  { std::uint32_t begin, end; FontRequest font; Emu letterSpacing; std::string language; };
struct Cluster     { std::uint32_t begin; Emu advance; LineBreak breakAfter; };  // None, Allowed, Mandatory

class ShapedText;    // opaque and immutable; plain data; may be used on any thread
struct GlyphSpan   { FontId font; std::vector<std::uint32_t> glyphs; std::vector<Point> positions;
                     std::vector<std::uint32_t> clusters; bool rightToLeft; Emu advance; };
struct LineGlyphs  { std::vector<GlyphSpan> visual; Emu width, ascent, descent;     // left to right
                     /* and `clusters`, the place of each cluster, for the caret */ };

class TextShaper {                     // one instance per thread; not thread-safe
 public:
  virtual ~TextShaper() = default;
  virtual Ref<ShapedText> shape(std::u16string_view, std::span<const StyledSpan>, Direction base) = 0;
  virtual std::span<const Cluster> clusters(const ShapedText&) const = 0;              // logical order
  virtual LineGlyphs line(const ShapedText&, std::uint32_t begin, std::uint32_t end) = 0;
  virtual FontMetrics metrics(const FontRequest&) = 0;
};
```

- `QtTextShaper` (`src/platform`) uses `QTextLayout` and `QGlyphRun`, and `QTextBoundaryFinder` for break opportunities. `FakeShaper` (tests) uses fixed advances.
- Rules measured in `spikes/shaping` (Qt 6.12.1, macOS). Each one is a trap that a test must pin:
  - `QTextLine::setNumColumns` counts grapheme clusters, not UTF-16 units. Use it with `WrapAnywhere`, or Qt moves the break.
  - Take widths from glyph positions, which include kerning, not from the font's advances. Positions in right-to-left runs are not stored left to right.
  - `QGlyphRun::stringIndexes` is wrong for right-to-left text in a fallback font: a whole word maps to its first character. `QTextLine::cursorToX` is wrong at the start of a line that begins with right-to-left text. Use neither there.
  - `QTextLine::glyphRuns(position, 1)` gave correct cluster edges in every case tested. Its cost grows with line length (about 0.1 ms for a 124-character line, 178 ms for 10,000 characters on one line). So caret edges are computed on demand for one laid-out line, and measuring uses it only for right-to-left clusters.
  - `glyphRuns` returns nothing for spaces at the end of a line; `boundingRect` of a glyph run is its advance, but its ink if it has no width; emoji sequences come from a color font if there is one, whatever font was asked for; `stringIndexes` is wrong in fallback fonts for left-to-right text too.
- Text is shaped at 1000 px per em and scaled, so the rounding of each font system does not show.
- Neighbouring spans with the same font and spacing are shaped as one: a change of color, language or revision never moves text.
- Qt has no public way to pass the language of a text and takes the default `QLocale`. The app and the tests set that to the C locale before anything is shaped, so a document looks the same for every user; the user interface asks `QLocale::system()`. `StyledSpan::language` is there for a shaper that can use it (see ROADMAP).
- Breaking a line: layout sums logical advances and picks the last allowed break that fits, then calls `line()`. If the real width is larger because shaping changed at the break, it steps back one opportunity. If no opportunity fits, it breaks at a grapheme boundary, and always takes at least one cluster.
- Tabs and inline objects divide a line into segments. Each segment is shaped alone; layout orders the segments by the paragraph's direction. This is correct for tabs, which reset to the paragraph level in the bidirectional algorithm. It is an approximation for an object between two words of opposite direction.
- Justification widens spaces in `LineGlyphs`; the last line is not justified.
- Shaping results convert Qt's floating-point values to EMU once, in `QtTextShaper`. All later arithmetic is on integers, so results are repeatable.
- `FontId` identifies a font face (family, style, size, a checksum of its `head` table, and the weight and italic that were asked for, since Qt may imitate them and the face does not tell), never a `QRawFont`. A `QRawFont` belongs to the thread that created it, so the UI thread makes its own from the `FontId`. If the checksum differs (fallback chose another face), the UI thread reshapes that line itself.
- Missing fonts: **(P)** bundle Carlito, Caladea and the Liberation fonts as metric-compatible substitutes for common Office fonts. The document keeps the original font name. Licenses are checked before adding.

### 7.3 Regions and break state

```cpp
struct Region {                        // a rectangle that receives flowing content
  RegionId id;  RegionKind kind;       // Body, NoteArea, Header, Footer, Cell
  Rect rect;                           // on the page
  std::vector<Exclusion> exclusions;   // areas text must avoid: floats, with distance and wrap side
};

struct ParagraphBreak { std::uint32_t offset; std::uint32_t linesBefore; };  // text offset: widths may differ
struct TableBreak     { std::uint32_t row; std::vector<BreakState> cells; bool insideRow; };
struct ContainerBreak { std::uint32_t child; std::unique_ptr<BreakState> inner; };   // cell, Wrapper, FieldBlock
struct BreakState     { std::variant<std::monostate, ParagraphBreak, TableBreak, ContainerBreak> at; };

enum class FlowStatus { Done, Split, NothingFits };
struct FlowResult { FlowStatus status; Ref<Fragment> fragment; BreakState next; Emu used;
                    std::vector<NoteUse> notes; std::vector<FloatUse> floats; };

FlowResult flowBlock(const Block&, const BreakState& from, Region&, Emu y, FlowContext&);
```

(The recursive types need indirection in real code.) In a `BreakState`, `monostate` means "not started". A finished cell in a split row is `ContainerBreak{child = number of children, inner = null}` and flows as empty.

`Fragment` is an immutable tree of positioned lines, rows, cells, images and placeholders. Each keeps its `BlockId` and text range, which serve hit-testing, caret geometry and painting.

**In M2** nothing nests on a page yet, so its items are a flat list of paragraphs and opaque boxes, `Builder::step()` places one of them, and a checkpoint holds the block ID, the text offset and the count of numbered notes before it. 

**Since M3** a page has flat lists of fragments, cells and border lines, each at its place on the page; a cell names the cell around it. Painting and clicks so need no recursion; layout recurses, bounded by `DocumentLimits::blockNesting`. A table row is the unit of paging, of remembering and of comparing, and `BreakState` says for each cell where it goes on. Fragments, cells and border lines carry the `RegionKind` they are in: body, header or footer.

**Since M5** `PageLayout::columns` lists the columns of the body in reading order, each with its rectangle and band; a band is the row of columns of one section on that page. Fragments and cells name their column.

**Page builder.** For each page: choose the section's page template; lay out header and footer into their regions (a tall header pushes the body down, a tall footer up; the body keeps at least a third of the page, and what then does not fit of a header or footer is cut off, `Region::isCut`); create one body region per column; flow blocks region by region. A page is finished when its last region is full or a page or section break is reached.

**Progress rule.** Each new empty page places at least one line, row part, or object, even if it overflows. Repeated header rows and carried notes do not count as progress for a table row (7.7). Hence every document ends in finitely many pages.

**Keeping together.** `keepNext`, `keepLines`, widow and orphan control (at least 2 lines) work by backtracking: the builder remembers the last allowed break in the region and returns to it. If the region holds no allowed break, it breaks where it is. Backtracking only removes content from a page.

**Hidden paragraphs.** A paragraph without visible text and with a hidden mark takes no line, no space, no page break and no box. If the document shows no other paragraph, the last one is an empty line. A caret in a hidden paragraph is shown at the end of the visible one before it, else at the start of the next.

**Boxes.** Neighbours share one box of borders and shading if both have any, all five borders, the outer edges and the direction are equal, and they are in the same section and cell. Side borders stand outside the text; top and bottom borders take room from the page. The space between joined paragraphs has the shading of the upper one. At a page end the box is open.

### 7.4 Columns and sections (M5)

- A section gives page size, margins, columns, header and footer stories, page number start and break type (next page, continuous, even, odd).
- A continuous section starts a new row of column regions below the previous section on the same page. Its notes stand below those of the sections above it, so these regions end where the room for all notes begins (7.5).
- The section cursor descends into `Wrapper` and `FieldBlock`, because a section can end inside one.
- Columns of a section that ends with a continuous break are balanced: a binary search for the smallest common height at which the content fits, at most 10 trials, each using cached lines. If content with footnotes does not converge, the last height that fitted is used. The balanced height limits body text only, not where notes go.
- Changing page size or orientation in a continuous section forces a new page.
- At most 45 columns. Columns of given widths count instead of the number. If they would reach over the edge of the page, they shrink alike to the body. Columns without room become one.
- A paragraph that goes on in a column of another width is broken again from there. Over 5,000 letters it has the lines of the narrowest column everywhere. A table is as wide as the narrowest column allows.
- A continuous section goes on on the page if its page width and height are the same. Its side margins count at once, those above and below on its next page.
- If nothing of a section fits below the one before, it begins on the next page. Only the columns at the top of a page must take a line.
- Keep-with-next does not reach over the end of a section. The space after the last paragraph and before the first one of the next section are kept.
- A page break, or "page break before", leaves the other columns of the page empty. A column break in the last column goes to the next page.
- Only a section that is followed on the same page by a continuous one is balanced. Not the last one of the document, and not one before another kind of break.
- The line between columns is 0.5 points wide, in the middle of the gap, as high as the longest column, and only stands beside a column with text on its right.
- An even or odd section makes the number of its page fit, by adding one if need be. If the page before has a number of the same kind, an empty page comes between. It counts, belongs to the section before, has the size of the new one, and shows no header or footer. None comes before the first page.
- A page with several sections has number, header and footer of the first one. A section that begins in the middle of a page has its first page there, so the next page is not a "first page". A number that it begins anew with shows from its next page on.
- Up and Down follow the text: from the foot of a column to the head of the next one, then to the section below or the next page, as far from the left edge as before. A click in a column without text goes to the text before it.

### 7.5 Footnotes (M5)

**Where notes go.** Notes sit at the bottom of the page, under the column that refers to them, at the full column width. They never wrap around floats. They stand on the lower margin of the body. Their top may not go above the lowest float in that column. On a page with a continuous section change they are in reading order: the notes of the earlier section move up by the height of those of the later one. The columns of the earlier section end above the later section, so they do not shrink, and the later section has the same room in either order. If the notes that move up would reach into text of another column of the later section, its columns are filled once more with a limit: the text may be as high as what is left beside the notes, and the notes no higher than they were.

**How they are charged.** The page-break problem is that a note takes space, which may push its own reference to the next page, which would free the space again. The rule that ends this:

1. A line is charged with its own height **plus** the minimum of each new note it refers to: the separator if it is the first, and the note's first line (the whole note if it has fewer than 3 lines).
2. If that total does not fit, or the note minimum does not fit in the note area, the line and all following content go to the next region. The space stays empty. The builder never returns to try the line again without its note.
3. Notes that fit take the space. If the rest of a note does not fit, it is split and the remainder is **carried** to the next region.
4. Carried notes are placed first in the next region, using at most its height minus one body line, or minus the least part of a row with its repeated header. More is carried on. If nothing of them fits beside that, the region has only notes, and the text waits.
5. If the first line of an empty page does not fit with its note, the line is placed anyway and its whole note is carried.

Available body height only shrinks while a region is filled, and refused lines are not retried, so one pass is enough. Each region takes at least one body line or one carried note line, so it terminates.

What else holds:

- While notes are left, a line that has notes of its own waits for the next region if these cannot all begin beside them. A region can so have only notes, and does if the text has ended. So the notes that are left are always those of one line or one row part, and the checkpoint keeps them (7.9).
- A note of fewer than 3 lines is not split, unless it does not fit on a page of its own.
- A part of a row is as high as fits together with its notes: found by halving, at most 8 trials. The notes stand below the row in the order of its cells. A repeated header row has its notes once.
- A note of a merged cell is on the page of its reference, which can be beside later rows of the group and before or behind the notes of these. So numbers, which follow the document, need not be in order over the pages of one group. While rows of a group go on, what is beside a waiting line goes on too.
- Where the text ends, at a page break or at the end of a section, the notes that are left still go on in the next columns of the page.
- A section begins below another one only if no note is left. A balanced section fits only if none of its notes is left.
- Above the notes is a line, 2 inches long, or as wide as the column over notes that go on from another place, in the middle of 9 points. A separator of the file that is more than a line is kept and told, and not shown.
- A note is broken into lines as a story of its own. If it goes on in a column of another width, its lines from there on are broken again.
- Numbers follow the order of the text. Format, start and restart are those of the section, and those of the document for what it does not say. The start counts for the first section, and for each section that begins anew. A restart per page is shown as continuous in 1.0, and preserved. A format without numbers shows digits. A reference with a mark of its own shows nothing itself, since its mark is text beside it.
- The number in front of a note is a label of its first paragraph, not text of the note. A note that begins with a table shows none.
- Two references to one note show it twice. References in headers, footers and notes show only their number.

### 7.6 Floating images (M5)

- A float has an anchor paragraph and a position relative to page, margin, column or paragraph. Wrap modes: square, top-and-bottom, in front, behind. Tight and through are laid out as square and keep their docx value.
- When the anchor paragraph is placed, the float's rectangle is computed, moved up or sideways if needed to stay on the page, and added as an exclusion to every body region it touches.
- **Feedback:** the exclusion may cover lines or notes already placed on this page. Then the page restarts from its checkpoint with this exclusion known from the start. The float is now **pinned** to this page, even if its anchor moves to the next one. A float causes at most one restart, and a page at most 16; after that, later floats are placed without a restart. So it terminates. Pinning can leave an image one page before its anchor; Word would sometimes choose differently.
- A line beside a float is cut into segments left and right of the exclusions. Segments under 1 inch are not used. If tall content makes the line touch another exclusion, the line is recomputed with the greater height, at most 3 times, then moved below the exclusion.
- Floats in a cell are placed and wrapped within that cell. Floats in headers create exclusions for the header only.

**As built:**

- **Place in the text.** Where the float is in the text, its line has an `Anchor` part without width. It breaks no word, and the caret goes around it in one step.
- **Position.** Its vertical place counts from the top of the paragraph, or of the part of it on this page. A position by a line counts as one by the paragraph, one by a letter as one by the column, and inside and outside as left and right. Distances are cut at the longest length that layout takes.
- **Lines.** Each segment is aligned and justified alone. Indents and labels count from a float beside the start of the line, tab stops from the edge of the column. A line for which no segment has room for its first word goes below the lowest float beside it. Boxes of paragraphs keep the full width.
- **With its paragraph.** A float gets its place only if its line would stay in the column without it. If the line moves on anyway, for widow control, lines or paragraphs that are kept together, or a note, the float goes with it. This is found out before the float has its place, by filling the rest of the column once without new floats, so the page is not begun again for it. Pinning is left for a float that itself moves its line.
- **Rows and objects.** A row of a table goes below the floats that it would touch, and so does a block that we show as a box.
- **Notes.** They end below the lowest float that takes room in their column. A float in the first line of a column is known before the notes that are left are placed.
- **Full pages.** A float that leaves no room has its page alone, and the text goes on behind it. Of the floats that take room, a page or cell lays text around 200; more of them lie over the text.
- **Balanced columns** (7.4) keep the floats where they were found first. Each trial is a step of the job.
- **Cells.** A float that takes room does not begin above its paragraph, makes the cell as high as it is, and goes to the next page with its line. If a line cannot stand anywhere else, it goes through the float. One in a repeated header row repeats with it.
- **Headers and footers** do not get higher for a float. They are on every page that shows the story, at the same place.
- **Order.** Behind the text, then the text, then all others; in each group those of headers and footers first, then by `stackOrder`, then by their place in the text. A click means the one that shows there. A line of the text has the clicks over the whole width of its column, also behind its end and if it is empty: a picture behind the text gets those where no line is, and all of them with Ctrl (on macOS Command).
- `PlacedFloat` holds the picture, its rectangle, its place in the text, and the point that a position by column and paragraph counts from (`from`). A picture that is dragged to a point, or leaves its line, gets `point - from`.

### 7.7 Tables (M3; merged cells M5)

- Column widths: fixed layout uses the grid. Autofit uses minimum and preferred content widths, computed once per paragraph pointer, then distributes. The result is stored with the table's layout (`TableWidths`) for 7.9. Tables over 5,000 cells use the grid widths **(P)**, to bound the time.
- A row flows each cell into a `Cell` region of the remaining height and gets one `BreakState` per cell. If any cell is split, the row is split and continues on the next page. If no cell makes progress, the whole row moves. `cantSplit` rows move whole, with the exception below.
- Header rows repeat on each page. They are dropped if they take more than half the region.
- If a row does not fit on a new page below the repeated header, the header is dropped for that page. If the row still does not fit, it is split, even if it is `cantSplit`.
- `TableGrid` turns `vMerge` cells into rectangles. A vertical merge's content is one flow across its rows; missing height is added to the last row. If a page break falls inside, the break state of the merged cell continues in the next row part.
- While a merged cell goes on in a next row, no row gets higher for its text, except that the first one has room for a line. If a page ends between two of its rows, it has a border there, and its text begins at the top on both sides. A page on which only a low row of it fits can have none of its text. It has one box on each page, with the numbers of the rows there.
- A header row whose cell is merged with rows below that are no headers repeats without those: all of the text of that cell is in it.
- **Borders:** a cell's own border beats the table's, also if it is "none". Of two cells the heavier wins: lines times the number of the style, then the order of the style list, then the width, then the darker color, then the first. The rule is in `core/style/shown_border.h`, for layout and for the commands. Borders beside a cell take no room; those above a row are in the row.
- Space before a paragraph and cell margins that are higher than the page give way to the text, as in the body.
- In cells, page breaks and the rules for keeping lines together do not count. If all rows are headers, none repeat.
- Nested tables use the same code. A row's height never depends on later pages.

### 7.8 Page numbers and convergence

Page numbers can change text width, which can change pagination.

1. Lay out with the values from the previous layout (after import: the cached results).
2. Compute new values from the result. If all displayed values are equal, stop.
3. Otherwise mark the paragraphs with changed values as dirty and repeat from the first of them.
4. From pass 3 on, each page-dependent field is given a width that never shrinks, the maximum so far, and no line breaks inside it.
5. After 5 passes, stop, and correct the numbers once in the room they have. They are always those of the final pages; only their reserved width can then be slightly wrong.

The UI thread does the first pass with the last known numbers, after opening those saved in the file; the worker does the others. `nextDerivedData(document, before)` carries `pageValues` over, `computeDerivedData` does not. The document does not change: no transaction, no undo step.

A document can have two stable results: a reference that says 9 keeps its target on page 9, and one that says 10 pushes it to page 10. Either is valid; which one appears depends on the starting values.

Header and footer fields are handled per page: headers are laid out per (story, page number, page count). A changed page count only touches pages that show it.

**Geometry.** A story shows on many pages, so `caretRect`, `selectionRects` and `moveCaret` take the page the person is at and answer for the nearest page that shows the story. `hitTest(page, point, region)` looks in one region; `areaAt(page, point)` says which region, section, `PagePart` and story a point is in. Text that is cut off has no caret, and no key or click leads there; a line whose top still shows is not cut off. A note is asked in the same way, over all of its pages: the keys stay in it, `hitTest` can be told to stay in one note, and `acrossNote` leads from a reference to its note and back. A page number in a note is that of the page where the text stands.

### 7.9 Incremental layout

```cpp
struct FloatKey   { BlockId anchor; std::uint32_t objectIndex; };
struct Checkpoint {                     // everything that influences the content of a page from its start
  BlockCursor cursor; BreakState at; std::uint32_t column;
  SectionCursor section;                // compared by the SectionProps value, not by index
  std::vector<NoteCarry> carriedNotes;  PageParity parity;
  std::vector<FloatKey> floatsAlreadyPlaced;   // pinned to an earlier page, anchor still ahead
};
struct PageLayout  { Checkpoint start, end; std::vector<PlacedFragment> items; bool usesPageNumber; };
struct LayoutState { DocumentRef doc; std::vector<Ref<PageLayout>> pages; TableWidthMap tableWidths;
                     std::size_t cleanPages; bool complete; };   // cleanPages: valid pages counted from the start
```

**In M2** a checkpoint is smaller (7.3) and also holds the lines before it, whether it is behind a break, and the section. `LayoutState` holds the document, its derived data, the list of leaves, the pages and how far it reaches. `LayoutJob` compares the leaves at the front and the back of both documents, so two distant edits in one step fill all pages in between; their lines come from the cache. A numbered note changes the count on all later pages, so they are filled again too.

**In M5** it has neither `column` nor `parity`: a page starts in the first column, and whether an empty page is needed is worked out from the numbers when pages are reused. `NotesLeft` are the notes of the last line or row part of the page before that are still to come, and where the first of them goes on. A state with these can only be reused if their texts are the same.

**Base.** The controller keeps the last **complete** state and, while the worker runs, a partial one. Dirty blocks are always computed against the document of the complete state, and only its pages may be reused after the stop point. A partial state is for display. In addition, its clean prefix (`cleanPages`) may be kept, up to the start page found by comparing its own document with the new one. Without this rule, a second edit made before the worker finishes would mix pages of two documents.

**What is dirty.** The lists of leaves (paragraphs and opaque blocks) of the old and the new version are compared by pointer from the front and from the back, so no command has to report what it touched. This takes time by the size of the document: 0.04 ms for 3,000 paragraphs, 1.5 ms for 100,000. Also dirty:

| Change | Dirty |
|---|---|
| Derived label or field value | The paragraph that shows it |
| Section added, removed, or its range or `SectionProps` changed (`finalSection` included) | The section's first block; also the last page of the previous section if the break type changed |
| Layout-relevant setting (odd and even headers, note settings) | The whole document |
| Header or footer story | Every page that uses it |
| Column widths of a table, recomputed after an edit inside it | The table from its first row, if they differ from the stored widths. If equal, only the changed row |

**Where to start.** At the earliest of these pages, for each dirty block in its old and new form:

- the page where the block begins, or one page earlier if it belongs to the first unbreakable group of that page (including a keep-with-next chain), because the group might now fit there;
- any page that holds a float anchored in the block;
- for a block in a note story, the page found as if the paragraph with the reference were dirty. A page that only shows the rest of a note is found by the notes in its checkpoint.

**When to stop.** At the start of a new page, if no dirty block remains ahead and the checkpoint equals the start of some old page, all old pages from there on are reused. If the page starts in merged cells, that also needs all blocks to be the same from the first of their rows on, since the text of the cells comes from there. A changed odd or even parity counts as a difference when headers or margins differ.

**Reused pages that change.** If the page number or page count shifted, reused pages that show it are laid out again, and so are pages with a changed header. Such a page can hold less than before, for example when its header wraps to a second line. So its new `end` is compared with the `start` of the next reused page. If they differ, normal layout continues from there until the stop rule holds again.

- Style or default changes invalidate by effective properties: the cache key includes the resolved properties, so unaffected paragraphs keep their shapes.

### 7.10 Threads

| Thread | Work |
|---|---|
| UI | Input, commands, transactions, layout of the edited page (budget 6 ms), painting |
| Layout worker (1) | The remaining pages, convergence passes, first layout after opening |
| I/O worker (1) | Import, export, autosave, from snapshots |
| Spell worker (1, M6) | Checks paragraphs, keyed by paragraph pointer |

- After a transaction, the UI thread lays out from the start page until layout stabilises, the end of the visible pages, or the budget. It shows that result at once. The rest goes to the worker as a job: snapshot, previous state, generation number.
- A new edit raises the generation. The worker checks it after every paragraph and abandons old jobs. Shaping results are kept; they are pure functions of their key. The worker starts after 50 ms without an edit, so continuous typing does not waste work.
- Results return as immutable `LayoutState` through a queued call. A result with an old generation is dropped.
- **No provisional page.** If the budget ends before the edited page is reached, the UI thread goes on up to that page. Typing is then slower but correct. This is rare: lines of unchanged paragraphs come from the shared store, so a key on the last pages right after one that moves all lines takes 3 ms on 99 pages. The known exception is a key far down within the first quarter of a second after a style change: 195 ms, because every line is new. To be measured again when tables arrive (M3).
- If one paragraph needs more than the budget, the UI thread finishes that paragraph anyway. Typing is then slower but correct.
- Pages not yet recomputed are shown in their old form. If the user acts on one (click, caret move), the UI thread lays out up to it with a wait cursor after 200 ms.
- Each thread has its own shaper. The broken lines are shared, in a `LineStore` protected by a mutex held only for lookup and insert, limited to 128 MB. When it is full, lines go that the newest document does not have; if that is not enough, new lines are not kept, so a pass over a larger document shapes what does not fit. The shaped text of table cells is kept as well (`ShapedStore`, about 32 MB), and lines know in which other widths they stay the same, so that a column that gets wider costs little.
- Use `std::jthread`. Do not use `std::atomic<std::shared_ptr>`: the current Apple toolchain rejects it. Use a mutex.

## 8. Files (`src/io`)

### 8.1 Interfaces and loss report

```cpp
enum class LossSeverity { Preserved, Approximated, Lost };
struct LossItem   { LossSeverity severity; LossCode code; std::u16string detail; int count; std::optional<Position> first; };
struct LossReport { std::vector<LossItem> items; bool hasLoss() const; };

struct ImportResult { Document document; LossReport report; };
class Importer { public: virtual ~Importer() = default;
  virtual Result<ImportResult> read(ByteSource&, const Limits&, const CancelToken&) = 0; };

class Exporter { public: virtual ~Exporter() = default;     // writes to a sink; never touches the target file
  virtual Result<LossReport> write(const Document&, const ExportContext&, ByteSink&, const CancelToken&) = 0; };
```

`ExportContext` carries field values, page values of a finished layout and the document title. `PdfExporter` additionally takes a complete `LayoutState`. File selection is by content first (ZIP or OLE goes to the `.docx` importer, which says what is wrong with it; `{\rtf`), then by extension. `CancelToken` is `std::stop_token`. A `ByteSource` reads at an offset. A `LossReport` counts equal things together, lists at most 200 and counts the rest as one.

The report comes from the real write, so it cannot disagree with it. The save sequence is in 8.7.

### 8.2 docx package

`OpcPackage` keeps the original parts (compressed bytes), content types and relationships.

| Part | On save |
|---|---|
| `document`, headers, footers, `footnotes`, `comments` and its companion parts, `numbering`, `styles` | Written from the model, unknown pieces included. A damaged original stays, unless the document has content for the part (`Lost`) |
| `settings` | Original bytes, unless one of the settings we own changed (tracking, odd and even headers, note settings): then only that |
| `docProps/core` | Original, with modified date and last author changed. If the author is not known, `cp:lastModifiedBy` goes when the date changes: whoever is named there did not make this change. `docProps/app` unchanged |
| `endnotes`, `people` | Original bytes, without the endnotes and the names of people that went with deleted text or comments |
| Media | Original bytes for unchanged images; new parts for new images; unreferenced images dropped |
| Everything else (theme, fonts, custom XML, charts, embedded files, glossary) | Copied byte for byte, with its relationships, unless only deleted content led to it (8.4) |
| Digital signatures | Removed, because any change breaks them. Reported as `Lost` |

Style IDs, numbering IDs, note IDs and comment IDs from the file are kept, and relationship IDs where the content stays in its part (8.4). New ones get unused values. `w:rsid*`, `w14:paraId`, `w14:textId`, `w:lastRenderedPageBreak`, `w:proofErr` and the `w:id` of changes and ranges are dropped without a report. The look of runs that show nothing, such as those with the code of a field or the mark of a comment, is not reported. The look of the number in a note is kept with the note (`Story::numberLook`; `hasNumber` is false if the file's note had none). A path with a drive letter or `\\` in front is written with `file:///`; its backslashes stay, a space becomes `%20` and `%` becomes `%25`; the model keeps the address as it was typed or read. Links for which the file has no room for another relationship are written as HYPERLINK fields. The `w14:paraId` of the last paragraph of a comment is kept in `docxParagraphId`. Drawing and content control IDs are renumbered when duplicated.

Not opened, with a clear message: encrypted files and `.doc` (both start with the OLE signature), `.docm`, and Strict Open XML. **(P)** Macros are out of scope, and Strict uses other namespaces throughout, so opaque content would be mixed. Files with a DOCTYPE are rejected. Templates (`.dotx`) open.

A package is unpacked once when it is opened, to check every CRC and the limits on real output. A damaged part other than the main part, its relationships, the content types and the package relationships is marked, kept and written with the same bytes. The order and the dates in the ZIP are ours, so the same document gives the same file.

### 8.3 docx mapping

| docx | Model |
|---|---|
| `w:p`, `w:pPr` | `Paragraph`, `ParagraphProps` |
| `w:r`, `w:rPr`, `w:t`, `w:tab`, `w:br`, `w:cr` | text, `Run`, `Break` for page and column breaks |
| `w:sym` with a font and the code of one character | that character, with `RunProps::symbolFont`; otherwise an `OpaqueInline`. A private-use character in `w:t` stays one |
| `w:pPr/w:rPr` | `ParagraphMark.props` and `.marks` |
| `w:pPr/w:sectPr`; last `w:body/w:sectPr` | `mark.sectionBreak`; `Document.finalSection` |
| `w:tbl`, `w:tr`, `w:tc`, `w:gridSpan`, `w:vMerge`, `w:hMerge` (read only) | `Table`, `Row`, `Cell` |
| `w:hyperlink`, `HYPERLINK` field | `Run.link` |
| `w:fldSimple`, `w:fldChar` groups | `Field`, `FieldBlock`, one `OpaqueInline`, or paired markers, by the table in 4.6 |
| `w:bookmarkStart` / `End` | `Bookmark` anchor |
| `w:commentRangeStart` / `End`, `w:commentReference` | `CommentRange` anchor and `CommentTable` |
| `w:footnoteReference`, `footnotes.xml` | `NoteRef` and a Footnote story. Separator notes are preserved |
| `wp:inline`, `wp:anchor` with `pic:pic` | `Image` |
| `w:sdt` around blocks; inside a paragraph; around `w:tr` or `w:tc` | `Wrapper`; `InlineWrapper` anchor; `shells` of the rows or cells, regrouped by the writer |
| `w:ins`, `w:del` + `w:delText` around runs | `marks.inserted`, `marks.deleted` |
| `w:ins` containing `w:del` | both marks on the run |
| `w:pPr/w:rPr/w:ins`, `w:del` | marks on the paragraph mark |
| `w:rPrChange`, `w:pPrChange` | `marks.formatted`, `Paragraph.propsChange`; unknown old properties kept |
| `w:trPr/w:ins`, `w:del`; `w:tcPr/w:cellIns`, `w:cellDel` | `Row.marks`; `Cell.marks`. The schema has a place for one mark of a cell: of both, the deletion is written (`Approximated`) |
| `w:tblPrChange`, `w:trPrChange`, `w:tcPrChange`, `w:sectPrChange` | `propsChange` on the owner (inside `SectionProps` for sections) |
| `w:moveFrom`, `w:moveTo`, with range markers paired by `w:name` | `deleted` and `inserted` with a shared `MoveId`. The exporter writes new range markers around each contiguous half |
| `w:cellMerge`, `w:numberingChange`, `w:tblGridChange` | unknown property, kept |
| `w:oMath`, `w:pict`, `w:object`, `mc:AlternateContent`, charts, shapes, `w:endnoteReference`, `w:altChunk`, `w:ruby` | opaque |

`w:pPrChange` holds paragraph properties without the mark's run properties, so the model stores the same. The writer puts every child in schema order from one table per element type (`w:pPrChange` last in `w:pPr`; `w:ins`, `w:del`, `w:moveFrom`, `w:moveTo` first in the mark's `w:rPr`; `w:rPrChange` last). Word refuses files with the wrong order, so this table has its own tests.

**Import repairs.** These files are valid or common, so they open. Each repair is reported as `Approximated`, except `w:numId="0"`, which is ordinary.

| In the file | Result |
|---|---|
| `w:tblGrid` narrower than the cells; `w:vMerge` continuation without a cell above | `repairTable` (4.3) |
| Story, cell or container that does not end with a paragraph as rule 1 of 4.3 asks | An empty paragraph is added |
| `w:numId="0"`; `w:numId` without a definition | No numbering |
| `w:pStyle`, `w:rStyle` or `w:tblStyle` naming an unknown style | Default style; the ID is kept and written back |
| Two styles with one ID | The first is kept |
| Note reference without a note; comment range without a comment | An empty note; the range is dropped |
| A row without cells; `w:hMerge`; a table without rows | Left out; the cells become one with a span; an opaque block |
| A circle of `w:basedOn` or of replies | Cut at one place |
| Two elements, IDs or relationships with one name where one is allowed | The first counts |
| A number out of range; a value that we do not have | Brought into the range; shown as the nearest one and kept |
| A range that starts or ends in the result of a field | Moved to its edge |
| `w:moveTo` without a range; `w:ins` in `w:ins` | An insertion; the outer one counts |
| Replies to replies | One level |

`w:date` is the local time as Word writes it; `w16du:dateUtc` wins if it is there. Widow control is on if nothing sets it. A field with one change around all of it is a `Field` with that mark; with changes, wrappers, links or notes inside it becomes markers.

An element that no rule of this section consumed is reported as `Lost`, so a gap in the importer cannot stay silent.

### 8.4 Unknown content

| Unknown thing | Kept as | After edits nearby | When deleted |
|---|---|---|---|
| Part | Original bytes in the package | Unaffected | A part that only deleted content led to goes with it, and undo brings it back at the next save. One that no XML ever named by a relationship ID (theme, custom XML, unknown parts) stays |
| Block element | `OpaqueBlock` | Moves with the block order | Like any selected content; undo restores it |
| Element in a run or paragraph | `OpaqueInline`, one offset unit | Moves with the text; formatting it has no effect | Same |
| Wrapper around known content | `Wrapper` or `InlineWrapper`; the inside is editable | Kept while any content remains | Removed with its content |
| Range marker pair | `OpaqueRange` anchor | Moves with the text | Collapses, is kept |
| Property child element or attribute | `UnknownProps` on its owner | Copied when the owner is split; the first owner's are kept on a join (by the join policy) | Goes with its owner. "Clear formatting" removes unknown run properties |
| Unknown parts of an image (effects, extra attributes) | Original drawing XML in `Image` | Size, position and relationship are patched into it | Goes with the image |

```cpp
struct RelationshipRef { std::string attribute, originalId, type, target; bool external; };  // one per r:* attribute
struct OpaqueXml { std::string xml; std::vector<NamespaceBinding> namespaces;
                   std::vector<RelationshipRef> relationships;       // resolved when imported
                   std::u16string label, plainText; };               // "Chart"; text for display and search
```

Relationship IDs belong to one part, so an ID alone means nothing after content moves from the body to a header. For each `r:*` attribute the writer looks for the same relationship (type, target, mode) in the part it is writing, adds it if missing, and rewrites the attribute. This also applies to the original drawing of an `Image`. A reference that was already broken in the opened file is kept as it was. A relationship whose ID the original XML of the part named and the new XML does not is dropped, and then every part that could be reached before and cannot any more. The drawing of SmartArt is named only in its data part, which is read for that. Content in a deletion that is only tracked still names its parts. The writer keeps the root's original namespace declarations and `mc:Ignorable`.

A property that is kept but makes the document look different (`w:framePr`, page borders, a turned picture) is reported as `NotShown`. So are, each kind once with its count, what later milestones will show or do: comments, tracked changes other than inserted and deleted text, a separator above the notes that is more than a line, pictures that are shown in a simpler way (tight and through wrapping, places by a letter, a line or the side of the sheet, overlap switched off, a place outside of its cell), the setting to track changes, enforced protection and locked controls. M5 and M6 remove these reports as they add the features. `mc:AlternateContent` around a property is read from its Fallback by the same rules and kept inside the known child.

| Path in `UnknownProps` | Meaning |
|---|---|
| Attribute, `""` | On the element of the owner itself |
| Attribute, `w:pBdr/w:top` or `w:tabs/w:tab[2 of 3]` | On that child; position and number where names may repeat, and written only while there are as many |
| Element | A child of the owner's element; deeper content comes in its known parents, to be merged into them |
| Attribute that the model also has a value for | Written only while the reader would still make the model's value from it |

An opaque item is drawn as a grey box with its label and size when known, or its fallback picture when that is PNG or JPEG. It can be selected, copied within the document, and deleted, not edited.

A content control bound to custom XML (`w:dataBinding` or `w15:dataBinding`) is overwritten by Word from that XML when the file is opened. If the user changed its text, the exporter removes the binding and reports it as `Lost`, so the save dialog names it. It also removes the control's placeholder flag (`w:showingPlcHdr`) and the stored value of a date, list or check box (`w:fullDate`, `w:lastValue`, `w14:checked`). Of these it reports only `w14:checked`, as `Lost`: without it a box is not ticked.

**When the user is told:**

1. On opening, a bar above the page if anything is opaque, approximated or unsupported in rendering: "This document contains 3 items that can be kept but not edited", with details in plain words. Tracking and protection that have no effect here get a sentence of their own in the same bar. No dialog.
2. On deleting a visible opaque item: nothing special; it is visible and undo works. Deleting an **invisible** one (a zero-size marker) as part of a selection is reported in the status bar.
3. On saving, a dialog **before** the target is replaced, whenever the report has a `Lost` item not yet accepted. For Markdown, RTF and text, which always lose something, it lists what is lost and offers to save as `.docx` instead. "Do not ask again for this document" holds until a new kind of loss appears.

### 8.5 Other formats (M4)

| Format | Read | Write | Lost on write |
|---|---|---|---|
| Markdown | CommonMark plus GitHub tables and strikethrough, via md4c (MIT) **(P)**. Headings, lists, quotes, code, emphasis, links, local images map to styles and lists. Raw HTML becomes literal text, and so does markup of other programs (footnotes, alerts, `:::`, formulas); it is told if a save changes it | Own writer; one normal form. Front matter (`---` in the first line, no blank line behind it, to the next `---` or `...`) and link definitions that nothing uses are kept | Fonts, sizes, colours, page setup, page breaks, headers, comments, notes, merged cells, blocks in cells, titles of pictures. Changes are written as accepted |
| RTF | Own reader: text, fonts, colours, character and paragraph formatting, styles, lists, simple tables, PNG and JPEG images, links. Unknown destinations (`\*`) skipped and reported. East Asian code pages without `\u` are not read: U+FFFD, told as lost | Own writer for the same subset, Unicode as `\u` with fallback | Tracked changes (written as accepted), comments, notes, headers and footers, bookmarks, fields and content controls (their text stays), floats (written inline), tables in tables (lines), columns, page setup of later sections, unknown content |
| Text | UTF-8 with or without BOM, of which at most 1 byte in 1,000 may be broken if it has other characters than ASCII; UTF-16 with BOM; else Windows-1252 | Encoding, BOM and line ends of the file, else UTF-8 without BOM and LF. The first save asks if the encoding was guessed, line ends were mixed or characters were lost | All formatting; images |
| PDF | no | From `LayoutState` through `QPdfWriter` and the shared page painter; fonts embedded | Content that shows as a grey box; pictures that cannot be read |

- Local images named in a Markdown file are loaded only from the file's folder or below, after resolving symbolic links. Remote images are never fetched; the link is kept as text.
- PDF has no clickable links or outline in 1.0 **(P)**: the public `QPdfWriter` interface in Qt 6.12 does not offer them, and a second PDF library is a large dependency.
- PDF and printing use `AllMarkup` or `Final` as chosen in the dialog, default `Final`. Printing uses the same painter on `QPrinter`.
- Clipboard: M2 in-app slices and plain text. M4 adds RTF both ways for other apps. A paste takes our own content first, then local files, then RTF, then pictures and text. RTF has the limits of a paste of text; if it has lost characters, or has nothing to show, what is offered beside it counts. **(P)** HTML paste is not in 1.0: an HTML and CSS reader is a project of its own.

### 8.6 Limits for opened files

All are constants in one `Limits` struct (which contains core's `DocumentLimits`, 5.5), enforced on real output, not on sizes the file claims. Exceeding a limit is a clean error that names the limit. The docx writer has the same limits for the size and nodes of a part, the total size, and the number of parts and relationships, so that no save or autosave writes a file that cannot be opened. All values are **(P)**: far above real documents, low enough to bound memory. There is no limit on the compression ratio: large tables of similar cells legitimately exceed any useful value, and the absolute sizes already bound memory.

| Limit | Value |
|---|---|
| File size: docx / RTF / Markdown and text | 512 MB / 256 MB / 64 MB |
| Total decompressed size | 1 GB |
| One XML part, decompressed | 128 MB |
| One media part | 256 MB |
| Number of ZIP entries | 10,000 |
| XML depth / nodes per part | 256 / 5 million (elements, attributes, namespace declarations, texts, CDATA, comments, processing instructions) |
| Namespace declarations in force at one place | 256 |
| Block nesting (tables, wrappers) | 32 |
| Relationships per package | 20,000 |
| Field nesting; style chain depth | 32; 64 |
| Blocks in all stories (paragraphs, tables, rows, cells, wrappers, opaque blocks) | 1 million |
| Runs, breaks, objects and marks of changes in all stories | 5 million |
| What the reader copies or makes for kept content | 256 MB |
| Table columns | 1,024 |
| RTF group depth | 256 |
| Image dimensions for decoding | 100 megapixels, checked from the header first |

- Files are never extracted to disk. Part names are normalised; names that are absolute or contain `..`, a backslash, a drive letter or NUL reject the file, as do duplicates ignoring case. Names are compared after decoding %XX. Names that are not UTF-8 and do not claim to be are read as code page 437 and written as UTF-8. A name that ends in `/` is a folder if its real content is empty; otherwise the file is refused. So are entries whose packed bytes together exceed the file.
- XML is parsed by pugixml, which does not load external entities. Any DOCTYPE is rejected before parsing. Parts are UTF-8 or UTF-16, and a declared encoding must be the real one (ASCII counts as UTF-8); characters that XML 1.0 forbids, repeated attributes, undeclared prefixes and text outside the root are refused. An iterative pass checks depth before any recursive code runs.
- Numbers are parsed with range checks and clamped: font size 1 to 1638 pt, indents and spacing ±22 inches, page size 0.1 to 22 inches.
- Image formats decoded: PNG, JPEG, GIF (first frame), BMP, WebP if available. Others (EMF, WMF, SVG, TIFF) are kept and shown as placeholders. External image links are kept and never fetched.
- A clicked link shows its full target and opens only on confirmation, through the system browser, for `http`, `https` and `mailto`. Other schemes are not opened.

### 8.7 Safe saving, autosave, recovery (M4)

**Save sequence:**

1. Take a save snapshot (5.3).
2. Export it into **our own** temporary file in the app data folder.
3. For docx, verify the temporary file:
   - Check the ZIP directory and every CRC.
   - Scan each XML part we wrote for characters and character references that XML 1.0 forbids.
   - Every `r:*` attribute and `o:relid` in those parts resolves to a relationship of the expected type. Every footnote, endnote and comment that they refer to is in its part, and every comment range has its reference. What already led nowhere on import may stay so.
   - Run our importer. It must succeed, without a loss that opening the original did not have too.
   - The two documents have the same body, headers, footers, notes and comments. For each of these, compared in their order: the text; the paragraphs, table rows and cells; and a sign for each picture, kept object or block, and note reference. The number of comments on it is compared too. The rule is one of its own and does not use what the writer decided to leave out.
   - Not compared: formatting; what is in a field, since a save updates it, except the text of a link; page and column breaks; empty paragraphs right behind a table of contents or another field that goes over paragraphs, since the reader can end it elsewhere; and which picture or object it is.

   **(P)** This costs about the time of an open, on the I/O worker, and catches writer bugs before they reach the user's file.
4. If the report has a `Lost` item the user has not accepted for this document, ask: Save, Save a copy, Cancel.
5. Stream the verified bytes into a `QSaveFile` for the target, with direct-write fallback off, and compare the hash of what was written with the verified one.
6. If the target changed on disk since it was opened or last saved (size, time, then hash), ask before replacing it.
7. `commit()`, which flushes and renames in one call. Then `markSaved` with the snapshot's `StateId`.

`QSaveFile` itself cannot be verified: its temporary file cannot be read back, and its `fileName()` is the target with the **old** content. M4 checks the flush, permissions and symbolic links on each system. If the target's folder does not allow the save, it fails with an explanation and offers another place. On macOS the new file gets the extended attributes of the old one. We never write into the existing file. If verification fails, the target stays untouched and the message names the reason, including a size limit from 8.6.

- **Autosave:** 15 s after the first unsaved change, and then at most every 15 s while changes continue. It exports a snapshot to `<app data>/recovery/<uuid>.docx` through a `QSaveFile`, and then a small JSON file the same way, so a crash during autosave leaves the previous good copy. The JSON holds the original path, time, hash of the original, pending and accepted loss items, and the partial-import flag (section 11). It never touches the user's file. The interval begins with the first unsaved change, and while changes continue with the beginning of the last copy; no copy begins before the last one has ended. The greatest loss is one interval plus the time of one write (about 15.5 s for 100 pages with 29 photos on the owner's Mac); if a write takes longer than the interval, it is two writes. It must stay under a minute; the kill test measures it. A copy larger than the import limit is a failure like a full disk. After a save under another name, the JSON names the new file before the next copy is written. The JSON has the hash of the document that it was written with; if it does not fit, the document is opened all the same and the bar says that something may be missing. The loss items are kept as `FileState::missing` and asked about at the next save.
- **Recovery:** the running app holds a `QLockFile` per entry, with stale time 0. At launch, entries whose lock can be taken are offered with name and time: open, or discard. Process IDs are not compared by us, because the system reuses them. A recovered document opens as modified, linked to its original path, with the loss items and the partial-import flag restored; otherwise a signature lost in the recovery file would never be announced. One dialog lists them: Open, Discard, Decide Later. What cannot be read stays and says why. The JSON file of a text or Markdown document also has its format, encoding, BOM, line end, front matter, link definitions, and address and hash of each picture, so that it is saved as the file it was.
- An entry is removed after a successful save, unless its snapshot was taken later than the saved one, and on a normal close. It is never removed because reading it failed.
- Autosave failure (disk full) shows a persistent bar, since the user believes they are protected.

## 9. Targets and dependency rules (M0)

```
de_core ------------- utf8proc
de_layout ----------- de_core
de_io_base ---------- de_core                      (interfaces, limits, loss report)
de_io_docx ---------- de_io_base, pugixml, miniz
de_io_markdown ------ de_io_base, md4c
de_io_rtf, de_io_text de_io_base
de_platform --------- de_core, de_layout, de_io_base, Qt6::Gui, Hunspell   (QtTextShaper, PagePainter, images, files)
de_io_pdf ----------- de_io_base, de_layout, de_platform, Qt6::Gui
de_app -------------- all of the above, Qt6::Widgets, Qt6::PrintSupport, Qt6::Svg (icons only)
editions ----------- de_app                        (main only)
```

All third-party links are `PRIVATE`. Three checks make a violation fail the build:

1. **Linking:** each target is created with `de_add_library(name ALLOWED ...)`. At the end of configuration it reads the real `LINK_LIBRARIES` and `INTERFACE_LINK_LIBRARIES` and stops with an error if something is not in the allowed list.
2. **Includes:** a CMake script (`cmake -P`, no extra tool) scans the `#include` lines of each directory against its allowed prefixes. It is a build step that every library depends on. Linking alone is not enough: on this Mac, Homebrew puts all headers in one shared folder, so another library's include path could make forbidden headers visible.
3. **The checks are tested:** a CTest case runs both on a small project with a forbidden include and a forbidden link, and expects failure.

`de_app` may include only the public headers of core. A further scan rule forbids `QTextDocument`, `QTextEdit`, `QTextBrowser` (a `QTextEdit`) and `QTextCursor` in all of `src/`. (`QLineEdit` and `QPlainTextEdit` in dialogs are allowed.)

Dependencies **(P)**: utf8proc, pugixml, miniz, md4c (all MIT), Hunspell (used under its MPL or LGPL option), Catch2 (BSL-1.0, tests only). They are fetched by CMake at a fixed version and SHA-256. The release engineer checks each current license, and every dictionary and font license, before adding it to `THIRD_PARTY.md`. Qt is found on the system and linked dynamically.

**Packages (M4):** `cmake --workflow --preset package` makes a disk image (Apple silicon, macOS 14.4), an Inno Setup installer for one user, or a Debian package with its own Qt in `/usr/lib/editions`. Qt is always a set of separate libraries. All license texts are inside; configuration stops if a fetched library has none. The packages are unsigned (macOS: ad hoc) and never become the default for a file type. CI installs and starts each one.

## 10. User interface (`src/app`)

One process, one window per document. The UI turns events into commands and paints results. It holds no document logic.

| Class | Role |
|---|---|
| `DocumentSession` | Owns `Editor`, layout controller, file state (path, hash, accepted losses). Autosave belongs to `MainWindow`, since it may outlive the session by one write |
| `LayoutController` | Synchronous slice, worker jobs, current `LayoutState` |
| `PageCanvas` (`QAbstractScrollArea`) | Paints pages, caret, selection, highlights; mouse, keyboard, IME, accessibility |
| `ActionRegistry` | One table of `QAction`: ID, text, shortcut, enabled test, command. Menus, toolbar and tests use the same table |
| `MainWindow` | Menus, one toolbar with style, font, size, format, list and alignment controls **(P: no ribbon; a toolbar is quicker to build and to reach by keyboard)**, status bar (page, words, language, zoom, tracking) |
| Side panes | Navigation (headings), Comments, Changes |
| Bars | Find and replace, messages (losses, recovery, autosave failure) |
| Dialogs | Paragraph, Font, Styles, Page setup, Table, Image, Link, Bookmark, Cross-reference, Caption, Contents, Preferences |

- **Selection** is a caret with affinity, a text range, a rectangular cell range, or one object. The affinity says which side of a line wrap or direction change the caret is on.
- **Caret movement:** left and right move visually, using caret stops from layout; core supplies the grapheme boundaries. Up and down keep the horizontal position. Home and End work on the visual line. Word movement uses `prevWord` and `nextWord`. At the end of a line, left and right follow the direction of the paragraph, so the same key can lead back out of a paragraph of the opposite direction.
- **IME:** composing text is not in history. The canvas lays out a **preview document**: `insertComposed` applied to a copy of the current snapshot (`applyToCopy`), never passed to `Editor`. On commit the preview is dropped and the same command runs in `Editor` as one transaction. In both cases it first removes the selection, then replaces the event's replacement range if there is one (accent menu, reconversion), counted from where the selection was. This is Qt's contract. `inputMethodQuery` returns the caret rectangle, the surrounding paragraph text and the selection. Autosave uses the real document. If the document changes from elsewhere while composing, the composition is cancelled; a click, a key, a shortcut or the loss of focus commits it. `LayoutController::showVersion` shows the preview. The input method sees up to 1024 units on each side of the caret, of its paragraph only, and `ImAbsolutePosition` counts in that paragraph. After a command with a selection, neither layout nor the view goes to the end of the selection.
- **Painting:** `PagePainter` draws a `PageLayout` on any `QPainter` and is shared by canvas, PDF and print. Visible pages and one on each side are cached as pixmaps for the current zoom; a page whose picture would take more than 64 MB has one of its visible part only. 100% is 96 logical pixels for an inch on all systems. A zoom gesture keeps the exact place under the pointer until it ends. Pages begin on whole pixels of the window, also at fractional scales. An edit repaints only changed paragraphs. During a zoom gesture, cached pixmaps are scaled, then redrawn.
- **Pictures:** the format is recognised from the content and must be one of the five of 8.6; size and dimensions are checked before decoding. Qt gets only the parts of a file that draw the picture, and at most 100 scans of a JPEG. One worker decodes, at exactly the whole pixels of the picture's place on the screen, so that each row and column shows once, into a cache of 256 MB; a place can have one pixel more or less, so a picture has up to four sizes, and another one stands in while one is decoded. Until the first is there, and if a picture is damaged, a grey box shows. Pictures of one view that do not fit in the cache together are each shown once, and decoded again only for a new paint. `PagePainter` asks an image source, which for PDF and print can answer at once. Paste takes our own content first, then local files, then text, then a picture. A worker reads the files; the pictures go in where the place is by then, as one undo step. One insertion reads at most 1 GB of files; dropped or pasted files on a network share, and links that lead to one, are refused, since Windows would log in there. A share that the system has already connected (a mapped drive, a mounted volume) counts as a local folder. A picture is selected by a click and has eight handles: corners keep the proportion, sides do not.
- **Files:** one window per document and one per file. Opening runs on a worker; a bar with Stop shows after 0.3 s. Files dropped with a name in .docx, .dotx, .docm, .dotm or .doc open, others are taken as pictures. The last ten files are in Open Recent. At launch the dialog for recovery comes before the files of the command line, and files that the system asks for meanwhile wait until it has closed. A place that a window is about to write counts as open. Closing and Quit ask and wait outside the close event; Quit asks the changed windows one after the other and goes on when all have agreed, and does nothing while a dialog waits for an answer.
- **Tables:** the menu Table and a grid in the toolbar. Tab goes to the next cell and in the last one adds a row. Column borders can be dragged; until the button is released only a line moves. Table Properties shows and keeps the widths that the page shows. A pull begins at the drag distance of the system; less is a click. A click left of a row or above a column selects it, a drag or Shift+click goes on to others, except in a table inside another one; such a drag reaches the end of the table also from a page without it. A pull at a handle of a picture waits while the picture is out of sight. Floating tables are not offered.
- **Columns and breaks:** the menu Page inserts column breaks and the four section breaks, and has the dialog Columns (number, equal width with spacing or own widths, a line between, for the selected sections or the document). What was not touched in it stays as it is in each section.
- **Merged cells:** Merge Cells and Split Cell are in the menu Table and in the context menu of the page, grey with the reason as a tip where the selection does not allow them.
- **Context menu:** Cut, Copy, Paste; in a table Merge and Split; for a picture its dialog, wrapping and order; Delete Footnote beside a reference or in a note. A right click outside the selection moves the caret there first. The key for the menu opens it at the caret, inside the view.
- **Footnotes:** Insert Footnote puts the caret into the new note; the same entry, or Escape, goes back behind the reference. Delete Footnote removes reference and note, from either place.
- **Wrapping and order of pictures:** Wrap Text (in line, square, top and bottom, behind, in front) and Order are in the menu Format; the picture dialog also has the wrapping and the position from the column and the paragraph.
- **Moving pictures:** a picture that is not in the line is dragged from the drag distance of the system on; a frame follows, the document changes when the button is let go, Escape gives up. It stays on a page. Dropped on another page it goes into a paragraph there, by cut and paste, which is untracked; that paragraph keeps its look, and a drop on a table of contents or another field goes to the paragraph before or behind it; a picture of a header or footer, and one that a tracked change brought or removed, stays on its page: a drop elsewhere changes nothing. A drop or a key that cannot move a picture says so in the status bar. The paragraph for a drop on another page is the one at the top left corner of the picture in the document without it. The arrow keys move a selected one by a point, with Shift by ten, and presses that follow one another are one undo step (a transaction names the state that the last one left, and the editor joins it only if that is still the state and was not saved); the view follows the picture; while Shift and arrows are selecting text, also over the anchor of a picture, they go on selecting; Escape goes back to a caret behind it. The offsets count from the column and the paragraph, which the move itself can move, so the result is laid out once before it becomes the change and the offsets are corrected. Where a line of text is over a picture behind it, Ctrl (Command on macOS) and a click means the picture, and Shift with an arrow key selects it from the text; a plain arrow key then moves it.
- **Keys with Ctrl and Alt:** on Windows these are AltGr, so only Insert Footnote has such a key, and a character that it types there is typed.
- **Headers and footers:** a double click in the margin or the menu Page starts editing one, with the body paler; Escape or a double click in the body goes back. A bar has the switches for a different first page, for odd and even pages and for "same as before", and page number and page count. The canvas remembers the section and page that are edited. A linked header is edited where it is; only switching off "same as before" makes a copy. If the page has no room for all of a header and the caret is in the hidden end, the status bar says so. Switching a kind on makes the missing header in the same undo step.
- **Dialogs:** a number can have a comma, a point or the decimal sign of the system. Where borders differ, a touched style, width or colour changes the borders that are there, and each keeps the rest (`changeBorders()` in tables). Of two borders at one line only the one that shows counts. Pictures that are ready while a dialog is open go in, in order, when it has closed and its change is made.
- **Page setup:** changes only the fields that were touched, for the section or all sections. A direction turns each section by its own size; a width or height alone leaves the other length. At least 36 points are left for text, and a header begins in its half of the page.
- **Find and replace:** in core, on paragraph text; the body first, then footnotes in the order of their references, then the headers and footers that are shown, section by section; comments from M6 on. Hidden text, deleted text and field markers are passed over, and a match may go across them; pictures, notes and breaks end one. Field values and contents lists are found but not replaced; cells that a vertical merge hides are not searched. An anchor around all of a match stays around the new text; match case and whole words; matches across runs, not across paragraphs; skips deleted text. Replace all is one transaction. No regular expressions in 1.0 **(P)**. The bar is below the pages. A worker searches; matches are marked on visible pages, at most 2,000 on each, and only in paragraphs that are unchanged since the search. A match that cannot be replaced, or that no page shows (footnotes until M5), is counted, and the bar says so.
- **Spell check:** Hunspell on the worker. Results are kept by paragraph pointer and drawn as an overlay; they are not part of the document. The word being typed is not underlined. The personal dictionary is a UTF-8 text file in the app data folder. **(P)** English (US and UK) dictionaries are bundled; others can be added as files. Language comes from the run's language, else the document's.
- **Changes display:** colour per author, underline for insertions, strike-through for deletions, a bar in the margin. Colour is never the only sign.
- **Dark mode (M8):** the window follows the system; pages stay white by default, with an option for dark pages. PDF and print are not affected.
- **Accessibility:** every action works by keyboard from M3. M8 adds `QAccessibleInterface` with `QAccessibleTextInterface` and `QAccessibleEditableTextInterface` for the canvas, exposing visible paragraphs, headings and tables, checked with VoiceOver by the owner. The canvas goes through one geometry query class from M2, so this adds no new layout code.
- User-visible text goes through `tr()`. Only English is shipped.

## 11. Errors and reliability

- `Result<T>` holds a value or an `Error{code, message, context}` (`std::expected` is C++23). Expected failures (bad files, full disks) use it. Broken invariants are assertions in debug builds; in release builds `Editor::run` returns an error and the document stays as it was.
- Exceptions do not cross module boundaries. Workers catch everything at their entry point and return an `Error`.
- An import either gives a valid document or an error. If a **non-essential** part is broken (theme, comments), the document opens, the part is kept as bytes, and the report says so. If the main part is broken, opening fails. We do not guess at damaged main text.
- After such a partial import, saving over the original is allowed only after a warning. The flag survives recovery (8.7).
- Errors appear in plain language: what happened, what is safe, what to do next. Logs are local, contain no document text, and rotate at 5 MB.
- If the layout worker fails on a document, the page shows what is done, the error is in the message bar, and saving still works, since saving does not need layout. Page numbers are then written from the last cached values.

## 12. Performance

| Step of a keystroke (100 pages) | Budget |
|---|---|
| Command, transaction, anchors, derived data | 1 ms |
| Shaping and breaking the edited paragraph | 2 ms |
| Flowing the rest of the page (cached lines) | 1 ms |
| Painting changed lines | 4 ms |
| Left for the system compositor and variation | 8 ms |

These are targets to test, not measurements. The shaping experiment gives the first real numbers.

- **Opening:** import runs on the I/O worker; layout publishes the first page as soon as it exists. Images are decoded lazily, when a page becomes visible, on a worker, at screen size. Page count and scroll bar are estimates until layout completes.
- **Scrolling:** paints from cached pixmaps. A page not yet painted is drawn directly within the frame; if its images are not decoded, a grey box is shown.
- **Derived data** (labels, sequences, outline) is recomputed on every transaction; unchanged parts are reused. Labels are kept if no paragraph properties, style or list changed.
- **Benchmarks** in `tests/perf` use the generated 100-page document (seeded; images, tables, lists, from M5 notes and floats, from M6 revisions). They measure keystroke to painted frame at the beginning, middle and end of the document, opening, and scrolling. The owner's Mac gives the official numbers, stored in `docs/PROGRESS.md`. CI runs them for crashes and for gross regressions (over 3 times the stored CI value).

**Benchmarks of files (M4):** Also opening the 100-page document from a file, to the first page and to the last, and saving it.

## 13. Testing

| Kind | What it checks | From |
|---|---|---|
| Unit | Each step with its inverse and mapping; style resolution, graphemes (Unicode's own test file), list labels. The modified flag after save, undo and different edits, and after typing on across a save | M1 |
| Property | Seeded random command sequences (20 to 200 commands, tracking on and off, tables, several authors). The commands include paste, splits inside content controls, deletions across container edges and rows of merged cells. After every transaction: `validate`. After undoing all: deep equality with the original, anchors and IDs included. After redoing all: equality with the final state. Accept and reject laws (6.5) | M1 |
| Layout oracle | After random edits, incremental layout equals a full layout that starts from the same field values. Includes a second edit before the worker finishes, and from M3 changes to sections, settings, headers and table widths | M2 |
| Golden layout | JSON of page, region, line and text-range positions. Mostly with `FakeShaper`, exact on all systems. A smaller set with `QtTextShaper` and bundled fonts; tolerance 0.25 pt for positions, none for break offsets. From M3, `pages-tables`: a split row with one short and one page-long cell below a repeated header row. From M5, `pages-merged`: merged cells over a page break | M2 |
| Termination | Generated bad cases: notes taller than a page, floats that push their anchors, one-character columns. Rows that never fit, also below a repeated header, already in M3 | M3, M5 |
| Round trip | docx to model to docx to model: equal models. One fixture per import repair and per field form. Schema order. Opaque content moved to another part. Control characters, checked with a second XML parser. Opaque XML compared in canonical form, unknown parts byte for byte. LibreOffice as a second reader where available | M4 |
| Fuzz | libFuzzer on each importer, on whole packages, on the lists of content types and relationships, and on XML, with address and undefined-behaviour sanitizers; seeds from the fixtures. In CI on Linux Clang (Apple's Clang has no libFuzzer runtime): 60 s per target on each push, 1 hour before a release | M4 |
| UI | Qt Test on the offscreen platform, driving `ActionRegistry` and the canvas; IME through synthetic `QInputMethodEvent`, including a non-zero replacement length. `actions_test` tries each action of `ActionRegistry` in six places, by each of its keys, by clicks in the menu bar and on each of its buttons; CTest runs it in four parts. A new action needs a case in `tests/ui/action_cases.h` | M2 |
| Reliability | Kill the app while editing and check the loss; full disk and failing writes through an injected sink; save interrupted before the rename; crash during autosave | M4 |

- A failing property test prints its seed and shrinks the sequence by removing commands. Each found bug becomes a unit test. We write this small generator ourselves; no extra library.
- Golden files change only through an explicit `--update-golden` run, reviewed in the commit.
- CI: macOS, Windows, Linux builds and tests; a Linux Clang job with address and undefined-behaviour sanitizers; a thread sanitizer job for the layout worker from M2.
- Test fonts **(P)**: Noto Sans, Noto Serif, Noto Sans Arabic, Noto Sans Hebrew, Noto Emoji (all OFL), stored in `tests/fixtures/fonts` with their licenses.
- Opening saved files in real Word is only possible for the owner, and is listed in `docs/MANUAL_CHECKS.md` from M4.

**Fuzzing (M4):** `cmake --workflow --preset fuzz` runs each target for a minute; `gh workflow run ci.yml -f long_fuzz=true` for an hour in CI.

## 14. The seven architecture requirements

| # | Requirement | Where it is met |
|---|---|---|
| 1 | All edits are commands | 5.1: only `Editor::run` replaces the document; nodes are `const` |
| 2 | Revisions in the model from M1 | 4.2, 6.3 to 6.6, tested in M1 without UI |
| 3 | Anchors survive edits and undo | 5.4, 6.1 |
| 4 | Layout flows into regions | 7.3, in use from M2 |
| 5 | Layout is incremental and never blocks typing | 7.9, 7.10. One exception: a single paragraph that is itself over the budget |
| 6 | Unknown docx content is preserved | 8.2 to 8.4 |
| 7 | One encoding, graphemes, bidirectional text, IME | 4.1, 7.2, 10 |

## 15. Questions answered by the owner

1. Text pasted from web browsers loses its formatting in 1.0.
2. Contents entries and hyperlinks are not clickable in exported PDFs in 1.0.
3. English (US and UK) dictionaries are bundled; others can be added as files.

The proposals marked (P) were accepted with the plan.

## 16. Known weak points

Ordered by how likely they are to hurt.

1. **Qt as the source of cluster data.** The shaping experiment showed this works on macOS for mixed fonts, emoji, Hebrew and Arabic, but only with the rules in 7.2. Not tested: ligatures that span several graphemes, Indic scripts, justified text, Windows and Linux. M2 must run the same checks on all three systems in CI. The fallback is HarfBuzz behind the same interface.
2. **Glyphs crossing threads.** On macOS, text shaped on a worker and painted from recreated fonts was pixel-identical, including emoji and fallback fonts. Windows and Linux are untested. The checksum detects a mismatch and reshaping repairs it, at the cost of work on the UI thread.
3. **Interaction of page rules.** Notes, float restarts, keep-with-next, balanced columns and split rows each terminate alone. The argument for the combination is the progress rule plus fixed limits, not a proof. When a limit is reached, the page is valid but may look wrong. The termination and oracle tests are the real defence.
4. **The page checkpoint must be complete.** If something that influences a page is missing from `Checkpoint`, layout stops too early and shows wrong pages. Only the oracle test finds this.
5. **Tracked paragraph marks.** Join policy, section breaks, inserted-then-deleted marks from different authors, and tables between paragraphs combine into many cases. The accept and reject laws start from documents without revisions, so layered changes by several authors are covered only by hand-written cases.
6. **Regenerating known docx parts.** Every known element is rewritten, so a mistake in schema order or a property we think we understand can damage a file that Word then repairs or refuses. Verification checks XML validity and relationships, but otherwise uses our own reader, which shares our misunderstandings. Only real Word shows this, and only the owner can run it.
7. **Very long paragraphs.** One paragraph of 100,000 characters is copied and shaped again on every keystroke, and will miss the 16 ms target. In the shaping experiment a paragraph of 10,000 characters with some Hebrew already took 21 ms at p95; 2,000 characters took 5 ms.
8. **Fidelity to Word's layout.** Line height, autofit tables and pinned floats will differ from Word. Users may see different page counts.
9. **Text extraction from PDF.** Qt names each glyph by the first character that has it in the font, only up to U+FFFF. Checked with PDFKit on macOS: Latin, combining marks and Hebrew can be copied and searched. Arabic comes out as presentation forms, so a search for typed Arabic finds nothing, and some letters are missing. Emoji have no text. Imitated bold is there twice.
10. **Autosave through the docx exporter.** An exporter bug on one document stops both saving and autosave for it. The last good recovery copy stays and a persistent bar tells the user, but later work has no second format to fall back on.
