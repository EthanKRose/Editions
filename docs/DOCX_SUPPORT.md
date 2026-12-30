# What .docx support covers

This page says what Editions does with `.docx` files at the end of milestone M4: what it opens, shows, lets you edit and saves. It was tested with about 150 small files, nearly all written by hand for this purpose, which were opened, saved and opened again; what is shown was checked in the code and with automatic tests, not by comparing pages.

**No file has been compared with Microsoft Word itself yet.** Those checks are listed in [MANUAL_CHECKS.md](MANUAL_CHECKS.md) and have no result so far. Keep a copy of files that matter to you.

## What is lost or changed

**Told in the bar when the file is opened, each kind once with its number. All of this stays in the file:**

- **Changes are not tracked.** If "Track Changes" is on in the file, it stays on there, but what you type in Editions is not marked as a change.
- **Protection has no effect.** Files that are read-only or only for filling in forms, and locked content controls, can be edited like any other.
- **Comments, and tracked changes of formatting, rows, cells and paragraph ends, are not shown.**
- **Text around pictures is not shown as such**, and neither is a line above the footnotes that is more than a line.

**Be careful with these. Editions does not warn about them:**

- **Some deleted things leave data behind in the file.** Comments, notes, headers, pictures, charts, SmartArt drawings and embedded objects that you delete are not in the saved file, and neither is their data. But the custom XML data of a deleted content control stays, because other content can use it, and so does the preview picture of the file.
- **Page numbers are saved as the pages show them, if all pages are laid out at that moment.** If a long document is saved before that, page references and contents lists keep the numbers they had in the file. The page number stored in a header or footer always stays; programs work it out for each page.
- If you type over the text of a date or a list in a content control, the value stored beside the text is removed.

**Reported when the file is opened:**

- Lost: reactions to comments, footnotes that nothing refers to, unknown attributes on text or paragraphs, and the setting of a line break that makes text go on below a picture.
- Changed: sizes and distances outside the allowed range, damaged table grids and merged cells, references to lists that do not exist.

**Reported when the file is saved:**

- Digital signatures are removed, because any change breaks them. You are asked first.
- A content control loses its link to custom XML data if you changed its text. You are asked first.
- A tick box in a content control loses its stored state if you typed over its sign. It then counts as not ticked, whatever you typed. You are asked first.
- An empty paragraph is put between two tables that touch.
- A cross-reference loses the pictures in it if its text has changed. You are asked first.

**Left out without a report, on purpose:** Word's internal editing marks (`w:rsid`, `w14:paraId` in the text, `w:proofErr`) and what you deleted: comments, notes, headers, pictures, charts and embedded objects. The numbers of bookmarks and changes are given anew.

**Not opened, with a message that says why:** files with macros (`.docm`, `.dotm`), files with a password, `.doc`, and Strict Open XML.

## How to read the tables

- **Opened:** "Kept" means that Editions does not understand the content but holds on to it.
- **Shown:** on the page. "Box" means a grey box in the line of text, without the real size.
- **Can be edited:** there is a control for it in the app. The text itself can nearly always be edited.
- **Saved:** the content is still in the file after saving.
- **No notice:** opening the file does not tell you about the limit.
- **Told:** the bar above the page tells you about it when the file is opened.

## Text

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Fonts, one for each kind of script | Yes | Yes | Partly | Yes | The font box sets all of them at once. A font that is not installed is replaced on the screen |
| Theme fonts | Yes | Yes | No | Yes | The font's name is written beside the theme's |
| Font size | Yes | Yes | Yes | Yes | 1 to 1638 pt |
| Bold, italic, superscript, subscript, all capitals, small capitals | Yes | Yes | Yes | Yes | |
| Underline | Partly | Partly | Partly | Yes | 8 kinds of line; others show as a single line. No control for its color |
| Strikethrough, double strikethrough | Yes | Yes | Partly | Yes | No control for the double one |
| Letter spacing, width, kerning, raised text | Yes | Yes | No | Yes | |
| Text color | Yes | Yes | Yes | Yes | No theme colors in the menu. A theme color without a color value is kept, not shown; no notice |
| Highlight | Yes | Yes | Yes | Yes | |
| Shading behind text | Partly | Partly | No | Yes | Patterns show only their fill. A fill that names only a theme color is not shown; no notice |
| Outline, shadow, emboss, engrave, emphasis marks, box around text, animation, fitted text, two lines in one | Kept | No | No | Yes | |
| Glow, fill, ligatures and other effects of Word 2010 | Kept | No | No | Yes | No notice |
| Language, "do not check spelling" | Yes | No | No | Yes | No spell check until M6 |
| Hidden text | Yes | Left out | No | Yes | It cannot be made visible. A hidden paragraph end does not join two paragraphs; no notice |
| Symbols put in with Word's Symbol dialog (`w:sym`) | Yes | Partly | No | Yes | Shown in their font, as in the next row. They can be copied and deleted. A sign without a font or a valid code is kept as an empty box |
| Symbols that are ordinary text in Symbol or Wingdings | Yes | Partly | No | Yes | Without Wingdings, only 29 of its signs are replaced |
| Special hyphens and spaces, emoji | Yes | Yes | No | Yes | |
| Tabs, line breaks | Yes | Yes | Yes | Yes | |
| Page break, column break | Yes | Yes | Partly | Yes | A column break has no control. Breaks in table cells do nothing |
| Tabs aligned to the margin (`w:ptab`) | Kept | Empty box | No | Yes | Some headers use them; their parts do not line up |
| Phonetic guides (`w:ruby`) | Kept | Box | No | Yes | |
| Right-to-left text | Yes | Yes | No | Yes | |
| Forced direction of text (`w:bdo`, `w:dir`) | Kept | No | No | Yes | Text runs in its natural direction; no notice |

## Paragraphs, styles and lists

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Alignment | Partly | Partly | Yes | Yes | Kashida and Thai kinds show as justified |
| Indents | Yes | Yes | Yes | Yes | Mirrored indents are kept, not shown |
| Space before and after | Yes | Yes | Partly | Yes | Automatic space shows as 14 pt and cannot be chosen |
| Line spacing | Yes | Yes | Yes | Yes | |
| Tab stops | Yes | Yes | Yes | Yes | Decimal tabs look for a point, never a comma |
| Borders | Partly | Partly | Partly | Yes | 9 kinds of line; others show as a single line. The shadow of a box is not shown; no notice |
| Shading | Partly | Partly | Partly | Yes | As for shading behind text |
| Keep with next, keep together, page break before, widow control | Yes | Yes | Yes | Yes | No keep with next between table rows |
| Text frames, drop capitals | Kept | No | No | Yes | Show as ordinary paragraphs |
| Hyphenation, line rules for East Asian text | Kept | No | No | Yes | No notice |
| Styles for paragraphs and characters | Yes | Yes | Yes | Yes | A pair of linked styles is two separate styles in the app |
| Table and list styles, default formatting | Yes | Yes | No | Yes | |
| Theme | Yes | Yes | No | Yes | |
| Bulleted, numbered and multilevel lists | Yes | Yes | Partly | Yes | Lists can be started, ended and moved a level. No control for number format, bullet or start |
| Number formats of lists | Partly | Partly | No | Yes | Digits, letters, Roman and English words; others show as 1, 2, 3 |
| Picture bullets | Kept | No | No | Yes | A character shows in their place |

## Tables

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Rows, columns, cells, tables in tables | Yes | Yes | Yes | Yes | At most 32 levels |
| Cells merged across columns | Yes | Yes | No | Yes | Merging and splitting come with M5 |
| Cells merged down rows | Yes | Yes | No | Yes | Merging and splitting come with M5 |
| Table styles, header row, bands | Yes | Yes | No | Yes | |
| Widths and alignment | Yes | Yes | Partly | Yes | No control for indent and fixed layout |
| Row height, rows that do not split, repeated header rows | Yes | Yes | Yes | Yes | |
| Borders | Yes | Partly | Yes | Yes | 10 kinds of line; others show as a single line. No diagonal lines |
| Shading, margins and vertical alignment of cells | Yes | Partly | Partly | Yes | Patterns are not drawn. No control for margins |
| Tables with text around them | Kept | No | No | Yes | Show as ordinary tables |
| Space between cells, alignment of single rows | Yes | No | No | Yes | No notice for a whole table or a row |
| Vertical text, hidden rows, fitted text | Kept | No | No | Yes | |
| Tables from right to left | Yes | Yes | No | Yes | |
| Title and description | Kept | No | No | Yes | No notice |

## Pages, headers and notes

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Paper size, direction, margins | Yes | Yes | Yes | Yes | Mirrored margins are kept, not shown. No control for the gutter |
| Sections: next page, continuous, even and odd page | Yes | Yes | Partly | Yes | No control for the kind. The empty page before an even or odd section has no header or footer |
| Columns | Yes | Yes | No | Yes | Equal or given widths, the line between them, balanced before a continuous section. At most 45. No control. A table is as wide as the narrowest column allows. Columns from right to left run from left to right |
| Page borders, line numbers, vertical alignment of the page | Kept | No | No | Yes | |
| Page color | Kept | No | No | Yes | The page is white; no notice |
| Headers and footers, also for first and even pages | Yes | Yes | Yes | Yes | |
| Page number, number of pages | Yes | Yes | Partly | Yes | Can be inserted; the format cannot be chosen. In the text, the number on the page is saved once all pages are laid out. Chapter numbers are not shown; no notice |
| Footnotes | Yes | Partly | Text only | Yes | At the foot of the column, split over pages if need be. Numbers that begin anew on each page are shown as going on. What stands above the notes is always a line; if the file has something else there, that is kept and told. The text can be edited; notes cannot be added yet |
| Endnotes | Kept | Box | No | Yes | The text of the note is not shown |

## Pictures and objects

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Pictures in the text: PNG, JPEG, GIF, BMP | Yes | Yes | Yes | Yes | WebP only if Qt has its plugin |
| Pictures with text beside, above and below, in front or behind | Yes | Yes | Partly | Yes | Not beside table rows, which go below. Pictures can overlap, and one in a cell stays in it: told if the file says otherwise. Size, wrapping, order, position and alternative text can be changed |
| Tight and through wrapping | Yes | Partly | Partly | Yes | Text keeps to a rectangle. Told |
| Positions by a letter, a line, or the inner and outer side of the sheet | Yes | Partly | Partly | Yes | By the column, the paragraph, left and right. Told |
| Cropped pictures | Yes | Yes | No | Yes | |
| Turned and mirrored pictures | Yes | Partly | Partly | Yes | Show unturned |
| Outline, shape, shadow and recoloring of a picture | Kept | No | No | Yes | The plain picture shows; no notice |
| Linked pictures | Kept | No | No | Yes | Never fetched. A copy in the file is shown |
| SVG | Yes | Partly | Partly | Yes | The picture stored beside it shows; without one, a box and no notice |
| EMF, WMF | Yes | Box | Partly | Yes | No notice |
| Watermarks, text boxes, shapes, groups, charts, SmartArt | Kept | Box | No | Yes | Text in them is not laid out |
| Equations | Kept | Box | No | Yes | |
| Embedded objects, controls and documents | Kept | Box | No | Yes | Their preview picture does not show |

## Comments, tracked changes and references

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Inserted and deleted text, several authors | Yes | Yes | No | Yes | Accepting and rejecting come with M6 |
| Moved text | Yes | Partly | No | Yes | Looks like a deletion and an insertion |
| Tracked formatting, rows, cells, paragraph ends, numbering | Yes | No | No | Yes | Only the new look shows. Told |
| Comments, replies, solved threads | Yes | No | No | Yes | Shown from M6. Told. A deleted comment goes from the file with its replies, and so do names that only it had. A comment that no text refers to in the file stays |
| Bookmarks | Yes | No | No | Yes | Replacing all of the marked text removes the bookmark |
| Links | Yes | Partly | No | Yes | No tooltip, and a click does not open them (M7). Links written as fields are saved as ordinary links |
| Contents list | Yes | Yes | No | Yes | Cannot be updated until M7. Its page numbers are saved as shown, once all pages are laid out |
| References to a page | Yes | Yes | No | Yes | Saved as shown, once all pages are laid out |
| References to text, caption numbers | Yes | Yes | No | Yes | |
| Dates, document information, mail merge and other fields | Yes | Partly | No | Yes | The result stored in the file shows; it is never updated |

## Forms, settings and the rest of the file

| Feature | Opened | Shown | Can be edited | Saved | Limits |
|---|---|---|---|---|---|
| Content controls | Yes | Partly | Partly | Partly | Their text shows and can be typed over; no frame, list or calendar. See the list above for stored values. Locks are told |
| Old form fields | Partly | Partly | Partly | Yes | Text can be typed over; boxes to tick and lists cannot be changed |
| Title, author and other properties | Kept | No | No | Partly | The date of the last change is updated, and the name of who made it is removed, because Editions does not know yours; the word count is not updated |
| Track Changes setting, protection | Kept | No | No | Yes | Without effect. Told |
| Compatibility settings | Kept | No | No | Yes | No effect on the layout; no notice |
| Embedded fonts | Kept | No | No | Yes | Not used on the screen |
| Templates (`.dotx`) | Yes | Yes | Yes | Partly | Open as a new document. Cannot be saved as a template |
| Building blocks, custom XML, web settings, unknown parts | Kept | No | No | Yes | |
| Unknown elements | Kept | Partly | No | Yes | In the text they show as a box |

## Not tested

- Any file made by Word, and any saved file opened in Word. Statements about Word on this page come from the file format, not from a comparison.
- Files from other programs, apart from a few made by LibreOffice and TextEdit.
- How pages look beside those of another program: line ends, page ends, bands in table styles, small capitals, automatic space.
- TIFF, WMF and WebP pictures inside a `.docx`; real signatures, embedded fonts, charts and embedded objects (the tests used stand-ins).
- Text in a cell that a vertical merge covers, and data sources for mail merge.
- Speed with very large `.docx` files.
